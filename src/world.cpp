#include "archetype.hpp"
#include "command_buffer.hpp"
#include "component_registry.hpp"
#include "entity_pool.hpp"
#include "scheduler.hpp"
#include "testing.hpp"
#include "thread_pool.hpp"

#include <ecs/world.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace ecs {
namespace {

thread_local detail::CommandBuffer* t_commands = nullptr;
thread_local const ComponentTypeId* t_query_excludes = nullptr;
thread_local std::size_t t_query_exclude_count = 0;

constexpr std::uint64_t kFnvOffset = 14695981039346656037ull;
constexpr std::uint64_t kFnvPrime = 1099511628211ull;

void fnv1a_feed(std::uint64_t& hash, const void* data, std::size_t size) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= kFnvPrime;
    }
}

struct ModifiedMark {
    Entity entity{};
    ComponentTypeId type = 0;
};

struct SystemJob {
    World* world = nullptr;
    void (*update)(void*, SystemContext&) = nullptr;
    void* instance = nullptr;
    detail::CommandBuffer* commands = nullptr;
    std::vector<ModifiedMark>* modified = nullptr;
    const ComponentTypeId* excludes = nullptr;
    std::size_t exclude_count = 0;
    float dt = 0.f;
};

thread_local std::vector<ModifiedMark>* t_modified = nullptr;

detail::CommandBuffer* active_commands(detail::CommandBuffer* fallback) {
    return t_commands != nullptr ? t_commands : fallback;
}

} // namespace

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
        // See Chunk::data_: nested deleters need an explicit unique_ptr constructor.
        std::unique_ptr<std::byte, AlignedDeleter> data{nullptr, AlignedDeleter{}};
        std::uint32_t size = 0;
        bool present = false;
    };

    struct EventBlob {
        std::unique_ptr<std::byte, AlignedDeleter> storage{nullptr, AlignedDeleter{64}};
        std::size_t size = 0;
        std::size_t cap = 0;
        std::size_t alignment = 64;

        [[nodiscard]] std::byte* data() { return storage.get(); }
        [[nodiscard]] const std::byte* data() const { return storage.get(); }
        [[nodiscard]] std::size_t byte_size() const { return size; }

        void clear() { size = 0; }

        void swap(EventBlob& other) noexcept {
            storage.swap(other.storage);
            std::swap(size, other.size);
            std::swap(cap, other.cap);
            std::swap(alignment, other.alignment);
        }

        std::size_t append(const void* bytes, std::size_t nbytes, std::size_t align) {
            if (align < 1) {
                align = 1;
            }
            if (align > alignment) {
                reallocate(std::max(cap, size + nbytes + align), align);
            }
            std::size_t offset = size;
            const std::size_t rem = offset % align;
            if (rem != 0) {
                offset += align - rem;
            }
            const std::size_t need = offset + nbytes;
            if (need > cap) {
                std::size_t ncap = cap == 0 ? 256 : cap;
                while (ncap < need) {
                    ncap *= 2;
                }
                reallocate(ncap, alignment);
            }
            if (bytes != nullptr && nbytes != 0 && storage) {
                std::memcpy(storage.get() + offset, bytes, nbytes);
            }
            size = need;
            return offset;
        }

    private:
        void reallocate(std::size_t ncap, std::size_t nalign) {
            if (nalign < 16) {
                nalign = 16;
            }
            void* p = ::operator new(ncap, std::align_val_t{nalign});
            auto next = std::unique_ptr<std::byte, AlignedDeleter>(static_cast<std::byte*>(p),
                                                                   AlignedDeleter{nalign});
            if (storage && size > 0) {
                std::memcpy(next.get(), storage.get(), size);
            }
            storage = std::move(next);
            cap = ncap;
            alignment = nalign;
        }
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
        // See Chunk::data_: nested deleters need an explicit unique_ptr constructor.
        std::unique_ptr<std::byte, SystemInstanceDeleter> instance{nullptr,
                                                                   SystemInstanceDeleter{}};
        std::vector<const void*> write_keys;
        std::vector<const void*> read_keys;
        std::vector<const void*> exclude_keys;
        std::vector<const void*> depends_on_keys;
        std::vector<ComponentTypeId> writes;
        std::vector<ComponentTypeId> reads;
        std::vector<ComponentTypeId> excludes;
        detail::CommandBuffer commands;
        std::vector<ModifiedMark> modified;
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
        std::vector<SingletonSlot> previous = std::move(singletons_);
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
            if (t.id < previous.size()) {
                SingletonSlot& old = previous[t.id];
                if (old.present && old.data && old.size == t.size) {
                    std::memcpy(p, old.data.get(), t.size);
                    slot.present = true;
                }
            }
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
        std::lock_guard<std::mutex> lock(query_cache_mutex_);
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

    struct ObserverFn {
        ObserverKind kind = ObserverKind::Added;
        const void* type_key = nullptr;
        void* fn = nullptr;
        void (*invoke)(void*, Entity, const void*) = nullptr;
        void (*destroy)(void*) = nullptr;
    };

    struct QueuedEvent {
        ObserverKind kind = ObserverKind::Added;
        Entity entity{};
        ComponentTypeId type = 0;
        std::uint32_t size = 0;
        std::uint32_t offset = 0;
    };

    ~Impl() {
        for (ObserverFn& o : observers_) {
            if (o.destroy != nullptr && o.fn != nullptr) {
                o.destroy(o.fn);
                o.fn = nullptr;
            }
        }
    }

    [[nodiscard]] bool has_kind(ObserverKind kind) const {
        const auto i = static_cast<std::uint8_t>(kind);
        return i < 3 && observer_kind_count_[i] > 0;
    }

    [[nodiscard]] bool doomed(Entity entity) const {
        for (Entity d : pending_destroy_) {
            if (d == entity) {
                return true;
            }
        }
        for (Entity d : destroy_batch_) {
            if (d == entity) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool observer_matches(const ObserverFn& o,
                                        ObserverKind kind,
                                        ComponentTypeId type) const {
        if (o.kind != kind) {
            return false;
        }
        const auto info = components_.type_info(o.type_key);
        if (!info.has_value()) {
            return false;
        }
        return info.value().id == type;
    }

    void queue_event(ObserverKind kind, Entity entity, ComponentTypeId type, const void* bytes) {
        if (!has_kind(kind)) {
            return;
        }
        bool any = false;
        for (const ObserverFn& o : observers_) {
            if (observer_matches(o, kind, type)) {
                any = true;
                break;
            }
        }
        if (!any) {
            return;
        }
        const auto info = components_.type_at(type);
        std::size_t align = info.align == 0 ? 1 : static_cast<std::size_t>(info.align);
        const std::size_t offset = event_data_.append(bytes, info.size, align);
        QueuedEvent ev;
        ev.kind = kind;
        ev.entity = entity;
        ev.type = type;
        ev.size = info.size;
        ev.offset = static_cast<std::uint32_t>(offset);
        events_.push_back(ev);
    }

    void fire(ObserverKind kind, Entity entity, ComponentTypeId type, const void* bytes) {
        alignas(64) unsigned char dummy[64]{};
        const void* payload = bytes != nullptr ? bytes : &dummy;
        const std::vector<ObserverFn> snapshot = observers_;
        for (const ObserverFn& o : snapshot) {
            if (o.invoke == nullptr || !observer_matches(o, kind, type)) {
                continue;
            }
            o.invoke(o.fn, entity, payload);
        }
    }

    [[nodiscard]] bool is_one_frame(ComponentTypeId type) const {
        if (type >= components_.type_count()) {
            return false;
        }
        return has_flag(components_.type_at(type).flags, ComponentFlags::OneFrame);
    }

    WorldConfig config_;
    detail::EntityPool pool_;
    detail::ComponentRegistry components_;
    std::vector<std::unique_ptr<char[]>> interned_names_;
    detail::ArchetypeStore store_;
    std::vector<Location> locations_;
    mutable std::vector<QueryCacheEntry> query_cache_;
    std::vector<SingletonSlot> singletons_;
    std::vector<SystemRecord> systems_;
    detail::Scheduler scheduler_;
    detail::CommandBuffer commands_;
    detail::CommandBuffer* current_commands_ = nullptr;
    std::unique_ptr<detail::ThreadPool> thread_pool_;
    mutable std::mutex query_cache_mutex_;
    std::mutex entity_mutex_;
    std::vector<std::pair<Entity, Entity>> pending_realized_;
    std::string last_error_;
    FrameIndex frame_ = 0;
    float dt_ = 0.f;
    bool built_ = false;
    std::vector<ObserverFn> observers_;
    std::uint32_t observer_kind_count_[3]{};
    std::vector<QueuedEvent> events_;
    EventBlob event_data_;
    std::vector<ModifiedMark> modified_;
    std::vector<Entity> pending_destroy_;
    std::vector<Entity> destroy_batch_;
    detail::CommandBuffer observer_commands_;
    int defer_observer_drain_ = 0;
    bool in_update_ = false;
    bool draining_ = false;
    bool stripping_ = false;

    [[nodiscard]] std::uint32_t resolved_threads() const {
        std::uint32_t n = config_.thread_count;
        if (n == 0) {
            n = std::thread::hardware_concurrency();
        }
        if (n < 1) {
            n = 1;
        }
        return n;
    }
};

namespace {

using RegisterDescFn =
    Status (*)(World&, const char*, std::uint32_t, std::uint32_t, ComponentFlags);

RegisterDescFn& erased_component_registrar() {
    static RegisterDescFn fn = nullptr;
    return fn;
}

} // namespace

World::World(WorldConfig config)
    : impl_(std::make_unique<Impl>(config)) {
    // The private registrar is reachable from ecs::testing in this translation unit.
    erased_component_registrar() = [](World& world,
                                      const char* name,
                                      std::uint32_t size,
                                      std::uint32_t align,
                                      ComponentFlags flags) {
        return world.register_component_desc(name, size, align, flags);
    };
}

namespace testing {

Status register_component_desc(World& world, ComponentDesc desc) {
    const RegisterDescFn fn = erased_component_registrar();
    if (fn == nullptr) {
        return Status::Internal;
    }
    return fn(world, desc.name, desc.size, desc.align, desc.flags);
}

} // namespace testing

World::World(World&&) noexcept = default;
World& World::operator=(World&&) noexcept = default;
World::~World() = default;

Status World::register_component_impl(const void* type_key,
                                      const char* name,
                                      ComponentFlags flags,
                                      std::uint32_t size,
                                      std::uint32_t align) {
    if (impl_->built_) {
        return Status::WorldNotBuilt;
    }
    const Status s = impl_->components_.register_type(type_key, name, flags, size, align);
    if (s == Status::Ok) {
        impl_->built_ = false;
    }
    return s;
}

Status World::register_component_desc(const char* name,
                                      std::uint32_t size,
                                      std::uint32_t align,
                                      ComponentFlags flags) {
    if (impl_ == nullptr) {
        return Status::Internal;
    }
    if (name == nullptr || std::string_view(name) == "UNREGISTERED") {
        return Status::InvalidComponent;
    }
    const std::size_t len = std::strlen(name);
    auto stored = std::make_unique<char[]>(len + 1);
    std::memcpy(stored.get(), name, len + 1);
    const char* interned = stored.get();
    impl_->interned_names_.push_back(std::move(stored));
    const Status s = register_component_impl(interned, interned, flags, size, align);
    if (s != Status::Ok) {
        impl_->interned_names_.pop_back();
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
    auto resolve_access = [&](const std::vector<const void*>& keys,
                              std::vector<ComponentTypeId>& out) {
        out.clear();
        out.reserve(keys.size());
        for (const void* key : keys) {
            const auto info = impl_->components_.type_info(key);
            if (!info.has_value()) {
                continue;
            }
            out.push_back(info.value().id);
        }
        Impl::sort_unique(out);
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
        resolve_access(rec.write_keys, entry.writes);
        resolve_access(rec.read_keys, entry.reads);
        entries.push_back(std::move(entry));
    }

    std::vector<const char*> component_names(impl_->components_.type_count(), "");
    for (std::size_t i = 0; i < component_names.size(); ++i) {
        component_names[i] = impl_->components_.name_at(i);
    }
    const Status baked = impl_->scheduler_.bake(std::move(entries),
                                                impl_->config_.strict_unspecified_conflicts,
                                                component_names);
    if (baked != Status::Ok) {
        impl_->last_error_ = impl_->scheduler_.last_error();
        impl_->built_ = false;
        return baked;
    }
    impl_->built_ = true;
    return Status::Ok;
}

void World::run_system_job(void* user) {
    auto* job = static_cast<SystemJob*>(user);
    if (job == nullptr || job->world == nullptr || job->commands == nullptr) {
        return;
    }
    job->commands->clear();
    t_commands = job->commands;
    t_modified = job->modified;
    t_query_excludes = job->excludes;
    t_query_exclude_count = job->exclude_count;
    if (t_modified != nullptr) {
        t_modified->clear();
    }
    SystemContext ctx(*job->world, job->dt);
    if (job->update != nullptr && job->instance != nullptr) {
        job->update(job->instance, ctx);
    }
    t_query_excludes = nullptr;
    t_query_exclude_count = 0;
    t_modified = nullptr;
    t_commands = nullptr;
}

Status World::update(float dt) {
    impl_->dt_ = dt;
    if (!impl_->built_) {
        const Status s = build();
        if (s != Status::Ok) {
            return s;
        }
    }
    impl_->in_update_ = true;
    Status drain_status = drain_observers();
    if (drain_status != Status::Ok) {
        impl_->in_update_ = false;
        return drain_status;
    }
    const std::uint32_t threads = impl_->resolved_threads();
    for (const auto& wave : impl_->scheduler_.waves()) {
        std::vector<SystemJob> jobs(wave.systems.size());
        for (std::size_t i = 0; i < wave.systems.size(); ++i) {
            Impl::SystemRecord& rec = impl_->systems_[wave.systems[i].index];
            rec.commands.clear();
            rec.commands.set_pending_origin(rec.id);
            rec.modified.clear();
            jobs[i].world = this;
            jobs[i].update = rec.update;
            jobs[i].instance = rec.instance ? rec.instance.get() : nullptr;
            jobs[i].commands = &rec.commands;
            jobs[i].modified = &rec.modified;
            jobs[i].excludes = rec.excludes.empty() ? nullptr : rec.excludes.data();
            jobs[i].exclude_count = rec.excludes.size();
            jobs[i].dt = dt;
        }

        bool declared_access = false;
        for (const auto& entry : wave.systems) {
            const Impl::SystemRecord& rec = impl_->systems_[entry.index];
            if (!rec.write_keys.empty() || !rec.read_keys.empty()) {
                declared_access = true;
                break;
            }
        }
        const bool parallel = threads > 1 && wave.systems.size() > 1 && declared_access;
        if (!parallel) {
            for (SystemJob& job : jobs) {
                run_system_job(&job);
            }
        } else {
            if (!impl_->thread_pool_) {
                impl_->thread_pool_ = std::make_unique<detail::ThreadPool>(threads);
            }
            std::vector<detail::ThreadPool::Task> tasks(jobs.size());
            for (std::size_t i = 0; i < jobs.size(); ++i) {
                tasks[i].fn = &World::run_system_job;
                tasks[i].user = &jobs[i];
            }
            impl_->thread_pool_->run(tasks.data(), tasks.size());
        }

        t_commands = nullptr;
        impl_->current_commands_ = nullptr;
        ++impl_->defer_observer_drain_;
        for (const auto& entry : wave.systems) {
            Impl::SystemRecord& rec = impl_->systems_[entry.index];
            static_cast<void>(play_commands(&rec.commands));
            rec.commands.clear();
            for (const ModifiedMark& m : rec.modified) {
                impl_->modified_.push_back(m);
                if (m.entity.index != 0 && m.entity.index < impl_->locations_.size() &&
                    impl_->pool_.alive(m.entity)) {
                    const Impl::Location& loc = impl_->locations_[m.entity.index];
                    impl_->store_.set_dirty(loc.archetype, loc.row, true);
                }
            }
            rec.modified.clear();
        }
        --impl_->defer_observer_drain_;
        drain_status = drain_observers();
        if (drain_status != Status::Ok) {
            impl_->in_update_ = false;
            return drain_status;
        }
    }

    impl_->stripping_ = true;
    ++impl_->defer_observer_drain_;
    impl_->strip_one_frame(*this);
    --impl_->defer_observer_drain_;
    drain_status = drain_observers();
    impl_->stripping_ = false;
    impl_->in_update_ = false;
    if (drain_status != Status::Ok) {
        return drain_status;
    }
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
    static_cast<void>(play_commands(&impl_->commands_));
    impl_->commands_.clear();
}

Result<ComponentTypeId> World::component_id_impl(const void* type_key) const {
    return impl_->components_.id_of(type_key);
}

Status World::register_system_impl(const SystemRegDesc& desc) {
    if (impl_->built_) {
        return Status::WorldNotBuilt;
    }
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
    std::lock_guard<std::mutex> lock(impl_->entity_mutex_);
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

void World::note_pending(Entity pending, Entity real) {
    impl_->pending_realized_.push_back({pending, real});
}

void World::forget_pending_for(Entity real) {
    auto& table = impl_->pending_realized_;
    table.erase(
        std::remove_if(table.begin(),
                       table.end(),
                       [&](const std::pair<Entity, Entity>& pair) { return pair.second == real; }),
        table.end());
}

Entity World::resolve_pending(Entity entity) const {
    if (!detail::is_pending(entity)) {
        return entity;
    }
    for (const auto& pair : impl_->pending_realized_) {
        if (pair.first == entity) {
            return pair.second;
        }
    }
    return entity;
}

Status World::context_add(void* commands,
                          Entity entity,
                          const void* type_key,
                          const void* bytes,
                          std::uint32_t size) {
    auto* buf = static_cast<detail::CommandBuffer*>(commands);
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
    if (impl_->stripping_ && impl_->is_one_frame(id)) {
        return Status::Internal;
    }
    buf->add(entity, id, bytes, size);
    return Status::Ok;
}

Status World::context_remove(void* commands, Entity entity, const void* type_key) {
    auto* buf = static_cast<detail::CommandBuffer*>(commands);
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

Entity World::CommandSink::create() {
    return world_->create();
}

Status World::CommandSink::destroy(Entity entity) {
    return world_->destroy(entity);
}

Status World::CommandSink::add(Entity entity,
                               ComponentTypeId type,
                               const void* bytes,
                               std::uint32_t size) {
    return world_->apply_add(entity, type, bytes, size);
}

Status World::CommandSink::remove(Entity entity, ComponentTypeId type) {
    return world_->apply_remove(entity, type);
}

Status World::CommandSink::set_singleton(ComponentTypeId type,
                                         const void* bytes,
                                         std::uint32_t size) {
    return world_->apply_set_singleton(type, bytes, size);
}

Status World::CommandSink::remove_singleton(ComponentTypeId type) {
    return world_->apply_remove_singleton(type);
}

void World::CommandSink::note_pending(Entity pending, Entity real) {
    world_->note_pending(pending, real);
}

Status World::play_commands(void* commands) {
    auto* buf = static_cast<detail::CommandBuffer*>(commands);
    if (buf == nullptr) {
        return Status::Internal;
    }
    CommandSink sink{*this};
    return buf->playback(sink);
}

Entity World::create() {
    if (detail::CommandBuffer* buf = active_commands(impl_->current_commands_)) {
        return buf->create(*this);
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
    if (detail::CommandBuffer* buf = active_commands(impl_->current_commands_)) {
        if (entity.is_null()) {
            return Status::InvalidEntity;
        }
        buf->destroy(entity);
        return Status::Ok;
    }
    entity = resolve_pending(entity);
    if (!impl_->pool_.alive(entity) || impl_->doomed(entity)) {
        return Status::InvalidEntity;
    }
    if (!impl_->has_kind(ObserverKind::Removed)) {
        impl_->detach(entity);
        const Status s = impl_->pool_.destroy(entity);
        forget_pending_for(entity);
        return s;
    }
    const Impl::Location loc = impl_->locations_[entity.index];
    const std::vector<ComponentTypeId> sig = impl_->store_.signature(loc.archetype);
    for (ComponentTypeId type : sig) {
        const void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, type);
        impl_->queue_event(ObserverKind::Removed, entity, type, ptr);
    }
    impl_->detach(entity);
    impl_->pending_destroy_.push_back(entity);
    if (!impl_->in_update_ && impl_->defer_observer_drain_ == 0 && !impl_->draining_) {
        return drain_observers();
    }
    return Status::Ok;
}

bool World::alive(Entity entity) const {
    return impl_->pool_.alive(resolve_pending(entity));
}

const WorldConfig& World::config() const {
    return impl_->config_;
}

EntityIndex World::living_count() const {
    return impl_->pool_.living_count();
}

std::uint64_t World::state_hash() const {
    std::uint64_t hash = kFnvOffset;
    const EntityIndex hi = impl_->pool_.high_water();
    for (EntityIndex i = 1; i < hi; ++i) {
        if (!impl_->pool_.slot_alive(i) || i >= impl_->locations_.size()) {
            continue;
        }
        const EntityGeneration gen = impl_->pool_.generation_at(i);
        fnv1a_feed(hash, &i, sizeof(i));
        fnv1a_feed(hash, &gen, sizeof(gen));
        const Impl::Location& loc = impl_->locations_[i];
        const std::vector<ComponentTypeId>& sig = impl_->store_.signature(loc.archetype);
        for (ComponentTypeId type : sig) {
            fnv1a_feed(hash, &type, sizeof(type));
            const void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, type);
            const auto info = impl_->components_.type_at(type);
            if (ptr != nullptr && info.size != 0) {
                fnv1a_feed(hash, ptr, info.size);
            }
        }
    }

    const std::size_t n = impl_->components_.type_count();
    for (std::size_t i = 0; i < n; ++i) {
        const auto t = impl_->components_.type_at(i);
        if (!has_flag(t.flags, ComponentFlags::Singleton) || t.id >= impl_->singletons_.size()) {
            continue;
        }
        const Impl::SingletonSlot& slot = impl_->singletons_[t.id];
        if (!slot.present) {
            continue;
        }
        fnv1a_feed(hash, &t.id, sizeof(t.id));
        if (slot.data && slot.size != 0) {
            fnv1a_feed(hash, slot.data.get(), slot.size);
        }
    }
    return hash;
}

Status World::add_impl(Entity entity, const void* type_key, const void* bytes, std::uint32_t size) {
    if (detail::CommandBuffer* buf = active_commands(impl_->current_commands_)) {
        return context_add(buf, entity, type_key, bytes, size);
    }
    entity = resolve_pending(entity);
    if (!impl_->pool_.alive(entity) || impl_->doomed(entity)) {
        return Status::InvalidEntity;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return status;
    }
    const Status s = apply_add(entity, id, bytes, size);
    if (s == Status::Ok && !impl_->in_update_ && impl_->defer_observer_drain_ == 0 &&
        !impl_->draining_) {
        const Status d = drain_observers();
        return d != Status::Ok ? d : s;
    }
    return s;
}

Status World::apply_add(Entity entity,
                        ComponentTypeId type,
                        const void* bytes,
                        std::uint32_t size) {
    entity = resolve_pending(entity);
    if (!impl_->pool_.alive(entity) || impl_->doomed(entity)) {
        return Status::InvalidEntity;
    }
    Status status = Status::Ok;
    if (!impl_->validate_regular_id(type, status)) {
        return status;
    }
    if (impl_->stripping_ && impl_->is_one_frame(type)) {
        return Status::Internal;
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
    impl_->queue_event(ObserverKind::Added, entity, type, ptr != nullptr ? ptr : bytes);
    return Status::Ok;
}

Status World::set_impl(Entity entity, const void* type_key, const void* bytes, std::uint32_t size) {
    if (detail::CommandBuffer* buf = active_commands(impl_->current_commands_)) {
        if (entity.is_null()) {
            return Status::InvalidEntity;
        }
        ComponentTypeId id = 0;
        Status status = Status::Ok;
        if (!impl_->resolve_regular(type_key, id, status)) {
            return status;
        }
        if (impl_->pool_.alive(entity) && !impl_->doomed(entity)) {
            const Impl::Location& loc = impl_->locations_[entity.index];
            if (impl_->store_.has_type(loc.archetype, id)) {
                void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, id);
                if (ptr != nullptr && bytes != nullptr && size != 0) {
                    std::memcpy(ptr, bytes, size);
                }
                mark_modified(entity, id);
                return Status::Ok;
            }
        }
        return context_add(buf, entity, type_key, bytes, size);
    }
    entity = resolve_pending(entity);
    if (!impl_->pool_.alive(entity) || impl_->doomed(entity)) {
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
    mark_modified(entity, id);
    if (!impl_->in_update_ && impl_->defer_observer_drain_ == 0 && !impl_->draining_) {
        const Status d = drain_observers();
        return d != Status::Ok ? d : Status::Ok;
    }
    return Status::Ok;
}

Status World::remove_impl(Entity entity, const void* type_key) {
    if (detail::CommandBuffer* buf = active_commands(impl_->current_commands_)) {
        return context_remove(buf, entity, type_key);
    }
    entity = resolve_pending(entity);
    if (!impl_->pool_.alive(entity) || impl_->doomed(entity)) {
        return Status::InvalidEntity;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return status;
    }
    const Status s = apply_remove(entity, id);
    if (s == Status::Ok && !impl_->in_update_ && impl_->defer_observer_drain_ == 0 &&
        !impl_->draining_) {
        const Status d = drain_observers();
        return d != Status::Ok ? d : s;
    }
    return s;
}

Status World::apply_remove(Entity entity, ComponentTypeId type) {
    entity = resolve_pending(entity);
    if (!impl_->pool_.alive(entity) || impl_->doomed(entity)) {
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
    const void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, type);
    impl_->queue_event(ObserverKind::Removed, entity, type, ptr);
    const detail::ArchetypeId dst = impl_->store_.edge_remove(loc.archetype, type);
    impl_->move_to(entity, dst);
    return Status::Ok;
}

bool World::has_impl(Entity entity, const void* type_key) const {
    entity = resolve_pending(entity);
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
    entity = resolve_pending(entity);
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
    void* ptr = const_cast<void*>(get_impl(entity, type_key));
    if (ptr == nullptr) {
        return nullptr;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (impl_->resolve_regular(type_key, id, status)) {
        mark_modified(resolve_pending(entity), id);
    }
    return ptr;
}

Status World::set_singleton_impl(const void* type_key, const void* bytes, std::uint32_t size) {
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_singleton(type_key, id, status)) {
        return status;
    }
    if (detail::CommandBuffer* buf = active_commands(impl_->current_commands_)) {
        if (impl_->stripping_ && impl_->is_one_frame(id) &&
            (id >= impl_->singletons_.size() || !impl_->singletons_[id].present)) {
            return Status::Internal;
        }
        buf->set_singleton(id, bytes, size);
        return Status::Ok;
    }
    const Status s = apply_set_singleton(id, bytes, size);
    if (s == Status::Ok && !impl_->in_update_ && impl_->defer_observer_drain_ == 0 &&
        !impl_->draining_) {
        const Status d = drain_observers();
        return d != Status::Ok ? d : s;
    }
    return s;
}

Status World::apply_set_singleton(ComponentTypeId type, const void* bytes, std::uint32_t size) {
    Status status = Status::Ok;
    if (!impl_->validate_singleton_id(type, status)) {
        return status;
    }
    if (type >= impl_->singletons_.size()) {
        return Status::Internal;
    }
    if (impl_->stripping_ && impl_->is_one_frame(type) && !impl_->singletons_[type].present) {
        return Status::Internal;
    }
    Impl::SingletonSlot& slot = impl_->singletons_[type];
    const bool added = !slot.present;
    if (bytes != nullptr && size != 0 && slot.data != nullptr) {
        std::memcpy(slot.data.get(), bytes, size);
    }
    slot.present = true;
    const void* ptr = slot.data != nullptr ? slot.data.get() : bytes;
    if (added) {
        impl_->queue_event(ObserverKind::Added, kNullEntity, type, ptr);
    } else {
        mark_modified(kNullEntity, type);
    }
    return Status::Ok;
}

Status World::remove_singleton_impl(const void* type_key) {
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_singleton(type_key, id, status)) {
        return status;
    }
    if (detail::CommandBuffer* buf = active_commands(impl_->current_commands_)) {
        buf->remove_singleton(id);
        return Status::Ok;
    }
    const Status s = apply_remove_singleton(id);
    if (s == Status::Ok && !impl_->in_update_ && impl_->defer_observer_drain_ == 0 &&
        !impl_->draining_) {
        const Status d = drain_observers();
        return d != Status::Ok ? d : s;
    }
    return s;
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
    const void* ptr = slot.data != nullptr ? slot.data.get() : nullptr;
    impl_->queue_event(ObserverKind::Removed, kNullEntity, type, ptr);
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
    void* ptr = const_cast<void*>(singleton_impl(type_key));
    if (ptr == nullptr) {
        return nullptr;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (impl_->resolve_singleton(type_key, id, status)) {
        mark_modified(kNullEntity, id);
    }
    return ptr;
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
    std::vector<ComponentTypeId> extra;
    QueryIds merged = ids;
    if (t_query_excludes != nullptr && t_query_exclude_count > 0) {
        extra.reserve(ids.exclude_count + t_query_exclude_count);
        if (ids.excludes != nullptr && ids.exclude_count > 0) {
            extra.assign(ids.excludes, ids.excludes + ids.exclude_count);
        }
        extra.insert(extra.end(), t_query_excludes, t_query_excludes + t_query_exclude_count);
        merged.excludes = extra.data();
        merged.exclude_count = extra.size();
    }
    const std::vector<detail::ArchetypeId> matches = impl_->snapshot_matches(merged);
    std::size_t n = 0;
    for (detail::ArchetypeId arch : matches) {
        n += impl_->store_.entity_count(arch);
    }
    return n;
}

void World::query_visit_ids(const QueryIds& ids,
                            void (*cb)(Entity, std::uint32_t, std::uint32_t, void*),
                            void* user) const {
    if (cb == nullptr) {
        return;
    }
    std::vector<ComponentTypeId> extra;
    QueryIds merged = ids;
    if (t_query_excludes != nullptr && t_query_exclude_count > 0) {
        extra.reserve(ids.exclude_count + t_query_exclude_count);
        if (ids.excludes != nullptr && ids.exclude_count > 0) {
            extra.assign(ids.excludes, ids.excludes + ids.exclude_count);
        }
        extra.insert(extra.end(), t_query_excludes, t_query_excludes + t_query_exclude_count);
        merged.excludes = extra.data();
        merged.exclude_count = extra.size();
    }
    const std::vector<detail::ArchetypeId> matches = impl_->snapshot_matches(merged);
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

Status World::observer_impl(ObserverKind kind,
                            const void* type_key,
                            void* fn,
                            void (*invoke)(void*, Entity, const void*),
                            void (*destroy)(void*)) {
    if (fn == nullptr || invoke == nullptr || destroy == nullptr) {
        if (destroy != nullptr && fn != nullptr) {
            destroy(fn);
        }
        return Status::Internal;
    }
    const auto i = static_cast<std::uint8_t>(kind);
    if (i > 2) {
        destroy(fn);
        return Status::Internal;
    }
    Impl::ObserverFn rec;
    rec.kind = kind;
    rec.type_key = type_key;
    rec.fn = fn;
    rec.invoke = invoke;
    rec.destroy = destroy;
    impl_->observers_.push_back(rec);
    ++impl_->observer_kind_count_[i];
    return Status::Ok;
}

void World::mark_modified(Entity entity, ComponentTypeId type) {
    if (!impl_->has_kind(ObserverKind::Modified)) {
        return;
    }
    if (type >= impl_->components_.type_count()) {
        return;
    }
    const auto info = impl_->components_.type_at(type);
    ModifiedMark mark{};
    mark.type = type;
    if (has_flag(info.flags, ComponentFlags::Singleton)) {
        mark.entity = kNullEntity;
        if (t_modified != nullptr) {
            t_modified->push_back(mark);
            return;
        }
        impl_->modified_.push_back(mark);
        return;
    }
    entity = resolve_pending(entity);
    if (!impl_->pool_.alive(entity) || impl_->doomed(entity)) {
        return;
    }
    if (entity.index >= impl_->locations_.size()) {
        return;
    }
    mark.entity = entity;
    if (t_modified != nullptr) {
        t_modified->push_back(mark);
        return;
    }
    const Impl::Location& loc = impl_->locations_[entity.index];
    impl_->store_.set_dirty(loc.archetype, loc.row, true);
    impl_->modified_.push_back(mark);
}

void World::mark_modified_at(std::uint32_t archetype, std::uint32_t row, ComponentTypeId type) {
    const Entity e = impl_->store_.entity_at(archetype, row);
    mark_modified(e, type);
}

void World::after_query_each() {
    if (!impl_->in_update_ && impl_->defer_observer_drain_ == 0 && !impl_->draining_) {
        static_cast<void>(drain_observers());
    }
}

Status World::drain_observers() {
    if (impl_->draining_ || impl_->defer_observer_drain_ > 0) {
        return Status::Ok;
    }
    impl_->draining_ = true;
    Status st = Status::Ok;
    std::uint32_t fired = 0;
    constexpr std::uint32_t kCeiling = 1'000'000;

    while (st == Status::Ok) {
        std::vector<Impl::QueuedEvent> structural;
        structural.swap(impl_->events_);
        Impl::EventBlob data;
        data.swap(impl_->event_data_);
        impl_->destroy_batch_.swap(impl_->pending_destroy_);
        const bool have_commands = impl_->observer_commands_.size() > 0;
        const bool have_destroy = !impl_->destroy_batch_.empty();

        if (!structural.empty() || have_destroy) {
            std::stable_sort(structural.begin(),
                             structural.end(),
                             [](const Impl::QueuedEvent& a, const Impl::QueuedEvent& b) {
                                 if (a.type != b.type) {
                                     return a.type < b.type;
                                 }
                                 if (a.entity < b.entity) {
                                     return true;
                                 }
                                 if (b.entity < a.entity) {
                                     return false;
                                 }
                                 return static_cast<std::uint8_t>(a.kind) <
                                        static_cast<std::uint8_t>(b.kind);
                             });
            impl_->current_commands_ = &impl_->observer_commands_;
            for (const Impl::QueuedEvent& ev : structural) {
                if (++fired > kCeiling) {
                    st = Status::Internal;
                    break;
                }
                const void* bytes = nullptr;
                if (ev.size != 0 &&
                    static_cast<std::size_t>(ev.offset) + ev.size <= data.byte_size()) {
                    bytes = data.data() + ev.offset;
                }
                impl_->fire(ev.kind, ev.entity, ev.type, bytes);
            }
            impl_->current_commands_ = nullptr;
            t_commands = nullptr;

            for (Entity e : impl_->destroy_batch_) {
                if (impl_->pool_.alive(e)) {
                    static_cast<void>(impl_->pool_.destroy(e));
                }
                forget_pending_for(e);
            }
            impl_->destroy_batch_.clear();

            if (st != Status::Ok) {
                break;
            }
            static_cast<void>(play_commands(&impl_->observer_commands_));
            impl_->observer_commands_.clear();
            continue;
        }

        std::vector<ModifiedMark> modified;
        modified.swap(impl_->modified_);
        if (!modified.empty()) {
            std::sort(modified.begin(),
                      modified.end(),
                      [](const ModifiedMark& a, const ModifiedMark& b) {
                          if (a.type != b.type) {
                              return a.type < b.type;
                          }
                          return a.entity < b.entity;
                      });
            modified.erase(std::unique(modified.begin(),
                                       modified.end(),
                                       [](const ModifiedMark& a, const ModifiedMark& b) {
                                           return a.type == b.type && a.entity == b.entity;
                                       }),
                           modified.end());

            impl_->current_commands_ = &impl_->observer_commands_;
            for (const ModifiedMark& m : modified) {
                if (++fired > kCeiling) {
                    st = Status::Internal;
                    break;
                }
                if (m.type >= impl_->components_.type_count()) {
                    continue;
                }
                const auto info = impl_->components_.type_at(m.type);
                const void* ptr = nullptr;
                Entity e = m.entity;
                if (has_flag(info.flags, ComponentFlags::Singleton)) {
                    if (m.type < impl_->singletons_.size() && impl_->singletons_[m.type].present) {
                        ptr = impl_->singletons_[m.type].data.get();
                        impl_->fire(ObserverKind::Modified, kNullEntity, m.type, ptr);
                    }
                    continue;
                }
                e = resolve_pending(e);
                if (!impl_->pool_.alive(e) || impl_->doomed(e) ||
                    e.index >= impl_->locations_.size()) {
                    continue;
                }
                const Impl::Location& loc = impl_->locations_[e.index];
                if (!impl_->store_.has_type(loc.archetype, m.type)) {
                    continue;
                }
                ptr = impl_->store_.component_ptr(loc.archetype, loc.row, m.type);
                impl_->fire(ObserverKind::Modified, e, m.type, ptr);
            }
            impl_->current_commands_ = nullptr;
            t_commands = nullptr;
            impl_->store_.clear_all_dirty();

            if (st != Status::Ok) {
                break;
            }
            static_cast<void>(play_commands(&impl_->observer_commands_));
            impl_->observer_commands_.clear();
            continue;
        }

        if (have_commands) {
            t_commands = nullptr;
            impl_->current_commands_ = nullptr;
            static_cast<void>(play_commands(&impl_->observer_commands_));
            impl_->observer_commands_.clear();
            continue;
        }
        break;
    }

    impl_->draining_ = false;
    if (st != Status::Ok) {
        impl_->last_error_ = "observer drain exceeded 1000000 events";
    }
    return st;
}

} // namespace ecs
