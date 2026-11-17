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

        static std::uint32_t chunk_capacity(const World& world, Entity entity)
        {
            return world.testing_chunk_capacity(entity);
        }

        static std::uint32_t row_bytes(const World& world, Entity entity)
        {
            return world.testing_row_bytes(entity);
        }

        static bool names_allocated(const World& world)
        {
            return world.testing_names_allocated();
        }

        // True while any OnModified observer, type-wide or watch hook, is registered.
        static bool records_modified(const World& world)
        {
            return world.query_tracks_modified();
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

        inline std::uint32_t chunk_capacity(const World& world, Entity entity)
        {
            return World::TestAccess::chunk_capacity(world, entity);
        }

        inline std::uint32_t row_bytes(const World& world, Entity entity)
        {
            return World::TestAccess::row_bytes(world, entity);
        }

        inline bool names_allocated(const World& world)
        {
            return World::TestAccess::names_allocated(world);
        }

        inline bool records_modified(const World& world)
        {
            return World::TestAccess::records_modified(world);
        }
    } // namespace testing
} // namespace ecs
