#include "world_impl.hpp"

#include <cstdint>
#include <shared_mutex>

namespace ecs
{
    bool World::find_relation_id(const void* key, ComponentTypeId& id) const
    {
        if (impl_->relations_ == nullptr)
        {
            return false;
        }

        std::uint16_t relation = 0;

        if (!impl_->relations_->find_id(key, relation))
        {
            return false;
        }

        id = relation;
        return true;
    }

    std::uint32_t World::entity_archetype_id(Entity entity) const
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || entity.index >= impl_->locations_.size())
        {
            return 0xffffffffu;
        }

        return impl_->locations_[entity.index].archetype;
    }

    bool World::entity_column_marked(Entity entity, ComponentTypeId type, bool added) const
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || entity.index >= impl_->locations_.size())
        {
            return false;
        }

        const Impl::Location& loc = impl_->locations_[entity.index];
        const std::uint32_t column = impl_->store_.component_index(loc.archetype, type);

        if (column == 0xffffffffu)
        {
            return false;
        }

        const std::uint32_t cap = impl_->store_.chunk_capacity(loc.archetype);

        if (cap == 0)
        {
            return false;
        }

        const std::uint32_t chunk = loc.row / cap;
        const std::uint32_t local = loc.row % cap;
        return impl_->store_.test_mark(loc.archetype,
                                       chunk,
                                       column,
                                       local,
                                       added ? detail::EColumnMark::Added
                                             : detail::EColumnMark::Changed);
    }

    std::uint64_t World::testing_query_cache_fingerprint() const
    {
        constexpr std::uint64_t kOffset = 14695981039346656037ull;
        constexpr std::uint64_t kPrime = 1099511628211ull;
        std::uint64_t hash = kOffset;
        auto mix_bytes = [&](const void* data, std::size_t size)
        {
            const auto* bytes = static_cast<const unsigned char*>(data);

            for (std::size_t i = 0; i < size; ++i)
            {
                hash ^= bytes[i];
                hash *= kPrime;
            }

            hash ^= static_cast<unsigned char>(size);
            hash *= kPrime;
        };
        auto mix_ids = [&](const std::vector<ComponentTypeId>& ids)
        {
            mix_bytes(ids.empty() ? nullptr : ids.data(), ids.size() * sizeof(ComponentTypeId));
        };
        std::shared_lock<std::shared_mutex> shared(impl_->query_cache_mutex_);

        for (const Impl::QueryCacheEntry& entry : impl_->query_cache_)
        {
            mix_ids(entry.writes);
            mix_ids(entry.reads);
            mix_ids(entry.excludes);
            mix_ids(entry.or_ids);
            mix_bytes(entry.or_groups.empty() ? nullptr : entry.or_groups.data(),
                      entry.or_groups.size() * sizeof(std::uint32_t));
        }

        hash ^= static_cast<std::uint64_t>(impl_->query_cache_.size());
        hash *= kPrime;
        return hash;
    }
} // namespace ecs
