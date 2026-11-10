#include "world_impl.hpp"

#include <cstdint>
#include <vector>

namespace ecs
{
    EStatus World::register_relation_impl(const void* type_key,
                                          const char* name,
                                          ERelationCleanup cleanup,
                                          ERelationFlags flags,
                                          std::uint32_t payload_size,
                                          std::uint32_t payload_align)
    {
        if (impl_->built_)
        {
            return EStatus::WorldNotBuilt;
        }

        if (impl_->relations_ == nullptr)
        {
            impl_->relations_ = std::make_unique<detail::RelationStore>();
        }

        detail::RelationStore::Desc desc;
        desc.key = type_key;
        desc.name = name;
        desc.cleanup = cleanup;
        desc.flags = flags;
        const EStatus status = impl_->relations_->register_type(desc);

        if (status == EStatus::Ok)
        {
            static_cast<void>(
                impl_->relations_->set_payload_layout(type_key, payload_size, payload_align));
            impl_->built_ = false;
        }

        return status;
    }

    EStatus World::apply_add_relation(ComponentTypeId relation,
                                      Entity source,
                                      Entity target,
                                      const void* payload,
                                      std::uint32_t payload_size)
    {
        if (impl_->relations_ == nullptr || !impl_->relations_->built())
        {
            return EStatus::InvalidComponent;
        }

        if (!impl_->pool_.alive(source) || !impl_->pool_.alive(target) || impl_->doomed(source) ||
            impl_->doomed(target) || impl_->relations_->cascade_contains(source.index) ||
            impl_->relations_->cascade_contains(target.index))
        {
            return EStatus::InvalidEntity;
        }

        const std::uint32_t expected = impl_->relations_->payload_size_at(relation);

        if (payload_size != 0 && payload_size != expected)
        {
            return EStatus::InvalidComponent;
        }

        const void* bytes = payload_size == 0 ? nullptr : payload;
        const detail::RelationStore::AddOutcome outcome =
            impl_->relations_->add(relation, source, target);

        if (outcome.status == EStatus::Ok)
        {
            if (outcome.replaced)
            {
                impl_->relations_->erase_payload(relation, source, outcome.previous);
            }

            impl_->relations_->write_payload(relation, source, target, bytes);
        }

        if (outcome.status != EStatus::Ok)
        {
            return outcome.status;
        }

        const void* key = impl_->relations_->key_at(relation);

        if (outcome.replaced)
        {
            impl_->fire_relation(EObserverKind::Removed, key, source, outcome.previous);
            impl_->fire_relation(EObserverKind::Modified, key, source, target);
        }
        else
        {
            impl_->fire_relation(EObserverKind::Added, key, source, target);
        }

        if (!impl_->relation_draining_ && impl_->relation_overflow_)
        {
            impl_->relation_overflow_ = false;
            return EStatus::Internal;
        }

        return EStatus::Ok;
    }

    EStatus World::apply_remove_relation(ComponentTypeId relation, Entity source, Entity target)
    {
        if (impl_->relations_ == nullptr || !impl_->relations_->built())
        {
            return EStatus::InvalidComponent;
        }

        if (!impl_->pool_.alive(source) || !impl_->pool_.alive(target))
        {
            return EStatus::InvalidEntity;
        }

        const EStatus status = impl_->relations_->remove(relation, source, target);

        if (status != EStatus::Ok)
        {
            return status;
        }

        impl_->relations_->erase_payload(relation, source, target);
        impl_->fire_relation(EObserverKind::Removed,
                             impl_->relations_->key_at(relation),
                             source,
                             target);

        if (!impl_->relation_draining_ && impl_->relation_overflow_)
        {
            impl_->relation_overflow_ = false;
            return EStatus::Internal;
        }

        return EStatus::Ok;
    }

    EStatus World::set_relation_impl(const void* type_key,
                                     Entity source,
                                     Entity target,
                                     const void* payload,
                                     std::uint32_t payload_size)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (check_declared_access(type_key, true) != EStatus::Ok)
        {
            return EStatus::AccessConflict;
        }

        if (!impl_->built_ || impl_->relations_ == nullptr)
        {
            return impl_->built_ ? EStatus::InvalidComponent : EStatus::WorldNotBuilt;
        }

        ComponentTypeId relation = 0;

        if (!impl_->relations_->find_id(type_key, relation))
        {
            return EStatus::InvalidComponent;
        }

        source = resolve_pending(source);
        target = resolve_pending(target);

        if (!impl_->pool_.alive(source) || !impl_->pool_.alive(target))
        {
            return EStatus::InvalidEntity;
        }

        const EStatus status =
            impl_->relations_->set_payload(relation, source, target, payload, payload_size);

        if (status != EStatus::Ok)
        {
            return status;
        }

        if (payload_size != 0)
        {
            impl_->fire_relation(EObserverKind::Modified,
                                 impl_->relations_->key_at(relation),
                                 source,
                                 target);

            if (!impl_->relation_draining_ && impl_->relation_overflow_)
            {
                impl_->relation_overflow_ = false;
                return EStatus::Internal;
            }
        }

        return EStatus::Ok;
    }

    const void* World::get_relation_impl(const void* type_key, Entity source, Entity target) const
    {
        if (check_declared_access(type_key, false) != EStatus::Ok)
        {
            return nullptr;
        }

        if (!impl_->built_ || impl_->relations_ == nullptr)
        {
            return nullptr;
        }

        ComponentTypeId relation = 0;

        if (!impl_->relations_->find_id(type_key, relation))
        {
            return nullptr;
        }

        source = resolve_pending(source);
        target = resolve_pending(target);
        return impl_->relations_->payload_ptr(relation, source, target);
    }

    void World::each_descendants_impl(const void* type_key,
                                      Entity root,
                                      void* user,
                                      void (*fn)(void*, Entity)) const
    {
        if (check_declared_access(type_key, false) != EStatus::Ok)
        {
            return;
        }

        if (fn == nullptr || !impl_->built_ || impl_->relations_ == nullptr)
        {
            return;
        }

        ComponentTypeId relation = 0;

        if (!impl_->relations_->find_id(type_key, relation))
        {
            return;
        }

        root = resolve_pending(root);

        if (!impl_->pool_.alive(root))
        {
            return;
        }

        std::vector<std::uint8_t> seen;
        std::vector<Entity> queue;
        std::vector<Entity> order;
        seen.resize(static_cast<std::size_t>(root.index) + 1, 0);
        seen[root.index] = 1;
        queue.push_back(root);

        for (std::size_t cursor = 0; cursor < queue.size(); ++cursor)
        {
            std::vector<Entity> next;
            impl_->relations_->each_to(relation,
                                       queue[cursor],
                                       &next,
                                       [](void* user, Entity entity)
                                       {
                                           static_cast<std::vector<Entity>*>(user)->push_back(
                                               entity);
                                       });

            for (Entity entity : next)
            {
                if (!impl_->pool_.alive(entity))
                {
                    continue;
                }

                if (seen.size() <= entity.index)
                {
                    seen.resize(static_cast<std::size_t>(entity.index) + 1, 0);
                }

                if (seen[entity.index] != 0)
                {
                    continue;
                }

                seen[entity.index] = 1;
                order.push_back(entity);
                queue.push_back(entity);
            }
        }

        for (Entity entity : order)
        {
            if (impl_->pool_.alive(entity))
            {
                fn(user, entity);
            }
        }
    }

    void World::each_ancestors_impl(const void* type_key,
                                    Entity child,
                                    void* user,
                                    void (*fn)(void*, Entity)) const
    {
        if (check_declared_access(type_key, false) != EStatus::Ok)
        {
            return;
        }

        if (fn == nullptr || !impl_->built_ || impl_->relations_ == nullptr)
        {
            return;
        }

        ComponentTypeId relation = 0;

        if (!impl_->relations_->find_id(type_key, relation))
        {
            return;
        }

        child = resolve_pending(child);

        if (!impl_->pool_.alive(child))
        {
            return;
        }

        std::vector<std::uint8_t> seen;
        std::vector<Entity> queue;
        std::vector<Entity> order;
        seen.resize(static_cast<std::size_t>(child.index) + 1, 0);
        seen[child.index] = 1;
        queue.push_back(child);

        for (std::size_t cursor = 0; cursor < queue.size(); ++cursor)
        {
            std::vector<Entity> next;
            impl_->relations_->each_from(relation,
                                         queue[cursor],
                                         &next,
                                         [](void* user, Entity entity)
                                         {
                                             static_cast<std::vector<Entity>*>(user)->push_back(
                                                 entity);
                                         });

            for (Entity entity : next)
            {
                if (!impl_->pool_.alive(entity))
                {
                    continue;
                }

                if (seen.size() <= entity.index)
                {
                    seen.resize(static_cast<std::size_t>(entity.index) + 1, 0);
                }

                if (seen[entity.index] != 0)
                {
                    continue;
                }

                seen[entity.index] = 1;
                order.push_back(entity);
                queue.push_back(entity);
            }
        }

        for (Entity entity : order)
        {
            if (impl_->pool_.alive(entity))
            {
                fn(user, entity);
            }
        }
    }
} // namespace ecs
