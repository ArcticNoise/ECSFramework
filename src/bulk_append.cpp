#include "archetype.hpp"

#include <cstring>

namespace ecs::detail
{
    std::uint32_t Chunk::append_repeated(const Entity* src_entities,
                                         std::uint32_t n,
                                         const void* const* values)
    {
        const std::uint32_t local = count_;

        if (n == 0 || src_entities == nullptr)
        {
            return local;
        }

        std::memcpy(entities_ + local, src_entities, static_cast<std::size_t>(n) * sizeof(Entity));

        for (std::size_t column = 0; column < columns_.size(); ++column)
        {
            const std::uint32_t size = column < sizes_.size() ? sizes_[column] : 0;

            if (size == 0 || values == nullptr || values[column] == nullptr ||
                columns_[column] == nullptr)
            {
                continue;
            }

            auto* dst =
                static_cast<std::byte*>(columns_[column]) + static_cast<std::size_t>(local) * size;

            for (std::uint32_t row = 0; row < n; ++row)
            {
                std::memcpy(dst + static_cast<std::size_t>(row) * size, values[column], size);
            }
        }

        count_ += n;
        return local;
    }

    std::uint32_t ArchetypeStore::append_repeated(ArchetypeId id,
                                                  const Entity* entities,
                                                  std::uint32_t n,
                                                  const void* const* values)
    {
        if (id >= archetypes_.size() || archetypes_[id].chunks.empty())
        {
            return 0;
        }

        Archetype& archetype = archetypes_[id];
        Chunk& chunk = archetype.chunks.back();
        const std::uint32_t local = chunk.append_repeated(entities, n, values);
        const auto chunk_index = static_cast<std::uint32_t>(archetype.chunks.size() - 1);
        return chunk_index * archetype.chunk_capacity + local;
    }

    void ArchetypeStore::fill_mark_span(ArchetypeId id,
                                        std::uint32_t row,
                                        std::uint32_t count,
                                        std::uint32_t component_index,
                                        EColumnMark mark)
    {
        if (id >= archetypes_.size() || count == 0 || component_index == 0xffffffffu)
        {
            return;
        }

        Archetype& archetype = archetypes_[id];

        if (archetype.chunk_capacity == 0)
        {
            return;
        }

        const std::uint32_t chunk_index = row / archetype.chunk_capacity;
        const std::uint32_t local = row % archetype.chunk_capacity;
        Chunk* slot = mutable_chunk(id, chunk_index);

        if (slot == nullptr)
        {
            return;
        }

        Chunk::MarkStorage* storage = mark_page(id, chunk_index, true);

        if (storage == nullptr)
        {
            return;
        }

        slot->fill_mark(component_index, local, count, mark, *storage);
    }

    void ArchetypeStore::clear_rows()
    {
        if (any_disabled_ != 0)
        {
            clear_disabled_state();
        }

        for (Archetype& archetype : archetypes_)
        {
            archetype.chunks.clear();
            const ComponentInfo* comps =
                archetype.components.empty() ? nullptr : archetype.components.data();
            archetype.chunks.emplace_back(chunk_bytes_, comps, archetype.components.size());
            archetype.chunk_capacity = archetype.chunks.back().capacity();
        }

        if (track_hot_ == 0)
        {
            mark_pages_.clear();
            return;
        }

        mark_pages_.resize(archetypes_.size());

        for (std::vector<std::unique_ptr<Chunk::MarkStorage>>& pages : mark_pages_)
        {
            pages.clear();
        }
    }
} // namespace ecs::detail
