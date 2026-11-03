#include "world_impl.hpp"

namespace ecs
{
    bool World::query_resolve_type(const void* type_key, ComponentTypeId& id) const
    {
        const auto info = impl_->components_.type_info(type_key);

        if (!info.has_value())
        {
            return false;
        }

        if (has_flag(info.value().flags, EComponentFlags::Singleton))
        {
            return false;
        }

        id = info.value().id;
        return true;
    }

    std::size_t World::query_count_ids(const QueryIds& ids) const
    {
        std::vector<ComponentTypeId> extra;
        QueryIds merged = ids;

        if (t_query_excludes != nullptr && t_query_exclude_count > 0)
        {
            extra.reserve(ids.exclude_count + t_query_exclude_count);

            if (ids.excludes != nullptr && ids.exclude_count > 0)
            {
                extra.assign(ids.excludes, ids.excludes + ids.exclude_count);
            }

            extra.insert(extra.end(), t_query_excludes, t_query_excludes + t_query_exclude_count);
            merged.excludes = extra.data();
            merged.exclude_count = extra.size();
        }

        const std::vector<detail::ArchetypeId> matches = impl_->snapshot_matches(merged);
        std::size_t n = 0;

        for (detail::ArchetypeId arch : matches)
        {
            n += impl_->store_.entity_count(arch);
        }

        return n;
    }

    void World::query_visit_ids(const QueryIds& ids,
                                void (*cb)(Entity, std::uint32_t, std::uint32_t, void*),
                                void* user) const
    {
        if (cb == nullptr)
        {
            return;
        }

        std::vector<ComponentTypeId> extra;
        QueryIds merged = ids;

        if (t_query_excludes != nullptr && t_query_exclude_count > 0)
        {
            extra.reserve(ids.exclude_count + t_query_exclude_count);

            if (ids.excludes != nullptr && ids.exclude_count > 0)
            {
                extra.assign(ids.excludes, ids.excludes + ids.exclude_count);
            }

            extra.insert(extra.end(), t_query_excludes, t_query_excludes + t_query_exclude_count);
            merged.excludes = extra.data();
            merged.exclude_count = extra.size();
        }

        const std::vector<detail::ArchetypeId> matches = impl_->snapshot_matches(merged);

        for (detail::ArchetypeId arch : matches)
        {
            const std::uint32_t cap = impl_->store_.chunk_capacity(arch);
            const std::uint32_t nchunks = impl_->store_.chunk_count(arch);

            if (cap == 0)
            {
                continue;
            }

            for (std::uint32_t c = 0; c < nchunks; ++c)
            {
                const std::uint32_t n = impl_->store_.chunk_row_count(arch, c);

                for (std::uint32_t local = 0; local < n; ++local)
                {
                    const std::uint32_t row = c * cap + local;
                    cb(impl_->store_.entity_at(arch, row), arch, row, user);
                }
            }
        }
    }

    void* World::query_component_ptr(std::uint32_t archetype,
                                     std::uint32_t row,
                                     ComponentTypeId id) const
    {
        return const_cast<void*>(impl_->store_.component_ptr(archetype, row, id));
    }
} // namespace ecs
