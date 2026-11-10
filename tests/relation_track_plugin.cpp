#include "cold_link.hpp"

#include <ecs/World.hpp>

extern "C" void ecs_cold_each_added(ecs::World& world, int* count)
{
    world.each_relation_added<ColdLink>(
        [&](ecs::Entity, ecs::Entity)
        {
            if (count != nullptr)
            {
                ++*count;
            }
        });
}

extern "C" void ecs_cold_each_changed(ecs::World& world, int* count)
{
    world.each_relation_changed<ColdLink>(
        [&](ecs::Entity, ecs::Entity)
        {
            if (count != nullptr)
            {
                ++*count;
            }
        });
}
