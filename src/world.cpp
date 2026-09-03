#include "component_registry.hpp"
#include "entity_pool.hpp"

#include <ecs/world.hpp>

namespace ecs {

class World::Impl {
public:
    explicit Impl(WorldConfig config)
        : config_(config),
          pool_(config.max_entities) {}

    WorldConfig config_;
    detail::EntityPool pool_;
    detail::ComponentRegistry components_;
};

World::World(WorldConfig config)
    : impl_(std::make_unique<Impl>(config)) {}

World::World(World&&) noexcept = default;
World& World::operator=(World&&) noexcept = default;
World::~World() = default;

Status World::register_component_impl(const void* type_key,
                                      const char* name,
                                      ComponentFlags flags) {
    return impl_->components_.register_type(type_key, name, flags);
}

Status World::build() {
    return impl_->components_.build();
}

Result<ComponentTypeId> World::component_id_impl(const void* type_key) const {
    return impl_->components_.id_of(type_key);
}

Entity World::create() {
    return impl_->pool_.create();
}

Status World::destroy(Entity entity) {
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

} // namespace ecs
