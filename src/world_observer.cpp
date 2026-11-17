#include "world_impl.hpp"

#include <algorithm>
#include <limits>

namespace ecs
{
    EStatus World::observer_impl(EObserverKind kind,
                                 const void* type_key,
                                 void* fn,
                                 void (*invoke)(void*, Entity, const void*),
                                 void (*destroy)(void*),
                                 bool array,
                                 ObserverId* out)
    {
        if (out != nullptr)
        {
            *out = kNullObserver;
        }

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

        std::uint32_t index = 0;

        if (!impl_->observer_free_.empty())
        {
            index = impl_->observer_free_.back();
            impl_->observer_free_.pop_back();
        }
        else
        {
            if (impl_->observer_slots_.empty())
            {
                impl_->observer_slots_.emplace_back();
            }

            if (impl_->observer_slots_.size() >=
                static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()))
            {
                destroy(fn);
                return EStatus::CapacityExceeded;
            }

            index = static_cast<std::uint32_t>(impl_->observer_slots_.size());
            impl_->observer_slots_.emplace_back();

            if (impl_->observer_slots_.back().generation == 0)
            {
                impl_->observer_slots_.back().generation = 1;
            }
        }

        Impl::ObserverSlot& slot = impl_->observer_slots_[index];

        if (slot.generation == 0)
        {
            slot.generation = 1;
        }

        slot.kind = kind;
        slot.type_key = type_key;
        slot.fn = fn;
        slot.invoke = invoke;
        slot.destroy = destroy;
        slot.alive = true;
        std::vector<std::uint32_t>& order = impl_->observer_order_;
        auto at = order.end();

        // Watches run after every type-wide observer of the same event, so a type-wide
        // observer goes in before the first watch hook.
        if (invoke != &detail::watch_dispatch)
        {
            at = std::find_if(order.begin(),
                              order.end(),
                              [this](std::uint32_t other)
                              {
                                  return impl_->observer_slots_[other].invoke ==
                                         &detail::watch_dispatch;
                              });
        }

        order.insert(at, index);

        if (array)
        {
            array_observer_added(kind, index);
        }
        else
        {
            ++impl_->observer_kind_count_[i];
        }

        if (out != nullptr)
        {
            *out = ObserverId{index, slot.generation};
        }

        return EStatus::Ok;
    }

    EStatus World::remove_observer_now(ObserverId id)
    {
        if (!impl_->observer_live(id))
        {
            return EStatus::NotFound;
        }

        Impl::ObserverSlot& slot = impl_->observer_slots_[id.index];
        const auto kind_index = static_cast<std::uint8_t>(slot.kind);
        void* fn = slot.fn;
        void (*destroy)(void*) = slot.destroy;
        slot.alive = false;
        slot.fn = nullptr;
        slot.invoke = nullptr;
        slot.destroy = nullptr;
        std::uint32_t generation = slot.generation + 1;

        if (generation == 0)
        {
            generation = 1;
        }

        slot.generation = generation;

        if (!array_observer_removed(id.index) && kind_index < 3 &&
            impl_->observer_kind_count_[kind_index] > 0)
        {
            --impl_->observer_kind_count_[kind_index];
        }

        const auto order =
            std::find(impl_->observer_order_.begin(), impl_->observer_order_.end(), id.index);

        if (order != impl_->observer_order_.end())
        {
            impl_->observer_order_.erase(order);
        }

        if (impl_->invoking_observer_)
        {
            Impl::DeferredObserverDestroy deferred;
            deferred.index = id.index;
            deferred.fn = fn;
            deferred.destroy = destroy;
            impl_->observer_deferred_.push_back(deferred);
        }
        else
        {
            if (destroy != nullptr && fn != nullptr)
            {
                destroy(fn);
            }

            impl_->observer_free_.push_back(id.index);
        }

        return EStatus::Ok;
    }

    EStatus World::remove_observer(ObserverId id)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (Impl::ThreadFrame* frame = impl_->thread_frame())
        {
            if (frame->pending_removes != nullptr)
            {
                if (!impl_->observer_live(id))
                {
                    return EStatus::NotFound;
                }

                frame->pending_removes->push_back(id);
                return EStatus::Ok;
            }
        }

        return remove_observer_now(id);
    }

    EStatus World::set_system_enabled_impl(const void* key, bool enabled)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        Impl::SystemRecord* target = nullptr;

        for (Impl::SystemRecord& rec : impl_->systems_)
        {
            if (rec.key == key)
            {
                target = &rec;
                break;
            }
        }

        if (target == nullptr)
        {
            return EStatus::InvalidSystem;
        }

        if (Impl::ThreadFrame* frame = impl_->thread_frame())
        {
            if (frame->pending_enables != nullptr)
            {
                frame->pending_enables->push_back({key, enabled});
                return EStatus::Ok;
            }
        }

        target->enabled = enabled;
        return EStatus::Ok;
    }

    bool World::system_enabled_impl(const void* key) const
    {
        for (const Impl::SystemRecord& rec : impl_->systems_)
        {
            if (rec.key == key)
            {
                return rec.enabled;
            }
        }

        return false;
    }

    void World::apply_system_deferred(std::size_t system_index)
    {
        if (system_index >= impl_->systems_.size())
        {
            return;
        }

        Impl::SystemRecord& rec = impl_->systems_[system_index];

        for (ObserverId id : rec.pending_removes)
        {
            static_cast<void>(remove_observer_now(id));
        }

        rec.pending_removes.clear();

        for (const std::pair<const void*, bool>& toggle : rec.pending_enables)
        {
            for (Impl::SystemRecord& target : impl_->systems_)
            {
                if (target.key == toggle.first)
                {
                    target.enabled = toggle.second;
                    break;
                }
            }
        }

        rec.pending_enables.clear();
    }

    void World::mark_modified(Entity entity, ComponentTypeId type)
    {
        if (type >= impl_->components_.type_count())
        {
            return;
        }

        const auto info = impl_->components_.type_at(type);

        if (!has_flag(info.flags, EComponentFlags::Singleton))
        {
            const Entity resolved = resolve_pending(entity);

            if (impl_->tracks_changed(type) && impl_->pool_.alive(resolved) &&
                resolved.index < impl_->locations_.size())
            {
                const Impl::Location& loc = impl_->locations_[resolved.index];
                impl_->store_.set_mark(loc.archetype,
                                       loc.row,
                                       type,
                                       detail::EColumnMark::Changed,
                                       true);
            }
        }

        if (!impl_->has_kind(EObserverKind::Modified))
        {
            return;
        }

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
                    if (const Extras* extras = impl_->extras();
                        extras != nullptr && extras->watches != nullptr)
                    {
                        watches_drop(e);
                    }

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

        // Modified watches recorded in the step this drain closes start with the next one.
        if (const Extras* extras = impl_->extras(); extras != nullptr && extras->watches != nullptr)
        {
            watches_arm();
        }

        if (st != EStatus::Ok)
        {
            impl_->last_error_ = "observer drain exceeded 1000000 events";
        }

        return st;
    }
} // namespace ecs
