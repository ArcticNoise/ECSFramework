#include "cold_pos.hpp"

#include <ecs/Added.hpp>
#include <ecs/Changed.hpp>
#include <ecs/World.hpp>

extern "C" std::size_t ecs_cold_pos_changed(ecs::World& world)
{
    return world.query<ecs::Changed<const ColdPos>>().count();
}

extern "C" std::size_t ecs_cold_pos_added(ecs::World& world)
{
    return world.query<ecs::Added<const ColdPos>>().count();
}
