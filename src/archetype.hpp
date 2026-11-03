#pragma once

#include "chunk.hpp"

#include <ecs/ComponentTypeId.hpp>
#include <ecs/Entity.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace ecs::detail
{
    using ArchetypeId = std::uint32_t;

    class ArchetypeStore
    {
    public:
        ArchetypeStore(std::uint32_t chunk_bytes,
                       const ComponentInfo* infos,
                       std::size_t info_count);

        ArchetypeStore(const ArchetypeStore&) = delete;
        ArchetypeStore& operator=(const ArchetypeStore&) = delete;
        ArchetypeStore(ArchetypeStore&&) noexcept = default;
        ArchetypeStore& operator=(ArchetypeStore&&) noexcept = default;
        ~ArchetypeStore() = default;

        [[nodiscard]] ArchetypeId create_or_get(const ComponentTypeId* sorted_ids,
                                                std::size_t count);
        [[nodiscard]] ArchetypeId edge_add(ArchetypeId from, ComponentTypeId type);
        [[nodiscard]] ArchetypeId edge_remove(ArchetypeId from, ComponentTypeId type);

        std::uint32_t insert(ArchetypeId id, Entity entity);
        Entity erase_swap(ArchetypeId id, std::uint32_t row);

        [[nodiscard]] void* column(ArchetypeId id, ComponentTypeId type);
        [[nodiscard]] const void* column(ArchetypeId id, ComponentTypeId type) const;
        [[nodiscard]] void* component_ptr(ArchetypeId id, std::uint32_t row, ComponentTypeId type);
        [[nodiscard]] const void* component_ptr(ArchetypeId id,
                                                std::uint32_t row,
                                                ComponentTypeId type) const;
        void copy_row(ArchetypeId from,
                      std::uint32_t from_row,
                      ArchetypeId to,
                      std::uint32_t to_row);
        [[nodiscard]] bool has_type(ArchetypeId id, ComponentTypeId type) const;
        [[nodiscard]] Entity entity_at(ArchetypeId id, std::uint32_t row) const;
        [[nodiscard]] const std::vector<ComponentTypeId>& signature(ArchetypeId id) const;

        void set_component_infos(const ComponentInfo* infos, std::size_t info_count);

        [[nodiscard]] std::size_t archetype_count() const;
        [[nodiscard]] std::uint32_t entity_count(ArchetypeId id) const;
        [[nodiscard]] std::uint32_t chunk_capacity(ArchetypeId id) const;
        [[nodiscard]] std::uint32_t chunk_count(ArchetypeId id) const;
        [[nodiscard]] std::uint32_t chunk_row_count(ArchetypeId id,
                                                    std::uint32_t chunk_index) const;
        void set_dirty(ArchetypeId id, std::uint32_t row, bool value);
        void clear_all_dirty();
        void set_changed_fast(ArchetypeId id, std::uint32_t row, ComponentTypeId type)
        {
            if (id >= archetypes_.size())
            {
                return;
            }

            Archetype& archetype = archetypes_[id];

            if (archetype.chunk_capacity == 0 || archetype.chunks.empty())
            {
                return;
            }

            const std::uint32_t chunk_index = row / archetype.chunk_capacity;
            const std::uint32_t local = row % archetype.chunk_capacity;

            if (chunk_index >= archetype.chunks.size())
            {
                return;
            }

            archetype.chunks[chunk_index].set_changed_unchecked(type, local);
        }

        void set_mark(ArchetypeId id,
                      std::uint32_t row,
                      ComponentTypeId type,
                      EColumnMark mark,
                      bool value);
        [[nodiscard]] bool test_mark(ArchetypeId id,
                                     std::uint32_t row,
                                     ComponentTypeId type,
                                     EColumnMark mark) const;
        void clear_change_marks();

    private:
        struct Archetype
        {
            ArchetypeId id = 0;
            std::vector<ComponentTypeId> signature;
            std::vector<ComponentInfo> components;
            std::vector<Chunk> chunks;
            std::uint32_t chunk_capacity = 0;
            std::vector<std::pair<ComponentTypeId, ArchetypeId>> add_edges;
            std::vector<std::pair<ComponentTypeId, ArchetypeId>> remove_edges;
        };

        [[nodiscard]] const ComponentInfo* find_info(ComponentTypeId id) const;
        [[nodiscard]] bool mutable_chunk(ArchetypeId id,
                                         std::uint32_t row,
                                         Chunk*& chunk,
                                         std::uint32_t& local);
        [[nodiscard]] bool const_chunk(ArchetypeId id,
                                       std::uint32_t row,
                                       const Chunk*& chunk,
                                       std::uint32_t& local) const;
        ArchetypeId add_archetype(const ComponentTypeId* sorted_ids,
                                  std::size_t count,
                                  std::uint64_t hash);

        std::uint32_t chunk_bytes_ = 0;
        std::vector<ComponentInfo> infos_;
        std::vector<Archetype> archetypes_;
        std::map<std::uint64_t, std::vector<ArchetypeId>> by_hash_;
    };
} // namespace ecs::detail
