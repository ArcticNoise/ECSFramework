#pragma once

#include <ecs/EComponentFlags.hpp>
#include <ecs/EStatus.hpp>
#include <ecs/World.hpp>

#include <cstdint>

namespace ecs
{

    struct ComponentDesc
    {
        const char* name = "";
        std::uint16_t size = 0;
        std::uint16_t align = 1;
        EComponentFlags flags = EComponentFlags::None;
    };

    class World::TestAccess
    {
    public:
        static EStatus register_component_desc(World& world, ComponentDesc desc)
        {
            return world.register_component_desc(desc.name, desc.size, desc.align, desc.flags);
        }
    };

    namespace testing
    {

        inline EStatus register_component_desc(World& world, ComponentDesc desc)
        {
            return World::TestAccess::register_component_desc(world, desc);
        }

    } // namespace testing
} // namespace ecs
