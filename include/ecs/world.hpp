#pragma once

#include <ecs/config.hpp>
#include <ecs/entity.hpp>
#include <ecs/status.hpp>

#include <memory>

namespace ecs {

class World {
public:
    explicit World(WorldConfig config = {});
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    World(World&&) noexcept;
    World& operator=(World&&) noexcept;
    ~World();

    [[nodiscard]] Entity create();
    Status destroy(Entity entity);
    [[nodiscard]] bool alive(Entity entity) const;
    [[nodiscard]] const WorldConfig& config() const;
    [[nodiscard]] EntityIndex living_count() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ecs
