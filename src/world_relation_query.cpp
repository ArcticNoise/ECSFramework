#include "world_impl.hpp"

#include <algorithm>
#include <cstdint>

namespace ecs
{
    bool World::find_relation_id(const void* key, ComponentTypeId& id) const
    {
        if (!impl_->built_ || impl_->relations_ == nullptr)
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

    std::size_t World::query_archetype_total() const
    {
        return impl_->store_.archetype_count();
    }

    bool World::relation_source_in(Entity source,
                                   const std::uint32_t* matches,
                                   std::size_t count) const
    {
        if (!impl_->pool_.alive(source) || source.index >= impl_->locations_.size())
        {
            return false;
        }

        return std::binary_search(matches,
                                  matches + count,
                                  impl_->locations_[source.index].archetype);
    }

    void World::relation_sources(ComponentTypeId relation,
                                 Entity target,
                                 bool to,
                                 void* user,
                                 void (*fn)(void*, Entity)) const
    {
        const auto id = static_cast<std::uint16_t>(relation);

        if (to)
        {
            impl_->relations_->each_to(id, resolve_pending(target), user, fn);
        }
        else
        {
            impl_->relations_->each_source(id, user, fn);
        }
    }

    bool World::relation_has_target(ComponentTypeId relation, Entity source) const
    {
        return !impl_->relations_->first_target(static_cast<std::uint16_t>(relation), source)
                    .is_null();
    }

    const void* World::relation_component(Entity source, ComponentTypeId type) const
    {
        if (type >= impl_->components_.type_count())
        {
            return nullptr;
        }

        const Impl::Location& loc = impl_->locations_[source.index];
        return impl_->store_.component_ptr(loc.archetype, loc.row, type);
    }

    void* World::relation_payload(ComponentTypeId relation, Entity source, Entity target) const
    {
        const void* ptr = impl_->relations_->payload_ptr(static_cast<std::uint16_t>(relation),
                                                         source,
                                                         resolve_pending(target));
        return const_cast<void*>(ptr);
    }

    void World::relation_payload_written(ComponentTypeId relation, Entity source, Entity target)
    {
        const auto id = static_cast<std::uint16_t>(relation);
        target = resolve_pending(target);
        impl_->relations_->note_written(id, source, target);
        impl_->fire_relation(EObserverKind::Modified,
                             impl_->relations_->key_at(id),
                             source,
                             target);

        if (!impl_->relation_draining_ && impl_->relation_overflow_)
        {
            impl_->relation_overflow_ = false;
            note_status(EStatus::Internal, "set_relation");
        }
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
} // namespace ecs
