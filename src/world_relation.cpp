#include "world_impl.hpp"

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

    std::uint32_t World::testing_chunk_capacity(Entity entity) const
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || entity.index >= impl_->locations_.size())
        {
            return 0;
        }

        return impl_->store_.chunk_capacity(impl_->locations_[entity.index].archetype);
    }

    std::uint32_t World::testing_row_bytes(Entity entity) const
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || entity.index >= impl_->locations_.size())
        {
            return 0;
        }

        const Impl::Location& loc = impl_->locations_[entity.index];
        const std::vector<ComponentTypeId>& signature = impl_->store_.signature(loc.archetype);
        std::uint32_t bytes = 0;

        for (ComponentTypeId type : signature)
        {
            const std::uint32_t index = impl_->store_.component_index(loc.archetype, type);
            bytes += impl_->store_.component_size(loc.archetype, index);
        }

        return bytes;
    }

    std::size_t World::relation_slot_capacity(const void* type_key, Entity source) const
    {
        if (impl_->relations_ == nullptr || !impl_->relations_->built() || source.is_null())
        {
            return 0;
        }

        std::uint16_t id = 0;

        if (!impl_->relations_->find_id(type_key, id))
        {
            return 0;
        }

        return impl_->relations_->testing_outgoing_slot_capacity(id, source.index);
    }

    std::size_t World::relation_link_capacity(const void* type_key, Entity source) const
    {
        if (impl_->relations_ == nullptr || !impl_->relations_->built() || source.is_null())
        {
            return 0;
        }

        std::uint16_t id = 0;

        if (!impl_->relations_->find_id(type_key, id))
        {
            return 0;
        }

        return impl_->relations_->testing_outgoing_link_capacity(id, source.index);
    }

    std::size_t World::relation_retained_bytes() const
    {
        if (impl_->relations_ == nullptr)
        {
            return 0;
        }

        return impl_->relations_->testing_retained_bytes();
    }

    EStatus World::add_relation_impl(const void* type_key,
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

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            if (source.is_null() || target.is_null())
            {
                return EStatus::InvalidEntity;
            }

            buf->add_relation(source, target, relation, payload, payload_size);
            return EStatus::Ok;
        }

        source = resolve_pending(source);
        target = resolve_pending(target);
        return apply_add_relation(relation, source, target, payload, payload_size);
    }

    EStatus World::remove_relation_impl(const void* type_key, Entity source, Entity target)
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

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            if (source.is_null() || target.is_null())
            {
                return EStatus::InvalidEntity;
            }

            buf->remove_relation(source, target, relation);
            return EStatus::Ok;
        }

        source = resolve_pending(source);
        target = resolve_pending(target);
        return apply_remove_relation(relation, source, target);
    }

    bool World::has_relation_impl(const void* type_key, Entity source, Entity target) const
    {
        if (check_declared_access(type_key, false) != EStatus::Ok)
        {
            return false;
        }

        if (!impl_->built_ || impl_->relations_ == nullptr)
        {
            return false;
        }

        ComponentTypeId relation = 0;

        if (!impl_->relations_->find_id(type_key, relation))
        {
            return false;
        }

        source = resolve_pending(source);
        target = resolve_pending(target);
        return impl_->relations_->has(relation, source, target);
    }

    Entity World::relation_target_impl(const void* type_key, Entity source) const
    {
        if (check_declared_access(type_key, false) != EStatus::Ok)
        {
            return kNullEntity;
        }

        if (!impl_->built_ || impl_->relations_ == nullptr)
        {
            return kNullEntity;
        }

        ComponentTypeId relation = 0;

        if (!impl_->relations_->find_id(type_key, relation))
        {
            return kNullEntity;
        }

        source = resolve_pending(source);

        if (!impl_->pool_.alive(source))
        {
            return kNullEntity;
        }

        return impl_->relations_->first_target(relation, source);
    }

    void World::each_relation_impl(const void* type_key,
                                   void* user,
                                   void (*fn)(void*, Entity, Entity)) const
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

        if (!impl_->store_.any_disabled())
        {
            impl_->relations_->each_pairs(relation, user, fn);
            return;
        }

        struct Pair
        {
            const World* world = nullptr;
            void* user = nullptr;
            void (*fn)(void*, Entity, Entity) = nullptr;
        };
        Pair pair{this, user, fn};
        impl_->relations_->each_pairs(relation,
                                      &pair,
                                      [](void* box, Entity source, Entity target)
                                      {
                                          auto* state = static_cast<Pair*>(box);

                                          if (!state->world->is_enabled(source))
                                          {
                                              return;
                                          }

                                          state->fn(state->user, source, target);
                                      });
    }

    void World::each_relation_to_impl(const void* type_key,
                                      Entity target,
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

        target = resolve_pending(target);

        if (!impl_->store_.any_disabled())
        {
            impl_->relations_->each_to(relation, target, user, fn);
            return;
        }

        struct Source
        {
            const World* world = nullptr;
            void* user = nullptr;
            void (*fn)(void*, Entity) = nullptr;
        };
        Source box{this, user, fn};
        impl_->relations_->each_to(relation,
                                   target,
                                   &box,
                                   [](void* state, Entity source)
                                   {
                                       auto* call = static_cast<Source*>(state);

                                       if (!call->world->is_enabled(source))
                                       {
                                           return;
                                       }

                                       call->fn(call->user, source);
                                   });
    }

    void World::each_relation_from_impl(const void* type_key,
                                        Entity source,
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

        source = resolve_pending(source);

        if (impl_->store_.any_disabled() && !is_enabled(source))
        {
            return;
        }

        impl_->relations_->each_from(relation, source, user, fn);
    }

    void World::each_relation_added_impl(const void* type_key,
                                         void* user,
                                         void (*fn)(void*, Entity, Entity))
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

        impl_->relations_->set_track_added(relation);

        if (!impl_->store_.any_disabled())
        {
            impl_->relations_->each_added(relation, user, fn);
            return;
        }

        struct Pair
        {
            const World* world = nullptr;
            void* user = nullptr;
            void (*fn)(void*, Entity, Entity) = nullptr;
        };
        Pair pair{this, user, fn};
        impl_->relations_->each_added(relation,
                                      &pair,
                                      [](void* box, Entity source, Entity target)
                                      {
                                          auto* state = static_cast<Pair*>(box);

                                          if (!state->world->is_enabled(source))
                                          {
                                              return;
                                          }

                                          state->fn(state->user, source, target);
                                      });
    }

    void World::each_relation_changed_impl(const void* type_key,
                                           void* user,
                                           void (*fn)(void*, Entity, Entity))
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

        impl_->relations_->set_track_changed(relation);

        if (!impl_->store_.any_disabled())
        {
            impl_->relations_->each_changed(relation, user, fn);
            return;
        }

        struct Pair
        {
            const World* world = nullptr;
            void* user = nullptr;
            void (*fn)(void*, Entity, Entity) = nullptr;
        };
        Pair pair{this, user, fn};
        impl_->relations_->each_changed(relation,
                                        &pair,
                                        [](void* box, Entity source, Entity target)
                                        {
                                            auto* state = static_cast<Pair*>(box);

                                            if (!state->world->is_enabled(source))
                                            {
                                                return;
                                            }

                                            state->fn(state->user, source, target);
                                        });
    }

    void World::plan_relation_cascade(Entity root, std::vector<Entity>& order)
    {
        struct Frame
        {
            Entity entity{};
            bool expanded = false;
        };
        std::vector<Frame> stack;
        impl_->relations_->cascade_mark(root.index);
        stack.push_back(Frame{root, false});

        while (!stack.empty())
        {
            const std::size_t top = stack.size() - 1;

            if (!stack[top].expanded)
            {
                stack[top].expanded = true;
                const Entity current = stack[top].entity;
                std::vector<Entity> dependents;
                impl_->relations_->collect_dependents(current, dependents);

                for (std::size_t i = dependents.size(); i-- > 0;)
                {
                    const Entity dependent = dependents[i];

                    if (!impl_->pool_.alive(dependent) ||
                        impl_->relations_->cascade_contains(dependent.index))
                    {
                        continue;
                    }

                    impl_->relations_->cascade_mark(dependent.index);
                    stack.push_back(Frame{dependent, false});
                }
            }
            else
            {
                order.push_back(stack[top].entity);
                stack.pop_back();
            }
        }
    }

    EStatus World::cleanup_relations(Entity entity)
    {
        if (impl_->relations_ == nullptr)
        {
            return EStatus::Ok;
        }

        std::vector<detail::RelationStore::Touch> touches;
        impl_->relations_->collect_touches(entity, touches);

        for (const detail::RelationStore::Touch& touch : touches)
        {
            const EStatus status = impl_->relations_->unlink(touch);

            if (status == EStatus::NotFound)
            {
                continue;
            }

            if (status != EStatus::Ok)
            {
                return status;
            }

            impl_->relations_->erase_payload(touch.relation, touch.source, touch.target);
            impl_->fire_relation(EObserverKind::Removed,
                                 impl_->relations_->key_at(touch.relation),
                                 touch.source,
                                 touch.target);
        }

        if (impl_->relation_overflow_)
        {
            impl_->relation_overflow_ = false;
            return EStatus::Internal;
        }

        return EStatus::Ok;
    }

    void World::Impl::invoke_relation(EObserverKind kind,
                                      const void* type_key,
                                      Entity source,
                                      Entity target)
    {
        Commands* const previous = current_commands_;
        const bool redirect = in_update_ && previous == nullptr;

        if (redirect)
        {
            current_commands_ = &observer_commands_;
        }

        struct Ident
        {
            std::uint32_t index = 0;
            std::uint32_t generation = 0;
        };
        std::vector<Ident> snapshot;
        snapshot.reserve(observer_order_.size());

        for (std::uint32_t index : observer_order_)
        {
            if (index >= observer_slots_.size())
            {
                continue;
            }

            snapshot.push_back(Ident{index, observer_slots_[index].generation});
        }

        for (const Ident& id : snapshot)
        {
            if (id.index >= observer_slots_.size())
            {
                continue;
            }

            ObserverSlot& slot = observer_slots_[id.index];

            if (!slot.alive || slot.generation != id.generation || slot.invoke == nullptr ||
                slot.kind != kind || slot.type_key != type_key)
            {
                continue;
            }

            const Entity payload = target;
            invoking_observer_ = true;
            slot.invoke(slot.fn, source, &payload);
            invoking_observer_ = false;
            flush_deferred_observers();
        }

        if (redirect)
        {
            current_commands_ = previous;
        }
    }

    void World::Impl::drain_relation_events()
    {
        if (relation_draining_)
        {
            return;
        }

        relation_draining_ = true;
        relation_fired_ = 0;

        while (!relation_queue_.empty() && !relation_overflow_)
        {
            std::vector<RelationEvent> batch;
            batch.swap(relation_queue_);

            for (const RelationEvent& event : batch)
            {
                if (++relation_fired_ > detail::RelationStore::kObserverCeiling)
                {
                    relation_overflow_ = true;
                    relation_queue_.clear();
                    break;
                }

                invoke_relation(event.kind, event.type_key, event.source, event.target);
            }
        }

        relation_draining_ = false;
    }

    void World::Impl::fire_relation(EObserverKind kind,
                                    const void* type_key,
                                    Entity source,
                                    Entity target)
    {
        if (type_key == nullptr || !has_kind(kind) || relation_overflow_)
        {
            return;
        }

        // A system runs beside others in its wave, so its events wait in its own record and
        // fire after the wave in SystemId order, the way OnModified marks do.
        if (ThreadFrame* frame = thread_frame();
            frame != nullptr && frame->relation_events != nullptr)
        {
            frame->relation_events->push_back(RelationEvent{kind, type_key, source, target});
            return;
        }

        relation_queue_.push_back(RelationEvent{kind, type_key, source, target});

        if (!relation_draining_ && !hold_relation_observers_)
        {
            drain_relation_events();
        }
    }

    EStatus World::clone_outgoing_relation(ComponentTypeId relation,
                                           Entity source,
                                           Entity original_target,
                                           Entity created,
                                           Entity target)
    {
        const void* bytes = impl_->relations_->payload_ptr(relation, source, original_target);
        const std::uint32_t size = impl_->relations_->payload_size_at(relation);
        return apply_add_relation(relation, created, target, bytes, size);
    }

    void World::read_relation_payload(std::uint16_t id,
                                      Entity source,
                                      Entity target,
                                      const void*& bytes,
                                      std::uint32_t& size) const
    {
        bytes = nullptr;
        size = 0;

        if (impl_->relations_ == nullptr)
        {
            return;
        }

        size = impl_->relations_->payload_size_at(id);
        bytes = impl_->relations_->payload_ptr(id, source, target);
    }

    void World::reset_relation_pairs()
    {
        if (impl_->relations_ == nullptr)
        {
            return;
        }

        impl_->relations_->clear_pairs();
        impl_->relations_->clear_payloads();
    }
} // namespace ecs
