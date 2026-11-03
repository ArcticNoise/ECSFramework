#include "mark_late_components.hpp"

#include <ecs/Changed.hpp>
#include <ecs/World.hpp>

extern "C" std::size_t ecs_mark_late_changed(ecs::World& world)
{
    std::size_t count = 0;
    world.query<ecs::Changed<const LateB>>().each(
        [&](ecs::Entity, const LateB&)
        {
            ++count;
        });
    return count;
}
