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
};

World::World(WorldConfig config)
    : impl_(std::make_unique<Impl>(config)) {}

World::World(World&&) noexcept = default;
World& World::operator=(World&&) noexcept = default;
World::~World() = default;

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
