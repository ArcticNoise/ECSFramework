#include "world_impl.hpp"

namespace ecs
{
    EStatus World::observer_impl(EObserverKind kind,
                                 const void* type_key,
                                 void* fn,
                                 void (*invoke)(void*, Entity, const void*),
                                 void (*destroy)(void*))
    {
        if (foreign_running())
        {
            note_foreign_system();

            if (destroy != nullptr && fn != nullptr)
            {
                destroy(fn);
            }

            return EStatus::AccessConflict;
        }

        if (fn == nullptr || invoke == nullptr || destroy == nullptr)
        {
            if (destroy != nullptr && fn != nullptr)
            {
                destroy(fn);
            }

            return EStatus::Internal;
        }

        const auto i = static_cast<std::uint8_t>(kind);

        if (i > 2)
        {
            destroy(fn);
            return EStatus::Internal;
        }

        Impl::ObserverFn rec;
        rec.kind = kind;
        rec.type_key = type_key;
        rec.fn = fn;
        rec.invoke = invoke;
        rec.destroy = destroy;
        impl_->observers_.push_back(rec);
        ++impl_->observer_kind_count_[i];
        return EStatus::Ok;
    }

    void World::mark_modified(Entity entity, ComponentTypeId type)
    {
        if (!impl_->has_kind(EObserverKind::Modified))
        {
            return;
        }

        if (type >= impl_->components_.type_count())
        {
            return;
        }

        const auto info = impl_->components_.type_at(type);
        ModifiedMark mark{};
        mark.type = type;

        if (has_flag(info.flags, EComponentFlags::Singleton))
        {
            mark.entity = kNullEntity;

            if (Impl::ThreadFrame* frame = impl_->thread_frame())
            {
                if (frame->modified != nullptr)
                {
                    frame->modified->push_back(mark);
                    return;
                }
            }

            impl_->modified_.push_back(mark);
            return;
        }

        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            return;
        }

        if (entity.index >= impl_->locations_.size())
        {
            return;
        }

        mark.entity = entity;

        if (Impl::ThreadFrame* frame = impl_->thread_frame())
        {
            if (frame->modified != nullptr)
            {
                frame->modified->push_back(mark);
                return;
            }
        }

        impl_->modified_.push_back(mark);
    }

    void World::mark_modified_at(std::uint32_t archetype, std::uint32_t row, ComponentTypeId type)
    {
        const Entity e = impl_->store_.entity_at(archetype, row);
        mark_modified(e, type);
    }

    void World::after_query_each()
    {
        if (!impl_->in_update_ && impl_->query_depth_ == 0 && impl_->defer_observer_drain_ == 0 &&
            !impl_->draining_)
        {
            static_cast<void>(drain_observers());
        }
    }

    EStatus World::drain_observers()
    {
        if (impl_->draining_ || impl_->defer_observer_drain_ > 0)
        {
            return EStatus::Ok;
        }

        impl_->draining_ = true;
        EStatus st = EStatus::Ok;
        std::uint32_t fired = 0;
        constexpr std::uint32_t kCeiling = 1'000'000;

        while (st == EStatus::Ok)
        {
            std::vector<Impl::QueuedEvent> structural;
            structural.swap(impl_->events_);
            Impl::EventBlob data;
            data.swap(impl_->event_data_);
            impl_->destroy_batch_.swap(impl_->pending_destroy_);
            const bool have_commands = impl_->observer_commands_.size() > 0;
            const bool have_destroy = !impl_->destroy_batch_.empty();

            if (!structural.empty() || have_destroy)
            {
                std::stable_sort(structural.begin(),
                                 structural.end(),
                                 [](const Impl::QueuedEvent& a, const Impl::QueuedEvent& b)
                                 {
                                     if (a.type != b.type)
                                     {
                                         return a.type < b.type;
                                     }

                                     if (a.entity < b.entity)
                                     {
                                         return true;
                                     }

                                     if (b.entity < a.entity)
                                     {
                                         return false;
                                     }

                                     return static_cast<std::uint8_t>(a.kind) <
                                            static_cast<std::uint8_t>(b.kind);
                                 });
                impl_->current_commands_ = &impl_->observer_commands_;

                for (const Impl::QueuedEvent& ev : structural)
                {
                    if (++fired > kCeiling)
                    {
                        st = EStatus::Internal;
                        break;
                    }

                    const void* bytes = nullptr;

                    if (ev.size != 0 &&
                        static_cast<std::size_t>(ev.offset) + ev.size <= data.byte_size())
                    {
                        bytes = data.data() + ev.offset;
                    }

                    impl_->fire(ev.kind, ev.entity, ev.type, bytes);
                }

                impl_->current_commands_ = nullptr;

                for (Entity e : impl_->destroy_batch_)
                {
                    if (impl_->pool_.alive(e))
                    {
                        static_cast<void>(impl_->pool_.destroy(e));
                    }

                    forget_pending_for(e);
                }

                impl_->destroy_batch_.clear();

                if (st != EStatus::Ok)
                {
                    break;
                }

                static_cast<void>(play_commands(&impl_->observer_commands_));
                impl_->observer_commands_.clear();
                continue;
            }

            std::vector<ModifiedMark> modified;
            modified.swap(impl_->modified_);

            if (!modified.empty())
            {
                std::sort(modified.begin(),
                          modified.end(),
                          [](const ModifiedMark& a, const ModifiedMark& b)
                          {
                              if (a.type != b.type)
                              {
                                  return a.type < b.type;
                              }

                              return a.entity < b.entity;
                          });
                modified.erase(std::unique(modified.begin(),
                                           modified.end(),
                                           [](const ModifiedMark& a, const ModifiedMark& b)
                                           {
                                               return a.type == b.type && a.entity == b.entity;
                                           }),
                               modified.end());

                impl_->current_commands_ = &impl_->observer_commands_;

                for (const ModifiedMark& m : modified)
                {
                    if (++fired > kCeiling)
                    {
                        st = EStatus::Internal;
                        break;
                    }

                    if (m.type >= impl_->components_.type_count())
                    {
                        continue;
                    }

                    const auto info = impl_->components_.type_at(m.type);
                    const void* ptr = nullptr;
                    Entity e = m.entity;

                    if (has_flag(info.flags, EComponentFlags::Singleton))
                    {
                        if (m.type < impl_->singletons_.size() &&
                            impl_->singletons_[m.type].present)
                        {
                            ptr = impl_->singletons_[m.type].data.get();
                            impl_->fire(EObserverKind::Modified, kNullEntity, m.type, ptr);
                        }

                        continue;
                    }

                    e = resolve_pending(e);

                    if (!impl_->pool_.alive(e) || impl_->doomed(e) ||
                        e.index >= impl_->locations_.size())
                    {
                        continue;
                    }

                    const Impl::Location& loc = impl_->locations_[e.index];

                    if (!impl_->store_.has_type(loc.archetype, m.type))
                    {
                        continue;
                    }

                    ptr = impl_->store_.component_ptr(loc.archetype, loc.row, m.type);
                    impl_->fire(EObserverKind::Modified, e, m.type, ptr);
                }

                impl_->current_commands_ = nullptr;

                if (st != EStatus::Ok)
                {
                    break;
                }

                static_cast<void>(play_commands(&impl_->observer_commands_));
                impl_->observer_commands_.clear();
                continue;
            }

            if (have_commands)
            {
                impl_->current_commands_ = nullptr;
                static_cast<void>(play_commands(&impl_->observer_commands_));
                impl_->observer_commands_.clear();
                continue;
            }

            break;
        }

        impl_->draining_ = false;

        if (st != EStatus::Ok)
        {
            impl_->last_error_ = "observer drain exceeded 1000000 events";
        }

        return st;
    }
} // namespace ecs
