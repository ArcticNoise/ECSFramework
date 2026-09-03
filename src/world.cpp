#include "archetype.hpp"
#include "component_registry.hpp"
#include "entity_pool.hpp"

#include <ecs/world.hpp>

#include <cstring>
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

    WorldConfig config_;
    detail::EntityPool pool_;
    detail::ComponentRegistry components_;
    detail::ArchetypeStore store_;
    std::vector<Location> locations_;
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
    return impl_->components_.register_type(type_key, name, flags, size, align);
}

Status World::build() {
    const Status s = impl_->components_.build();
    if (s != Status::Ok) {
        return s;
    }
    impl_->refresh_store_infos();
    return Status::Ok;
}

Result<ComponentTypeId> World::component_id_impl(const void* type_key) const {
    return impl_->components_.id_of(type_key);
}

Entity World::create() {
    const Entity e = impl_->pool_.create();
    if (e.is_null()) {
        return e;
    }
    const std::uint32_t row = impl_->store_.insert(0, e);
    impl_->locations_[e.index] = Impl::Location{0, row};
    return e;
}

Status World::destroy(Entity entity) {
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
    if (!impl_->pool_.alive(entity)) {
        return Status::InvalidEntity;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return status;
    }
    Impl::Location& loc = impl_->locations_[entity.index];
    if (impl_->store_.has_type(loc.archetype, id)) {
        return Status::AlreadyExists;
    }
    const detail::ArchetypeId dst = impl_->store_.edge_add(loc.archetype, id);
    impl_->move_to(entity, dst);
    void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, id);
    if (ptr != nullptr && bytes != nullptr && size != 0) {
        std::memcpy(ptr, bytes, size);
    }
    return Status::Ok;
}

Status World::set_impl(Entity entity, const void* type_key, const void* bytes, std::uint32_t size) {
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
        return Status::NotFound;
    }
    const detail::ArchetypeId dst = impl_->store_.edge_remove(loc.archetype, id);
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

} // namespace ecs
