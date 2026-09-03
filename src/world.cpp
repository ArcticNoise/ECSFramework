#include "archetype.hpp"
#include "command_buffer.hpp"
#include "component_registry.hpp"
#include "entity_pool.hpp"
#include "scheduler.hpp"

#include <ecs/world.hpp>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace ecs {

class World::Impl {
public:
    struct Location {
        detail::ArchetypeId archetype = 0;
        std::uint32_t row = 0;
    };

    explicit Impl(WorldConfig config)
        : config_(config),
          pool_(config.max_entities),
          store_(config.chunk_bytes, nullptr, 0),
          locations_(config.max_entities) {}

    [[nodiscard]] bool resolve_regular(const void* type_key,
                                       ComponentTypeId& id,
                                       Status& status) const {
        const auto info = components_.type_info(type_key);
        if (!info.has_value()) {
            status = Status::InvalidComponent;
            return false;
        }
        if (has_flag(info.value().flags, ComponentFlags::Singleton)) {
            status = Status::IsSingleton;
            return false;
        }
        id = info.value().id;
        status = Status::Ok;
        return true;
    }

    [[nodiscard]] bool resolve_singleton(const void* type_key,
                                         ComponentTypeId& id,
                                         Status& status) const {
        const auto info = components_.type_info(type_key);
        if (!info.has_value()) {
            status = Status::InvalidComponent;
            return false;
        }
        if (!has_flag(info.value().flags, ComponentFlags::Singleton)) {
            status = Status::NotSingleton;
            return false;
        }
        id = info.value().id;
        status = Status::Ok;
        return true;
    }

    [[nodiscard]] bool validate_regular_id(ComponentTypeId id, Status& status) const {
        if (id >= components_.type_count()) {
            status = Status::InvalidComponent;
            return false;
        }
        const auto t = components_.type_at(id);
        if (has_flag(t.flags, ComponentFlags::Singleton)) {
            status = Status::IsSingleton;
            return false;
        }
        status = Status::Ok;
        return true;
    }

    [[nodiscard]] bool validate_singleton_id(ComponentTypeId id, Status& status) const {
        if (id >= components_.type_count()) {
            status = Status::InvalidComponent;
            return false;
        }
        const auto t = components_.type_at(id);
        if (!has_flag(t.flags, ComponentFlags::Singleton)) {
            status = Status::NotSingleton;
            return false;
        }
        status = Status::Ok;
        return true;
    }

    void apply_swap(Entity moved, detail::ArchetypeId archetype, std::uint32_t row) {
        if (moved.is_null()) {
            return;
        }
        locations_[moved.index].archetype = archetype;
        locations_[moved.index].row = row;
    }

    void detach(Entity entity) {
        Location& loc = locations_[entity.index];
        const Entity moved = store_.erase_swap(loc.archetype, loc.row);
        apply_swap(moved, loc.archetype, loc.row);
        loc = Location{};
    }

    void move_to(Entity entity, detail::ArchetypeId dst) {
        Location& loc = locations_[entity.index];
        const detail::ArchetypeId src = loc.archetype;
        const std::uint32_t src_row = loc.row;
        const std::uint32_t dst_row = store_.insert(dst, entity);
        store_.copy_row(src, src_row, dst, dst_row);
        const Entity moved = store_.erase_swap(src, src_row);
        apply_swap(moved, src, src_row);
        loc.archetype = dst;
        loc.row = dst_row;
    }

    struct AlignedDeleter {
        std::size_t alignment = 16;

        void operator()(std::byte* ptr) const noexcept {
            if (ptr != nullptr) {
                ::operator delete(ptr, std::align_val_t{alignment});
            }
        }
    };

    struct SingletonSlot {
        std::unique_ptr<std::byte, AlignedDeleter> data;
        std::uint32_t size = 0;
        bool present = false;
    };

    struct SystemInstanceDeleter {
        void (*destruct)(void*) = nullptr;
        std::size_t alignment = 1;

        void operator()(std::byte* ptr) const noexcept {
            if (ptr == nullptr) {
                return;
            }
            if (destruct != nullptr) {
                destruct(ptr);
            }
            ::operator delete(ptr, std::align_val_t{alignment});
        }
    };

    struct SystemRecord {
        const void* key = nullptr;
        const char* name = "";
        Phase phase = Phase::Update;
        SystemId id = 0;
        void (*update)(void*, SystemContext&) = nullptr;
        std::unique_ptr<std::byte, SystemInstanceDeleter> instance;
        std::vector<const void*> write_keys;
        std::vector<const void*> read_keys;
        std::vector<const void*> exclude_keys;
        std::vector<const void*> depends_on_keys;
        std::vector<ComponentTypeId> writes;
        std::vector<ComponentTypeId> reads;
        std::vector<ComponentTypeId> excludes;
        detail::CommandBuffer commands;
    };

    void refresh_store_infos() {
        std::vector<detail::ComponentInfo> infos;
        const std::size_t n = components_.type_count();
        infos.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            const auto t = components_.type_at(i);
            if (has_flag(t.flags, ComponentFlags::Singleton)) {
                continue;
            }
            infos.push_back(detail::ComponentInfo{t.id, t.size, t.align});
        }
        store_.set_component_infos(infos.empty() ? nullptr : infos.data(), infos.size());
    }

    void refresh_singletons() {
        singletons_.clear();
        const std::size_t n = components_.type_count();
        singletons_.resize(n);
        for (std::size_t i = 0; i < n; ++i) {
            const auto t = components_.type_at(i);
            SingletonSlot& slot = singletons_[t.id];
            slot.size = t.size;
            slot.present = false;
            if (!has_flag(t.flags, ComponentFlags::Singleton) || t.size == 0) {
                continue;
            }
            std::size_t align = t.align == 0 ? 16 : static_cast<std::size_t>(t.align);
            if (align < 16) {
                align = 16;
            }
            void* p = ::operator new(t.size, std::align_val_t{align});
            slot.data = std::unique_ptr<std::byte, AlignedDeleter>(static_cast<std::byte*>(p),
                                                                   AlignedDeleter{align});
        }
    }

    struct QueryCacheEntry {
        std::vector<ComponentTypeId> writes;
        std::vector<ComponentTypeId> reads;
        std::vector<ComponentTypeId> excludes;
        std::vector<detail::ArchetypeId> matches;
        std::size_t archetype_gen = 0;
    };

    static void sort_unique(std::vector<ComponentTypeId>& ids) {
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    }

    static std::vector<ComponentTypeId> copy_sorted(const ComponentTypeId* ids, std::size_t count) {
        std::vector<ComponentTypeId> out;
        if (ids != nullptr && count > 0) {
            out.assign(ids, ids + count);
        }
        sort_unique(out);
        return out;
    }

    void rebuild_query(QueryCacheEntry& entry) const {
        entry.matches.clear();
        const std::size_t n = store_.archetype_count();
        for (std::size_t id = 0; id < n; ++id) {
            const auto arch = static_cast<detail::ArchetypeId>(id);
            bool ok = true;
            for (ComponentTypeId t : entry.writes) {
                if (!store_.has_type(arch, t)) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                for (ComponentTypeId t : entry.reads) {
                    if (!store_.has_type(arch, t)) {
                        ok = false;
                        break;
                    }
                }
            }
            if (ok) {
                for (ComponentTypeId t : entry.excludes) {
                    if (store_.has_type(arch, t)) {
                        ok = false;
                        break;
                    }
                }
            }
            if (ok) {
                entry.matches.push_back(arch);
            }
        }
        entry.archetype_gen = n;
    }

    std::vector<detail::ArchetypeId> snapshot_matches(const World::QueryIds& ids) const {
        auto writes = copy_sorted(ids.writes, ids.write_count);
        auto reads = copy_sorted(ids.reads, ids.read_count);
        auto excludes = copy_sorted(ids.excludes, ids.exclude_count);
        for (QueryCacheEntry& entry : query_cache_) {
            if (entry.writes == writes && entry.reads == reads && entry.excludes == excludes) {
                if (entry.archetype_gen != store_.archetype_count()) {
                    rebuild_query(entry);
                }
                return entry.matches;
            }
        }
        QueryCacheEntry entry;
        entry.writes = std::move(writes);
        entry.reads = std::move(reads);
        entry.excludes = std::move(excludes);
        rebuild_query(entry);
        query_cache_.push_back(std::move(entry));
        return query_cache_.back().matches;
    }

    void strip_one_frame(World& world) {
        const std::size_t n = components_.type_count();
        for (std::size_t i = 0; i < n; ++i) {
            const auto t = components_.type_at(i);
            if (!has_flag(t.flags, ComponentFlags::OneFrame)) {
                continue;
            }
            if (has_flag(t.flags, ComponentFlags::Singleton)) {
                if (t.id < singletons_.size() && singletons_[t.id].present) {
                    static_cast<void>(world.apply_remove_singleton(t.id));
                }
                continue;
            }

            std::vector<Entity> victims;
            const std::size_t narch = store_.archetype_count();
            for (std::size_t a = 0; a < narch; ++a) {
                const auto arch = static_cast<detail::ArchetypeId>(a);
                if (!store_.has_type(arch, t.id)) {
                    continue;
                }
                const std::uint32_t cap = store_.chunk_capacity(arch);
                const std::uint32_t nchunks = store_.chunk_count(arch);
                if (cap == 0) {
                    continue;
                }
                for (std::uint32_t c = 0; c < nchunks; ++c) {
                    const std::uint32_t rows = store_.chunk_row_count(arch, c);
                    for (std::uint32_t local = 0; local < rows; ++local) {
                        const std::uint32_t row = c * cap + local;
                        victims.push_back(store_.entity_at(arch, row));
                    }
                }
            }
            std::sort(victims.begin(), victims.end());
            for (Entity e : victims) {
                static_cast<void>(world.apply_remove(e, t.id));
            }
        }
    }

    WorldConfig config_;
    detail::EntityPool pool_;
    detail::ComponentRegistry components_;
    detail::ArchetypeStore store_;
    std::vector<Location> locations_;
    mutable std::vector<QueryCacheEntry> query_cache_;
    std::vector<SingletonSlot> singletons_;
    std::vector<SystemRecord> systems_;
    detail::Scheduler scheduler_;
    detail::CommandBuffer commands_;
    detail::CommandBuffer* current_commands_ = nullptr;
    std::string last_error_;
    FrameIndex frame_ = 0;
    float dt_ = 0.f;
    bool built_ = false;
};

World::World(WorldConfig config)
    : impl_(std::make_unique<Impl>(config)) {}

World::World(World&&) noexcept = default;
World& World::operator=(World&&) noexcept = default;
World::~World() = default;

Status World::register_component_impl(const void* type_key,
                                      const char* name,
                                      ComponentFlags flags,
                                      std::uint32_t size,
                                      std::uint32_t align) {
    const Status s = impl_->components_.register_type(type_key, name, flags, size, align);
    if (s == Status::Ok) {
        impl_->built_ = false;
    }
    return s;
}

Status World::build() {
    impl_->last_error_.clear();
    const Status s = impl_->components_.build();
    if (s != Status::Ok) {
        return s;
    }
    impl_->refresh_store_infos();
    impl_->refresh_singletons();

    std::vector<std::size_t> order(impl_->systems_.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return std::string_view(impl_->systems_[a].name) <
               std::string_view(impl_->systems_[b].name);
    });
    for (std::size_t i = 0; i < order.size(); ++i) {
        impl_->systems_[order[i]].id = static_cast<SystemId>(i);
    }

    auto resolve_keys = [&](const std::vector<const void*>& keys,
                            std::vector<ComponentTypeId>& out) {
        out.clear();
        out.reserve(keys.size());
        for (const void* key : keys) {
            const auto info = impl_->components_.type_info(key);
            if (!info.has_value()) {
                continue;
            }
            if (has_flag(info.value().flags, ComponentFlags::Singleton)) {
                continue;
            }
            out.push_back(info.value().id);
        }
    };
    for (Impl::SystemRecord& rec : impl_->systems_) {
        resolve_keys(rec.write_keys, rec.writes);
        resolve_keys(rec.read_keys, rec.reads);
        resolve_keys(rec.exclude_keys, rec.excludes);
    }

    std::vector<detail::ScheduleEntry> entries;
    entries.reserve(impl_->systems_.size());
    for (std::size_t i = 0; i < impl_->systems_.size(); ++i) {
        const Impl::SystemRecord& rec = impl_->systems_[i];
        detail::ScheduleEntry entry;
        entry.id = rec.id;
        entry.phase = rec.phase;
        entry.index = i;
        entry.name = rec.name;
        entry.depends_on.reserve(rec.depends_on_keys.size());
        for (const void* key : rec.depends_on_keys) {
            bool found = false;
            for (const Impl::SystemRecord& other : impl_->systems_) {
                if (other.key == key) {
                    entry.depends_on.push_back(other.id);
                    found = true;
                    break;
                }
            }
            if (!found) {
                impl_->built_ = false;
                impl_->scheduler_.clear();
                return Status::InvalidSystem;
            }
        }
        entries.push_back(std::move(entry));
    }

    const Status baked = impl_->scheduler_.bake(std::move(entries));
    if (baked != Status::Ok) {
        impl_->last_error_ = impl_->scheduler_.last_error();
        impl_->built_ = false;
        return baked;
    }
    impl_->built_ = true;
    return Status::Ok;
}

Status World::update(float dt) {
    impl_->dt_ = dt;
    if (!impl_->built_) {
        const Status s = build();
        if (s != Status::Ok) {
            return s;
        }
    }
    for (const auto& entry : impl_->scheduler_.order()) {
        Impl::SystemRecord& rec = impl_->systems_[entry.index];
        rec.commands.clear();
        impl_->current_commands_ = &rec.commands;
        SystemContext ctx(this,
                          dt,
                          &rec.commands,
                          rec.excludes.empty() ? nullptr : rec.excludes.data(),
                          rec.excludes.size());
        if (rec.update != nullptr && rec.instance) {
            rec.update(rec.instance.get(), ctx);
        }
        impl_->current_commands_ = nullptr;
        static_cast<void>(rec.commands.playback(*this));
        rec.commands.clear();
    }
    impl_->strip_one_frame(*this);
    ++impl_->frame_;
    return Status::Ok;
}

const char* World::last_error() const {
    return impl_->last_error_.c_str();
}

FrameIndex World::frame() const {
    return impl_->frame_;
}

void World::begin_frame() {
    impl_->commands_.clear();
}

void World::end_frame() {
    impl_->commands_.playback(*this);
    impl_->commands_.clear();
}

Result<ComponentTypeId> World::component_id_impl(const void* type_key) const {
    return impl_->components_.id_of(type_key);
}

Status World::register_system_impl(const SystemRegDesc& desc) {
    if (desc.type_key == nullptr || desc.name == nullptr || desc.name[0] == '\0') {
        return Status::InvalidSystem;
    }
    if (desc.construct == nullptr || desc.destruct == nullptr || desc.update == nullptr) {
        return Status::InvalidSystem;
    }
    if (impl_->systems_.size() >= detail::kMaxSystems) {
        return Status::CapacityExceeded;
    }

    const std::string_view name_view{desc.name};
    for (const Impl::SystemRecord& rec : impl_->systems_) {
        if (rec.key == desc.type_key) {
            return Status::DuplicateRegistration;
        }
        if (std::string_view(rec.name) == name_view) {
            return Status::DuplicateRegistration;
        }
    }

    Impl::SystemRecord rec;
    rec.key = desc.type_key;
    rec.name = desc.name;
    rec.phase = desc.phase;
    rec.update = desc.update;
    if (desc.writes != nullptr && desc.write_count > 0) {
        rec.write_keys.assign(desc.writes, desc.writes + desc.write_count);
    }
    if (desc.reads != nullptr && desc.read_count > 0) {
        rec.read_keys.assign(desc.reads, desc.reads + desc.read_count);
    }
    if (desc.excludes != nullptr && desc.exclude_count > 0) {
        rec.exclude_keys.assign(desc.excludes, desc.excludes + desc.exclude_count);
    }
    if (desc.depends_on != nullptr && desc.depends_on_count > 0) {
        rec.depends_on_keys.assign(desc.depends_on, desc.depends_on + desc.depends_on_count);
    }

    const std::size_t size = desc.size == 0 ? 1 : static_cast<std::size_t>(desc.size);
    std::size_t align = desc.align == 0 ? 1 : static_cast<std::size_t>(desc.align);
    void* p = ::operator new(size, std::align_val_t{align});
    desc.construct(p);
    rec.instance = std::unique_ptr<std::byte, Impl::SystemInstanceDeleter>(
        static_cast<std::byte*>(p),
        Impl::SystemInstanceDeleter{desc.destruct, align});

    impl_->systems_.push_back(std::move(rec));
    impl_->built_ = false;
    impl_->scheduler_.clear();
    return Status::Ok;
}

Result<SystemId> World::system_id_impl(const void* type_key) const {
    if (!impl_->built_) {
        return Result<SystemId>::err(Status::NotFound);
    }
    for (const Impl::SystemRecord& rec : impl_->systems_) {
        if (rec.key == type_key) {
            return Result<SystemId>::ok(rec.id);
        }
    }
    return Result<SystemId>::err(Status::NotFound);
}

Entity World::reserve_entity() {
    return impl_->pool_.reserve();
}

Status World::commit_reserved(Entity entity) {
    if (entity.is_null()) {
        return Status::CapacityExceeded;
    }
    const Status s = impl_->pool_.commit(entity);
    if (s != Status::Ok) {
        return s;
    }
    const std::uint32_t row = impl_->store_.insert(0, entity);
    impl_->locations_[entity.index] = Impl::Location{0, row};
    return Status::Ok;
}

Status World::context_add(detail::CommandBuffer* buf,
                          Entity entity,
                          const void* type_key,
                          const void* bytes,
                          std::uint32_t size) {
    if (buf == nullptr) {
        return Status::Internal;
    }
    if (entity.is_null()) {
        return Status::InvalidEntity;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return status;
    }
    buf->add(entity, id, bytes, size);
    return Status::Ok;
}

Status World::context_remove(detail::CommandBuffer* buf, Entity entity, const void* type_key) {
    if (buf == nullptr) {
        return Status::Internal;
    }
    if (entity.is_null()) {
        return Status::InvalidEntity;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return status;
    }
    buf->remove(entity, id);
    return Status::Ok;
}

Entity SystemContext::create() {
    if (world_ == nullptr || commands_ == nullptr) {
        return kNullEntity;
    }
    return commands_->create(*world_);
}

Status SystemContext::destroy(Entity entity) {
    if (world_ == nullptr || commands_ == nullptr) {
        return Status::Internal;
    }
    if (entity.is_null()) {
        return Status::InvalidEntity;
    }
    commands_->destroy(entity);
    return Status::Ok;
}

Entity World::create() {
    if (impl_->current_commands_ != nullptr) {
        return impl_->current_commands_->create(*this);
    }
    const Entity e = impl_->pool_.create();
    if (e.is_null()) {
        return e;
    }
    const std::uint32_t row = impl_->store_.insert(0, e);
    impl_->locations_[e.index] = Impl::Location{0, row};
    return e;
}

Status World::destroy(Entity entity) {
    if (impl_->current_commands_ != nullptr) {
        if (entity.is_null()) {
            return Status::InvalidEntity;
        }
        impl_->current_commands_->destroy(entity);
        return Status::Ok;
    }
    if (!impl_->pool_.alive(entity)) {
        return Status::InvalidEntity;
    }
    impl_->detach(entity);
    return impl_->pool_.destroy(entity);
}

bool World::alive(Entity entity) const {
    return impl_->pool_.alive(entity);
}

const WorldConfig& World::config() const {
    return impl_->config_;
}

EntityIndex World::living_count() const {
    return impl_->pool_.living_count();
}

Status World::add_impl(Entity entity, const void* type_key, const void* bytes, std::uint32_t size) {
    if (impl_->current_commands_ != nullptr) {
        return context_add(impl_->current_commands_, entity, type_key, bytes, size);
    }
    if (!impl_->pool_.alive(entity)) {
        return Status::InvalidEntity;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return status;
    }
    return apply_add(entity, id, bytes, size);
}

Status World::apply_add(Entity entity,
                        ComponentTypeId type,
                        const void* bytes,
                        std::uint32_t size) {
    if (!impl_->pool_.alive(entity)) {
        return Status::InvalidEntity;
    }
    Status status = Status::Ok;
    if (!impl_->validate_regular_id(type, status)) {
        return status;
    }
    Impl::Location& loc = impl_->locations_[entity.index];
    if (impl_->store_.has_type(loc.archetype, type)) {
        return Status::AlreadyExists;
    }
    const detail::ArchetypeId dst = impl_->store_.edge_add(loc.archetype, type);
    impl_->move_to(entity, dst);
    void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, type);
    if (ptr != nullptr && bytes != nullptr && size != 0) {
        std::memcpy(ptr, bytes, size);
    }
    return Status::Ok;
}

Status World::set_impl(Entity entity, const void* type_key, const void* bytes, std::uint32_t size) {
    if (impl_->current_commands_ != nullptr) {
        if (entity.is_null()) {
            return Status::InvalidEntity;
        }
        ComponentTypeId id = 0;
        Status status = Status::Ok;
        if (!impl_->resolve_regular(type_key, id, status)) {
            return status;
        }
        if (impl_->pool_.alive(entity)) {
            const Impl::Location& loc = impl_->locations_[entity.index];
            if (impl_->store_.has_type(loc.archetype, id)) {
                void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, id);
                if (ptr != nullptr && bytes != nullptr && size != 0) {
                    std::memcpy(ptr, bytes, size);
                }
                return Status::Ok;
            }
        }
        return context_add(impl_->current_commands_, entity, type_key, bytes, size);
    }
    if (!impl_->pool_.alive(entity)) {
        return Status::InvalidEntity;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return status;
    }
    Impl::Location& loc = impl_->locations_[entity.index];
    if (!impl_->store_.has_type(loc.archetype, id)) {
        return add_impl(entity, type_key, bytes, size);
    }
    void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, id);
    if (ptr != nullptr && bytes != nullptr && size != 0) {
        std::memcpy(ptr, bytes, size);
    }
    return Status::Ok;
}

Status World::remove_impl(Entity entity, const void* type_key) {
    if (impl_->current_commands_ != nullptr) {
        return context_remove(impl_->current_commands_, entity, type_key);
    }
    if (!impl_->pool_.alive(entity)) {
        return Status::InvalidEntity;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return status;
    }
    return apply_remove(entity, id);
}

Status World::apply_remove(Entity entity, ComponentTypeId type) {
    if (!impl_->pool_.alive(entity)) {
        return Status::InvalidEntity;
    }
    Status status = Status::Ok;
    if (!impl_->validate_regular_id(type, status)) {
        return status;
    }
    Impl::Location& loc = impl_->locations_[entity.index];
    if (!impl_->store_.has_type(loc.archetype, type)) {
        return Status::NotFound;
    }
    const detail::ArchetypeId dst = impl_->store_.edge_remove(loc.archetype, type);
    impl_->move_to(entity, dst);
    return Status::Ok;
}

bool World::has_impl(Entity entity, const void* type_key) const {
    if (!impl_->pool_.alive(entity)) {
        return false;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return false;
    }
    const Impl::Location& loc = impl_->locations_[entity.index];
    return impl_->store_.has_type(loc.archetype, id);
}

const void* World::get_impl(Entity entity, const void* type_key) const {
    if (!impl_->pool_.alive(entity)) {
        return nullptr;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return nullptr;
    }
    const Impl::Location& loc = impl_->locations_[entity.index];
    return impl_->store_.component_ptr(loc.archetype, loc.row, id);
}

void* World::get_mut_impl(Entity entity, const void* type_key) {
    return const_cast<void*>(get_impl(entity, type_key));
}

Status World::set_singleton_impl(const void* type_key, const void* bytes, std::uint32_t size) {
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_singleton(type_key, id, status)) {
        return status;
    }
    if (impl_->current_commands_ != nullptr) {
        impl_->current_commands_->set_singleton(id, bytes, size);
        return Status::Ok;
    }
    return apply_set_singleton(id, bytes, size);
}

Status World::apply_set_singleton(ComponentTypeId type, const void* bytes, std::uint32_t size) {
    Status status = Status::Ok;
    if (!impl_->validate_singleton_id(type, status)) {
        return status;
    }
    if (type >= impl_->singletons_.size()) {
        return Status::Internal;
    }
    Impl::SingletonSlot& slot = impl_->singletons_[type];
    if (bytes != nullptr && size != 0 && slot.data != nullptr) {
        std::memcpy(slot.data.get(), bytes, size);
    }
    slot.present = true;
    return Status::Ok;
}

Status World::remove_singleton_impl(const void* type_key) {
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_singleton(type_key, id, status)) {
        return status;
    }
    if (impl_->current_commands_ != nullptr) {
        impl_->current_commands_->remove_singleton(id);
        return Status::Ok;
    }
    return apply_remove_singleton(id);
}

Status World::apply_remove_singleton(ComponentTypeId type) {
    Status status = Status::Ok;
    if (!impl_->validate_singleton_id(type, status)) {
        return status;
    }
    if (type >= impl_->singletons_.size()) {
        return Status::Internal;
    }
    Impl::SingletonSlot& slot = impl_->singletons_[type];
    if (!slot.present) {
        return Status::NotFound;
    }
    slot.present = false;
    return Status::Ok;
}

bool World::has_singleton_impl(const void* type_key) const {
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_singleton(type_key, id, status)) {
        return false;
    }
    if (id >= impl_->singletons_.size()) {
        return false;
    }
    return impl_->singletons_[id].present;
}

const void* World::singleton_impl(const void* type_key) const {
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_singleton(type_key, id, status)) {
        return nullptr;
    }
    if (id >= impl_->singletons_.size()) {
        return nullptr;
    }
    const Impl::SingletonSlot& slot = impl_->singletons_[id];
    if (!slot.present) {
        return nullptr;
    }
    return slot.data.get();
}

void* World::singleton_mut_impl(const void* type_key) {
    return const_cast<void*>(singleton_impl(type_key));
}

bool World::query_resolve_type(const void* type_key, ComponentTypeId& id) const {
    const auto info = impl_->components_.type_info(type_key);
    if (!info.has_value()) {
        return false;
    }
    if (has_flag(info.value().flags, ComponentFlags::Singleton)) {
        return false;
    }
    id = info.value().id;
    return true;
}

std::size_t World::query_count_ids(const QueryIds& ids) const {
    const std::vector<detail::ArchetypeId> matches = impl_->snapshot_matches(ids);
    std::size_t n = 0;
    for (detail::ArchetypeId arch : matches) {
        n += impl_->store_.entity_count(arch);
    }
    return n;
}

void World::query_visit_ids(const QueryIds& ids,
                            const ComponentTypeId* extra_excludes,
                            std::size_t extra_exclude_count,
                            void (*cb)(Entity, std::uint32_t, std::uint32_t, void*),
                            void* user) const {
    if (extra_excludes == nullptr || extra_exclude_count == 0) {
        query_visit_ids(ids, cb, user);
        return;
    }
    std::vector<ComponentTypeId> merged;
    merged.reserve(ids.exclude_count + extra_exclude_count);
    if (ids.excludes != nullptr && ids.exclude_count > 0) {
        merged.assign(ids.excludes, ids.excludes + ids.exclude_count);
    }
    merged.insert(merged.end(), extra_excludes, extra_excludes + extra_exclude_count);
    QueryIds merged_ids = ids;
    merged_ids.excludes = merged.data();
    merged_ids.exclude_count = merged.size();
    query_visit_ids(merged_ids, cb, user);
}

void World::query_visit_ids(const QueryIds& ids,
                            void (*cb)(Entity, std::uint32_t, std::uint32_t, void*),
                            void* user) const {
    if (cb == nullptr) {
        return;
    }
    const std::vector<detail::ArchetypeId> matches = impl_->snapshot_matches(ids);
    for (detail::ArchetypeId arch : matches) {
        const std::uint32_t cap = impl_->store_.chunk_capacity(arch);
        const std::uint32_t nchunks = impl_->store_.chunk_count(arch);
        if (cap == 0) {
            continue;
        }
        for (std::uint32_t c = 0; c < nchunks; ++c) {
            const std::uint32_t n = impl_->store_.chunk_row_count(arch, c);
            for (std::uint32_t local = 0; local < n; ++local) {
                const std::uint32_t row = c * cap + local;
                cb(impl_->store_.entity_at(arch, row), arch, row, user);
            }
        }
    }
}

void* World::query_component_ptr(std::uint32_t archetype,
                                 std::uint32_t row,
                                 ComponentTypeId id) const {
    return const_cast<void*>(impl_->store_.component_ptr(archetype, row, id));
}

} // namespace ecs
