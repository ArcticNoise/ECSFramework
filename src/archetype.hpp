#pragma once

#include "chunk.hpp"

#include <ecs/ComponentTypeId.hpp>
#include <ecs/Entity.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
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
        Entity erase_swap_tracked(ArchetypeId id, std::uint32_t row);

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
        void copy_row_marks(ArchetypeId from,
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
        [[nodiscard]] std::uint32_t component_index(ArchetypeId id, ComponentTypeId type) const;
        [[nodiscard]] std::uint32_t component_size(ArchetypeId id,
                                                   std::uint32_t component_index) const;
        [[nodiscard]] const Entity* chunk_entities(ArchetypeId id,
                                                   std::uint32_t chunk,
                                                   std::uint32_t& count) const;
        [[nodiscard]] void* chunk_column(ArchetypeId id,
                                         std::uint32_t chunk,
                                         std::uint32_t component_index);
        [[nodiscard]] std::uint32_t prepare_append_space(ArchetypeId id);
        std::uint32_t append_copied(ArchetypeId id,
                                    const Entity* entities,
                                    std::uint32_t n,
                                    const std::uint32_t* dst_indices,
                                    const void* const* src_columns,
                                    const std::uint32_t* sizes,
                                    std::size_t map_count);
        std::uint32_t append_repeated(ArchetypeId id,
                                      const Entity* entities,
                                      std::uint32_t n,
                                      const void* const* values);
        void fill_mark_span(ArchetypeId id,
                            std::uint32_t row,
                            std::uint32_t count,
                            std::uint32_t component_index,
                            EColumnMark mark);
        void clear_rows();
        void discard_suffix(ArchetypeId id, std::uint32_t chunk, std::uint32_t n);
        void trim_empty_chunks(ArchetypeId id);
        void set_mark(ArchetypeId id,
                      std::uint32_t row,
                      ComponentTypeId type,
                      EColumnMark mark,
                      bool value)
        {
            if (id >= archetypes_.size())
            {
                return;
            }

            Archetype& archetype = archetypes_[id];
            const std::uint32_t cap = archetype.chunk_capacity;

            if (cap == 0 || archetype.chunks.empty())
            {
                return;
            }

            const std::uint32_t chunk_index = row / cap;
            const std::uint32_t local = row % cap;

            if (chunk_index >= archetype.chunks.size())
            {
                return;
            }

            const std::vector<ComponentTypeId>& signature = archetype.signature;
            std::uint32_t column = 0xffffffffu;

            if (signature.size() == 1)
            {
                if (signature[0] == type)
                {
                    column = 0;
                }
            }
            else if (signature.size() == 2)
            {
                if (signature[0] == type)
                {
                    column = 0;
                }
                else if (signature[1] == type)
                {
                    column = 1;
                }
            }
            else
            {
                column = component_index(id, type);
            }

            if (column == 0xffffffffu)
            {
                return;
            }

            Chunk::MarkStorage* storage = mark_page(id, chunk_index, true);

            if (storage == nullptr)
            {
                return;
            }

            archetype.chunks[chunk_index].set_mark(column, local, mark, value, *storage);
        }
        void fill_mark(ArchetypeId id,
                       std::uint32_t chunk,
                       std::uint32_t component_index,
                       std::uint32_t count,
                       EColumnMark mark);
        void fill_column(ArchetypeId id, std::uint32_t component_index, EColumnMark mark);
        [[nodiscard]] bool test_mark(ArchetypeId id,
                                     std::uint32_t chunk,
                                     std::uint32_t component_index,
                                     std::uint32_t local,
                                     EColumnMark mark) const;
        [[nodiscard]] bool column_has_marks(ArchetypeId id,
                                            std::uint32_t chunk,
                                            std::uint32_t component_index,
                                            EColumnMark mark) const;
        void copy_mark_range(ArchetypeId src,
                             std::uint32_t src_chunk,
                             std::uint32_t src_column,
                             std::uint32_t src_local,
                             std::uint32_t count,
                             ArchetypeId dst,
                             std::uint32_t dst_row,
                             std::uint32_t dst_column,
                             EColumnMark mark);
        void clear_change_marks();
        [[nodiscard]] bool any_disabled() const
        {
            return any_disabled_ != 0;
        }
        void set_row_enabled(ArchetypeId id, std::uint32_t row, bool enabled);
        [[nodiscard]] bool row_is_enabled(ArchetypeId id, std::uint32_t row) const;
        // Null when the chunk has no disabled row; otherwise one bit per local row, set when
        // that row is disabled.
        [[nodiscard]] const std::uint64_t* disabled_words(ArchetypeId id,
                                                          std::uint32_t chunk) const;
        [[nodiscard]] std::uint32_t chunk_disabled_count(ArchetypeId id, std::uint32_t chunk) const;
        void copy_enabled_rows(ArchetypeId from,
                               std::uint32_t from_row,
                               ArchetypeId to,
                               std::uint32_t to_row,
                               std::uint32_t count);
        void release_row_enabled(ArchetypeId id, std::uint32_t row);
        void clear_disabled_suffix(ArchetypeId id, std::uint32_t chunk, std::uint32_t n);
        void trim_disabled_pages(ArchetypeId id);
        void clear_disabled_state();
        [[nodiscard]] bool tracks() const
        {
            return track_hot_ != 0;
        }
        [[nodiscard]] bool marks_present() const
        {
            return track_hot_ != 0;
        }
        void request_mark_storage() const;
        [[nodiscard]] Chunk::MarkStorage* mark_page(ArchetypeId id,
                                                    std::uint32_t chunk,
                                                    bool create) const;
        void note_chunk_added(ArchetypeId id) const;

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
            struct DisablePage
            {
                std::uint32_t count = 0;
                std::vector<std::uint64_t> words;
            };
            struct DisableState
            {
                std::uint32_t rows = 0;
                std::vector<DisablePage> pages;
            };
            // A pointer keeps the record small for archetypes that never disable a row.
            std::unique_ptr<DisableState> disabled;
        };

        [[nodiscard]] const ComponentInfo* find_info(ComponentTypeId id) const;
        [[nodiscard]] Chunk* mutable_chunk(ArchetypeId id, std::uint32_t chunk_index);
        [[nodiscard]] const Chunk* const_chunk(ArchetypeId id, std::uint32_t chunk_index) const;
        ArchetypeId add_archetype(const ComponentTypeId* sorted_ids,
                                  std::size_t count,
                                  std::uint64_t hash);

        std::uint32_t chunk_bytes_ = 0;
        mutable std::uint8_t track_hot_ = 0;
        std::uint8_t any_disabled_ = 0;
        std::vector<ComponentInfo> infos_;
        std::vector<Archetype> archetypes_;
        std::map<std::uint64_t, std::vector<ArchetypeId>> by_hash_;
        mutable std::vector<std::vector<std::unique_ptr<Chunk::MarkStorage>>> mark_pages_;

        void trim_empty_chunks_tracked(ArchetypeId id);
        void drop_disabled(Archetype& archetype, std::uint32_t chunk, std::uint32_t n);
        void discard_suffix_tracked(Chunk& chunk_ref,
                                    ArchetypeId id,
                                    std::uint32_t chunk,
                                    std::uint32_t n);
    };
} // namespace ecs::detail
