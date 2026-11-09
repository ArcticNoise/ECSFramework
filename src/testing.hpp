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

        template <typename R>
        static std::size_t relation_slot_capacity(const World& world, Entity source)
        {
            return world.relation_slot_capacity(World::component_type_key<R>(), source);
        }

        template <typename R>
        static std::size_t relation_link_capacity(const World& world, Entity source)
        {
            return world.relation_link_capacity(World::component_type_key<R>(), source);
        }

        static std::size_t relation_retained_bytes(const World& world)
        {
            return world.relation_retained_bytes();
        }
    };

    namespace testing
    {
        inline EStatus register_component_desc(World& world, ComponentDesc desc)
        {
            return World::TestAccess::register_component_desc(world, desc);
        }

        template <typename R>
        std::size_t relation_slot_capacity(const World& world, Entity source)
        {
            return World::TestAccess::relation_slot_capacity<R>(world, source);
        }

        template <typename R>
        std::size_t relation_link_capacity(const World& world, Entity source)
        {
            return World::TestAccess::relation_link_capacity<R>(world, source);
        }

        inline std::size_t relation_retained_bytes(const World& world)
        {
            return World::TestAccess::relation_retained_bytes(world);
        }
    } // namespace testing
} // namespace ecs
