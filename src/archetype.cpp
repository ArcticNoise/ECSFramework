#include "archetype.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace
{
    using ecs::ComponentTypeId;
    using ecs::detail::ArchetypeId;

    constexpr std::uint64_t kFnvOffset = 14695981039346656037ull;
    constexpr std::uint64_t kFnvPrime = 1099511628211ull;

    [[nodiscard]] std::uint64_t fnv1a_64(const ComponentTypeId* ids, std::size_t count)
    {
        std::uint64_t hash = kFnvOffset;

        for (std::size_t i = 0; i < count; ++i)
        {
            const ComponentTypeId id = ids[i];
            hash ^= static_cast<std::uint8_t>(id);
            hash *= kFnvPrime;
            hash ^= static_cast<std::uint8_t>(id >> 8);
            hash *= kFnvPrime;
        }

        return hash;
    }

    [[nodiscard]] bool signature_equals(const std::vector<ComponentTypeId>& signature,
                                        const ComponentTypeId* ids,
                                        std::size_t count)
    {
        if (signature.size() != count)
        {
            return false;
        }

        for (std::size_t i = 0; i < count; ++i)
        {
            if (signature[i] != ids[i])
            {
                return false;
            }
        }

        return true;
    }

    [[nodiscard]] ArchetypeId find_cached_edge(
        const std::vector<std::pair<ComponentTypeId, ArchetypeId>>& edges,
        ComponentTypeId type,
        bool& found)
    {
        for (const auto& edge : edges)
        {
            if (edge.first == type)
            {
                found = true;
                return edge.second;
            }
        }

        found = false;
        return 0;
    }
} // namespace

namespace ecs::detail
{
    ArchetypeStore::ArchetypeStore(std::uint32_t chunk_bytes,
                                   const ComponentInfo* infos,
                                   std::size_t info_count)
        : chunk_bytes_(chunk_bytes)
    {
        if (infos != nullptr && info_count > 0)
        {
            infos_.assign(infos, infos + info_count);
        }

        static_cast<void>(create_or_get(nullptr, 0));
    }

    const ComponentInfo* ArchetypeStore::find_info(ComponentTypeId id) const
    {
        for (const ComponentInfo& info : infos_)
        {
            if (info.id == id)
            {
                return &info;
            }
        }

        return nullptr;
    }

    ArchetypeId ArchetypeStore::add_archetype(const ComponentTypeId* sorted_ids,
                                              std::size_t count,
                                              std::uint64_t hash)
    {
        Archetype archetype;
        archetype.id = static_cast<ArchetypeId>(archetypes_.size());

        if (sorted_ids != nullptr && count > 0)
        {
            archetype.signature.assign(sorted_ids, sorted_ids + count);
            archetype.components.reserve(count);

            for (std::size_t i = 0; i < count; ++i)
            {
                if (const ComponentInfo* info = find_info(sorted_ids[i]); info != nullptr)
                {
                    archetype.components.push_back(*info);
                }
                else
                {
                    archetype.components.push_back(ComponentInfo{sorted_ids[i], 0, 1});
                }
            }
        }

        const ComponentInfo* comps =
            archetype.components.empty() ? nullptr : archetype.components.data();
        archetype.chunks.emplace_back(chunk_bytes_, comps, archetype.components.size());
        archetype.chunk_capacity = archetype.chunks.back().capacity();

        const ArchetypeId id = archetype.id;
        archetypes_.push_back(std::move(archetype));
        by_hash_[hash].push_back(id);
        return id;
    }

    ArchetypeId ArchetypeStore::create_or_get(const ComponentTypeId* sorted_ids, std::size_t count)
    {
        const std::uint64_t hash = fnv1a_64(sorted_ids, count);

        if (const auto it = by_hash_.find(hash); it != by_hash_.end())
        {
            for (ArchetypeId id : it->second)
            {
                if (signature_equals(archetypes_[id].signature, sorted_ids, count))
                {
                    return id;
                }
            }
        }

        return add_archetype(sorted_ids, count, hash);
    }

    ArchetypeId ArchetypeStore::edge_add(ArchetypeId from, ComponentTypeId type)
    {
        if (from >= archetypes_.size())
        {
            return 0;
        }

        bool found = false;
        const ArchetypeId cached = find_cached_edge(archetypes_[from].add_edges, type, found);

        if (found)
        {
            return cached;
        }

        std::vector<ComponentTypeId> next = archetypes_[from].signature;
        const auto it = std::lower_bound(next.begin(), next.end(), type);

        if (it != next.end() && *it == type)
        {
            archetypes_[from].add_edges.emplace_back(type, from);
            return from;
        }

        next.insert(it, type);

        const ArchetypeId to = create_or_get(next.data(), next.size());
        archetypes_[from].add_edges.emplace_back(type, to);
        archetypes_[to].remove_edges.emplace_back(type, from);
        return to;
    }

    ArchetypeId ArchetypeStore::edge_remove(ArchetypeId from, ComponentTypeId type)
    {
        if (from >= archetypes_.size())
        {
            return 0;
        }

        bool found = false;
        const ArchetypeId cached = find_cached_edge(archetypes_[from].remove_edges, type, found);

        if (found)
        {
            return cached;
        }

        std::vector<ComponentTypeId> next = archetypes_[from].signature;
        const auto it = std::lower_bound(next.begin(), next.end(), type);

        if (it == next.end() || *it != type)
        {
            archetypes_[from].remove_edges.emplace_back(type, from);
            return from;
        }

        next.erase(it);

        const ArchetypeId to = create_or_get(next.data(), next.size());
        archetypes_[from].remove_edges.emplace_back(type, to);
        archetypes_[to].add_edges.emplace_back(type, from);
        return to;
    }

    std::uint32_t ArchetypeStore::insert(ArchetypeId id, Entity entity)
    {
        if (id >= archetypes_.size())
        {
            return 0;
        }

        Archetype& archetype = archetypes_[id];

        for (std::size_t i = 0; i < archetype.chunks.size(); ++i)
        {
            Chunk& chunk = archetype.chunks[i];

            if (chunk.count() < chunk.capacity())
            {
                const std::uint32_t local = chunk.insert(entity);
                return static_cast<std::uint32_t>(i) * archetype.chunk_capacity + local;
            }
        }

        const ComponentInfo* comps =
            archetype.components.empty() ? nullptr : archetype.components.data();
        archetype.chunks.emplace_back(chunk_bytes_, comps, archetype.components.size());
        const std::uint32_t local = archetype.chunks.back().insert(entity);
        return static_cast<std::uint32_t>(archetype.chunks.size() - 1) * archetype.chunk_capacity +
               local;
    }

    Entity ArchetypeStore::erase_swap(ArchetypeId id, std::uint32_t row)
    {
        if (id >= archetypes_.size())
        {
            return kNullEntity;
        }

        Archetype& archetype = archetypes_[id];

        if (archetype.chunk_capacity == 0 || archetype.chunks.empty())
        {
            return kNullEntity;
        }

        const std::uint32_t chunk_index = row / archetype.chunk_capacity;
        const std::uint32_t local = row % archetype.chunk_capacity;

        if (chunk_index >= archetype.chunks.size())
        {
            return kNullEntity;
        }

        Chunk& chunk = archetype.chunks[chunk_index];
        Entity moved = kNullEntity;

        if (local < chunk.count() && chunk.count() > 0)
        {
            const std::uint32_t last = chunk.count() - 1;

            if (local != last)
            {
                moved = chunk.entity_at(last);
            }
        }

        chunk.erase_swap(local);

        while (archetype.chunks.size() > 1 && archetype.chunks.back().count() == 0)
        {
            archetype.chunks.pop_back();
        }

        return moved;
    }

    void* ArchetypeStore::column(ArchetypeId id, ComponentTypeId type)
    {
        return const_cast<void*>(static_cast<const ArchetypeStore*>(this)->column(id, type));
    }

    const void* ArchetypeStore::column(ArchetypeId id, ComponentTypeId type) const
    {
        if (id >= archetypes_.size() || archetypes_[id].chunks.empty())
        {
            return nullptr;
        }

        return archetypes_[id].chunks.front().column(type);
    }

    Entity ArchetypeStore::entity_at(ArchetypeId id, std::uint32_t row) const
    {
        if (id >= archetypes_.size())
        {
            return kNullEntity;
        }

        const Archetype& archetype = archetypes_[id];

        if (archetype.chunk_capacity == 0 || archetype.chunks.empty())
        {
            return kNullEntity;
        }

        const std::uint32_t chunk_index = row / archetype.chunk_capacity;
        const std::uint32_t local = row % archetype.chunk_capacity;

        if (chunk_index >= archetype.chunks.size())
        {
            return kNullEntity;
        }

        return archetype.chunks[chunk_index].entity_at(local);
    }

    void* ArchetypeStore::component_ptr(ArchetypeId id, std::uint32_t row, ComponentTypeId type)
    {
        return const_cast<void*>(
            static_cast<const ArchetypeStore*>(this)->component_ptr(id, row, type));
    }

    const void* ArchetypeStore::component_ptr(ArchetypeId id,
                                              std::uint32_t row,
                                              ComponentTypeId type) const
    {
        if (id >= archetypes_.size())
        {
            return nullptr;
        }

        const Archetype& archetype = archetypes_[id];

        if (archetype.chunk_capacity == 0 || archetype.chunks.empty())
        {
            return nullptr;
        }

        const std::uint32_t chunk_index = row / archetype.chunk_capacity;
        const std::uint32_t local = row % archetype.chunk_capacity;

        if (chunk_index >= archetype.chunks.size())
        {
            return nullptr;
        }

        const void* col = archetype.chunks[chunk_index].column(type);

        if (col == nullptr)
        {
            return nullptr;
        }

        std::uint32_t size = 0;

        for (const ComponentInfo& info : archetype.components)
        {
            if (info.id == type)
            {
                size = info.size;
                break;
            }
        }

        if (size == 0)
        {
            return col;
        }

        return static_cast<const std::byte*>(col) + static_cast<std::size_t>(local) * size;
    }

    void ArchetypeStore::copy_row(ArchetypeId from,
                                  std::uint32_t from_row,
                                  ArchetypeId to,
                                  std::uint32_t to_row)
    {
        if (from >= archetypes_.size() || to >= archetypes_.size())
        {
            return;
        }

        const Archetype& src = archetypes_[from];

        for (const ComponentInfo& info : src.components)
        {
            if (info.size == 0)
            {
                continue;
            }

            void* dst = component_ptr(to, to_row, info.id);

            if (dst == nullptr)
            {
                continue;
            }

            const void* src_ptr = component_ptr(from, from_row, info.id);

            if (src_ptr == nullptr)
            {
                continue;
            }

            std::memcpy(dst, src_ptr, info.size);
        }
    }

    bool ArchetypeStore::has_type(ArchetypeId id, ComponentTypeId type) const
    {
        if (id >= archetypes_.size())
        {
            return false;
        }

        const auto& signature = archetypes_[id].signature;
        return std::binary_search(signature.begin(), signature.end(), type);
    }

    const std::vector<ComponentTypeId>& ArchetypeStore::signature(ArchetypeId id) const
    {
        static const std::vector<ComponentTypeId> kEmpty;

        if (id >= archetypes_.size())
        {
            return kEmpty;
        }

        return archetypes_[id].signature;
    }

    void ArchetypeStore::set_component_infos(const ComponentInfo* infos, std::size_t info_count)
    {
        infos_.clear();

        if (infos != nullptr && info_count > 0)
        {
            infos_.assign(infos, infos + info_count);
        }
    }

    std::size_t ArchetypeStore::archetype_count() const
    {
        return archetypes_.size();
    }

    std::uint32_t ArchetypeStore::entity_count(ArchetypeId id) const
    {
        if (id >= archetypes_.size())
        {
            return 0;
        }

        std::uint32_t total = 0;

        for (const Chunk& chunk : archetypes_[id].chunks)
        {
            total += chunk.count();
        }

        return total;
    }

    std::uint32_t ArchetypeStore::chunk_capacity(ArchetypeId id) const
    {
        if (id >= archetypes_.size())
        {
            return 0;
        }

        return archetypes_[id].chunk_capacity;
    }

    std::uint32_t ArchetypeStore::chunk_count(ArchetypeId id) const
    {
        if (id >= archetypes_.size())
        {
            return 0;
        }

        return static_cast<std::uint32_t>(archetypes_[id].chunks.size());
    }

    std::uint32_t ArchetypeStore::chunk_row_count(ArchetypeId id, std::uint32_t chunk_index) const
    {
        if (id >= archetypes_.size())
        {
            return 0;
        }

        const auto& chunks = archetypes_[id].chunks;

        if (chunk_index >= chunks.size())
        {
            return 0;
        }

        return chunks[chunk_index].count();
    }

    std::uint32_t ArchetypeStore::component_index(ArchetypeId id, ComponentTypeId type) const
    {
        if (id >= archetypes_.size())
        {
            return 0xffffffffu;
        }

        const std::vector<ComponentTypeId>& signature = archetypes_[id].signature;
        const auto it = std::lower_bound(signature.begin(), signature.end(), type);

        if (it == signature.end() || *it != type)
        {
            return 0xffffffffu;
        }

        return static_cast<std::uint32_t>(it - signature.begin());
    }

    std::uint32_t ArchetypeStore::component_size(ArchetypeId id,
                                                 std::uint32_t component_index) const
    {
        if (id >= archetypes_.size() || component_index >= archetypes_[id].components.size())
        {
            return 0;
        }

        return archetypes_[id].components[component_index].size;
    }

    const Entity* ArchetypeStore::chunk_entities(ArchetypeId id,
                                                 std::uint32_t chunk,
                                                 std::uint32_t& count) const
    {
        count = 0;

        if (id >= archetypes_.size() || chunk >= archetypes_[id].chunks.size())
        {
            return nullptr;
        }

        const Chunk& chunk_ref = archetypes_[id].chunks[chunk];
        count = chunk_ref.count();
        return chunk_ref.entities();
    }

    void* ArchetypeStore::chunk_column(ArchetypeId id,
                                       std::uint32_t chunk,
                                       std::uint32_t component_index)
    {
        if (id >= archetypes_.size() || chunk >= archetypes_[id].chunks.size())
        {
            return nullptr;
        }

        return archetypes_[id].chunks[chunk].column_at(component_index);
    }

    std::uint32_t ArchetypeStore::prepare_append_space(ArchetypeId id)
    {
        if (id >= archetypes_.size())
        {
            return 0;
        }

        Archetype& archetype = archetypes_[id];

        if (archetype.chunk_capacity == 0)
        {
            return 0;
        }

        if (archetype.chunks.empty() || archetype.chunks.back().count() >= archetype.chunk_capacity)
        {
            const ComponentInfo* comps =
                archetype.components.empty() ? nullptr : archetype.components.data();
            archetype.chunks.emplace_back(chunk_bytes_, comps, archetype.components.size());
        }

        const std::uint32_t used = archetype.chunks.back().count();

        if (used >= archetype.chunk_capacity)
        {
            return 0;
        }

        return archetype.chunk_capacity - used;
    }

    std::uint32_t ArchetypeStore::append_copied(ArchetypeId id,
                                                const Entity* entities,
                                                std::uint32_t n,
                                                const std::uint32_t* dst_indices,
                                                const void* const* src_columns,
                                                const std::uint32_t* sizes,
                                                std::size_t map_count)
    {
        if (id >= archetypes_.size() || archetypes_[id].chunks.empty())
        {
            return 0;
        }

        Archetype& archetype = archetypes_[id];
        Chunk& chunk = archetype.chunks.back();
        const std::uint32_t local =
            chunk.append_mapped(entities, n, dst_indices, src_columns, sizes, map_count);
        const auto chunk_index = static_cast<std::uint32_t>(archetype.chunks.size() - 1);
        return chunk_index * archetype.chunk_capacity + local;
    }

    void ArchetypeStore::discard_suffix(ArchetypeId id, std::uint32_t chunk, std::uint32_t n)
    {
        if (id >= archetypes_.size() || chunk >= archetypes_[id].chunks.size())
        {
            return;
        }

        archetypes_[id].chunks[chunk].discard_suffix(n);
    }

    void ArchetypeStore::trim_empty_chunks(ArchetypeId id)
    {
        if (id >= archetypes_.size())
        {
            return;
        }

        std::vector<Chunk>& chunks = archetypes_[id].chunks;

        while (chunks.size() > 1 && chunks.back().count() == 0)
        {
            chunks.pop_back();
        }
    }
} // namespace ecs::detail
