#pragma once

#include <ecs/World.hpp>

#include <cstdint>

namespace ecs
{
    class World::CommandSink
    {
    public:
        explicit CommandSink(World& world) noexcept
            : world_(&world)
        {
        }

        Entity create();
        EStatus destroy(Entity entity);
        EStatus add(Entity entity, ComponentTypeId type, const void* bytes, std::uint32_t size);
        EStatus add_span(Entity entity,
                         const ComponentTypeId* types,
                         const void* const* bytes,
                         const std::uint32_t* sizes,
                         std::uint32_t count);
        EStatus remove(Entity entity, ComponentTypeId type);
        EStatus remove_span(Entity entity, const ComponentTypeId* types, std::uint32_t count);
        EStatus set_singleton(ComponentTypeId type, const void* bytes, std::uint32_t size);
        EStatus remove_singleton(ComponentTypeId type);
        EStatus add_relation(Entity source,
                             Entity target,
                             ComponentTypeId relation,
                             const void* payload = nullptr,
                             std::uint32_t payload_size = 0);
        EStatus remove_relation(Entity source, Entity target, ComponentTypeId relation);
        EStatus instantiate_prefab(std::uint32_t index,
                                   std::uint32_t generation,
                                   Entity& out,
                                   const std::uint32_t* node_indices = nullptr,
                                   const std::uint32_t* node_generations = nullptr,
                                   const ComponentTypeId* types = nullptr,
                                   const void* const* bytes = nullptr,
                                   const std::uint32_t* sizes = nullptr,
                                   std::uint32_t override_count = 0);
        EStatus clone_entity(Entity source, Entity& out);
        EStatus array_resize(Entity entity, std::uint16_t array_id, std::uint32_t count);
        EStatus create_n(std::uint32_t count,
                         Entity* out,
                         const ComponentTypeId* types,
                         const void* const* bytes,
                         const std::uint32_t* sizes,
                         std::uint32_t type_count);
        EStatus set_enabled(Entity entity, bool enabled);
        void note_pending(Entity pending, Entity real);

    private:
        World* world_ = nullptr;
    };
} // namespace ecs
