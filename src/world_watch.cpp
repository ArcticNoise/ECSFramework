#include "world_impl.hpp"

#include <ecs/CommandSink.hpp>

#include <limits>
#include <mutex>
#include <utility>
#include <vector>

namespace
{
    constexpr std::uint32_t kPendingFlag = 0x80000000u;

    struct Slot
    {
        std::uint8_t kind = 0;
        const void* type_key = nullptr;
        ecs::ComponentTypeId type = 0;
        ecs::Entity entity{};
        void* fn = nullptr;
        void (*invoke)(void*, ecs::Entity, const void*) = nullptr;
        void (*destroy)(void*) = nullptr;
        std::uint32_t generation = 0;
        std::uint32_t ticket = 0;
        std::uint32_t next = 0;
        bool alive = false;
    };

    struct PendingFn
    {
        ecs::EntityObserverId id{};
        std::uint8_t kind = 0;
        const void* type_key = nullptr;
        void* fn = nullptr;
        void (*invoke)(void*, ecs::Entity, const void*) = nullptr;
        void (*destroy)(void*) = nullptr;
    };

    struct DeferredFree
    {
        void* fn = nullptr;
        void (*destroy)(void*) = nullptr;
    };

    struct Freed
    {
        void* fn = nullptr;
        void (*destroy)(void*) = nullptr;
    };

    struct Store
    {
        std::vector<Slot> slots;
        std::vector<std::uint32_t> free_list;
        std::vector<std::uint32_t> head;
        std::vector<std::pair<ecs::EntityObserverId, ecs::EntityObserverId>> realized;
        std::vector<PendingFn> pending;
        std::vector<DeferredFree> deferred;
        std::uint32_t issued = 0;
        std::uint32_t next_pending = 1;
        bool suspended = false;
        bool invoking = false;
    };

    std::mutex& watch_mutex()
    {
        static std::mutex mutex;
        return mutex;
    }

    [[nodiscard]] Store* as_store(void* pointer)
    {
        return static_cast<Store*>(pointer);
    }

    [[nodiscard]] bool pending_id(ecs::EntityObserverId id)
    {
        return (id.index & kPendingFlag) != 0;
    }

    void destroy_fn(void* fn, void (*destroy)(void*))
    {
        if (destroy != nullptr && fn != nullptr)
        {
            destroy(fn);
        }
    }

    void destroy_list(std::vector<Freed>& freed)
    {
        for (Freed& item : freed)
        {
            destroy_fn(item.fn, item.destroy);
            item.fn = nullptr;
        }

        freed.clear();
    }

    Store& ensure_store(void*& watches)
    {
        if (watches == nullptr)
        {
            watches = new Store();
            as_store(watches)->slots.emplace_back();
        }

        return *as_store(watches);
    }

    void unlink_slot(Store& store, std::uint32_t index)
    {
        Slot& slot = store.slots[index];

        if (slot.entity.index >= store.head.size())
        {
            slot.next = 0;
            return;
        }

        std::uint32_t* link = &store.head[slot.entity.index];

        while (*link != 0)
        {
            if (*link == index)
            {
                *link = slot.next;
                slot.next = 0;
                return;
            }

            link = &store.slots[*link].next;
        }

        slot.next = 0;
    }

    void erase_realized(Store& store, ecs::EntityObserverId real)
    {
        for (std::size_t i = 0; i < store.realized.size();)
        {
            if (store.realized[i].second == real)
            {
                store.realized.erase(store.realized.begin() + static_cast<std::ptrdiff_t>(i));
            }
            else
            {
                ++i;
            }
        }
    }

    [[nodiscard]] bool find_realized(const Store& store,
                                     ecs::EntityObserverId pending,
                                     ecs::EntityObserverId& out)
    {
        for (const auto& pair : store.realized)
        {
            if (pair.first == pending)
            {
                out = pair.second;
                return true;
            }
        }

        return false;
    }

    [[nodiscard]] bool pending_known(const Store& store, ecs::EntityObserverId id)
    {
        for (const PendingFn& item : store.pending)
        {
            if (item.id == id)
            {
                return true;
            }
        }

        ecs::EntityObserverId ignored{};
        return find_realized(store, id, ignored);
    }

    void decrement_kind(std::uint32_t* counts, std::uint8_t kind)
    {
        if (kind < 3 && counts[kind] > 0)
        {
            --counts[kind];
        }
    }

    void detach_fn(Store& store, Slot& slot, std::vector<Freed>& freed)
    {
        if (store.invoking)
        {
            DeferredFree deferred;
            deferred.fn = slot.fn;
            deferred.destroy = slot.destroy;
            store.deferred.push_back(deferred);
        }
        else
        {
            freed.push_back(Freed{slot.fn, slot.destroy});
        }

        slot.fn = nullptr;
        slot.invoke = nullptr;
        slot.destroy = nullptr;
    }

    void kill_slot(std::uint32_t* counts,
                   Store& store,
                   std::uint32_t index,
                   std::vector<Freed>& freed)
    {
        Slot& slot = store.slots[index];

        if (!slot.alive)
        {
            return;
        }

        const ecs::EntityObserverId real{index, slot.generation};
        unlink_slot(store, index);
        erase_realized(store, real);
        decrement_kind(counts, slot.kind);
        slot.alive = false;
        std::uint32_t generation = slot.generation + 1;

        if (generation == 0)
        {
            generation = 1;
        }

        slot.generation = generation;
        detach_fn(store, slot, freed);
        store.free_list.push_back(index);
    }

    void flush_deferred(Store& store, std::vector<Freed>& freed)
    {
        std::vector<DeferredFree> pending;
        pending.swap(store.deferred);

        for (DeferredFree& item : pending)
        {
            freed.push_back(Freed{item.fn, item.destroy});
            item.fn = nullptr;
        }
    }

    [[nodiscard]] bool slot_live(const Store& store, ecs::EntityObserverId id)
    {
        if (id.index == 0 || id.index >= store.slots.size())
        {
            return false;
        }

        const Slot& slot = store.slots[id.index];
        return slot.alive && slot.generation == id.generation;
    }

    [[nodiscard]] ecs::EStatus take_pending(Store& store, ecs::EntityObserverId id, PendingFn& out)
    {
        for (std::size_t i = 0; i < store.pending.size(); ++i)
        {
            if (store.pending[i].id != id)
            {
                continue;
            }

            out = store.pending[i];
            store.pending.erase(store.pending.begin() + static_cast<std::ptrdiff_t>(i));
            return ecs::EStatus::Ok;
        }

        return ecs::EStatus::NotFound;
    }

    [[nodiscard]] ecs::EStatus insert_slot(std::uint32_t* counts,
                                           Store& store,
                                           ecs::Entity entity,
                                           std::uint8_t kind,
                                           const void* type_key,
                                           ecs::ComponentTypeId type,
                                           void* fn,
                                           void (*invoke)(void*, ecs::Entity, const void*),
                                           void (*destroy)(void*),
                                           const ecs::EntityObserverId* pending,
                                           ecs::EntityObserverId* out)
    {
        if (store.issued == std::numeric_limits<std::uint32_t>::max() ||
            entity.index == std::numeric_limits<std::uint32_t>::max())
        {
            return ecs::EStatus::CapacityExceeded;
        }

        std::uint32_t index = 0;

        if (!store.free_list.empty())
        {
            index = store.free_list.back();
            store.free_list.pop_back();
        }
        else
        {
            if (store.slots.size() >=
                static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()))
            {
                return ecs::EStatus::CapacityExceeded;
            }

            index = static_cast<std::uint32_t>(store.slots.size());
            store.slots.emplace_back();

            if (store.slots.back().generation == 0)
            {
                store.slots.back().generation = 1;
            }
        }

        Slot& slot = store.slots[index];

        if (slot.generation == 0)
        {
            slot.generation = 1;
        }

        if (static_cast<std::size_t>(entity.index) >= store.head.size())
        {
            store.head.resize(static_cast<std::size_t>(entity.index) + 1u, 0u);
        }

        slot.kind = kind;
        slot.type_key = type_key;
        slot.type = type;
        slot.entity = entity;
        slot.fn = fn;
        slot.invoke = invoke;
        slot.destroy = destroy;
        slot.alive = true;
        slot.ticket = ++store.issued;
        slot.next = 0;

        if (kind < 3)
        {
            ++counts[kind];
        }

        std::uint32_t* link = &store.head[entity.index];

        while (*link != 0)
        {
            link = &store.slots[*link].next;
        }

        *link = index;

        if (pending != nullptr)
        {
            store.realized.push_back({*pending, ecs::EntityObserverId{index, slot.generation}});
        }

        if (out != nullptr)
        {
            *out = pending != nullptr ? *pending : ecs::EntityObserverId{index, slot.generation};
        }

        return ecs::EStatus::Ok;
    }
} // namespace

namespace ecs
{
    void World::Impl::queue_watched(EObserverKind kind,
                                    Entity entity,
                                    ComponentTypeId type,
                                    const void* bytes)
    {
        Store* store = as_store(watches_);

        if (store == nullptr || store->suspended || entity.index >= store->head.size())
        {
            return;
        }

        const auto kind_byte = static_cast<std::uint8_t>(kind);

        for (std::uint32_t index = store->head[entity.index]; index != 0;
             index = store->slots[index].next)
        {
            const Slot& slot = store->slots[index];

            if (!slot.alive || slot.kind != kind_byte || slot.type != type || slot.entity != entity)
            {
                continue;
            }

            const auto info = components_.type_at(type);
            std::size_t align = info.align == 0 ? 1 : static_cast<std::size_t>(info.align);
            const std::size_t offset = event_data_.append(bytes, info.size, align);
            QueuedEvent ev;
            ev.kind = kind;
            ev.entity = entity;
            ev.type = type;
            ev.size = info.size;
            ev.offset = static_cast<std::uint32_t>(offset);
            ev.ticket = store->issued;
            events_.push_back(ev);
            return;
        }
    }

    std::uint32_t World::Impl::watch_ticket() const
    {
        const Store* store = as_store(watches_);
        return store == nullptr ? 0u : store->issued;
    }

    void World::Impl::invoke_watches(EObserverKind kind,
                                     Entity entity,
                                     ComponentTypeId type,
                                     const void* bytes,
                                     std::uint32_t ticket)
    {
        Store* store = as_store(watches_);

        if (store == nullptr || store->suspended || entity.index >= store->head.size())
        {
            return;
        }

        struct Ident
        {
            std::uint32_t index = 0;
            std::uint32_t generation = 0;
        };
        std::vector<Ident> snapshot;
        const auto kind_byte = static_cast<std::uint8_t>(kind);

        for (std::uint32_t index = store->head[entity.index]; index != 0;
             index = store->slots[index].next)
        {
            snapshot.push_back(Ident{index, store->slots[index].generation});
        }

        alignas(64) unsigned char dummy[64]{};
        const void* payload = bytes != nullptr ? bytes : static_cast<const void*>(dummy);

        for (const Ident& id : snapshot)
        {
            if (id.index >= store->slots.size())
            {
                continue;
            }

            Slot& slot = store->slots[id.index];

            if (!slot.alive || slot.generation != id.generation || slot.invoke == nullptr ||
                slot.kind != kind_byte || slot.type != type || slot.entity != entity ||
                slot.ticket == 0 || slot.ticket > ticket)
            {
                continue;
            }

            store->invoking = true;
            invoking_observer_ = true;
            slot.invoke(slot.fn, entity, payload);
            std::vector<Freed> freed;
            flush_deferred(*store, freed);
            store->invoking = false;
            destroy_list(freed);
            invoking_observer_ = false;
        }
    }

    void World::suspend_watches(bool suspended)
    {
        if (impl_ == nullptr || impl_->watches_ == nullptr)
        {
            return;
        }

        as_store(impl_->watches_)->suspended = suspended;
    }

    void World::release_watches() noexcept
    {
        if (impl_ == nullptr || impl_->watches_ == nullptr)
        {
            return;
        }

        std::vector<Freed> freed;
        Store* store = nullptr;
        {
            std::lock_guard<std::mutex> lock(watch_mutex());
            store = as_store(impl_->watches_);

            for (Slot& slot : store->slots)
            {
                if (!slot.alive)
                {
                    continue;
                }

                decrement_kind(impl_->observer_kind_count_, slot.kind);
                freed.push_back(Freed{slot.fn, slot.destroy});
                slot.fn = nullptr;
                slot.alive = false;
            }

            for (PendingFn& item : store->pending)
            {
                freed.push_back(Freed{item.fn, item.destroy});
                item.fn = nullptr;
            }

            for (DeferredFree& item : store->deferred)
            {
                freed.push_back(Freed{item.fn, item.destroy});
                item.fn = nullptr;
            }

            impl_->watches_ = nullptr;
        }

        destroy_list(freed);
        delete store;
    }

    void World::drop_watches(Entity entity)
    {
        if (impl_ == nullptr || impl_->watches_ == nullptr || entity.is_null())
        {
            return;
        }

        std::vector<Freed> freed;
        {
            std::lock_guard<std::mutex> lock(watch_mutex());
            Store& store = *as_store(impl_->watches_);

            if (entity.index >= store.head.size())
            {
                return;
            }

            std::uint32_t index = store.head[entity.index];

            while (index != 0)
            {
                const std::uint32_t next = store.slots[index].next;

                if (store.slots[index].alive && store.slots[index].entity == entity)
                {
                    kill_slot(impl_->observer_kind_count_, store, index, freed);
                }

                index = next;
            }
        }

        destroy_list(freed);
    }

    EStatus World::observe_impl(Entity entity,
                                EObserverKind kind,
                                const void* type_key,
                                void* fn,
                                void (*invoke)(void*, Entity, const void*),
                                void (*destroy)(void*),
                                EntityObserverId* out)
    {
        if (out != nullptr)
        {
            *out = kNullEntityObserver;
        }

        if (foreign_running())
        {
            note_foreign_system();
            destroy_fn(fn, destroy);
            return EStatus::AccessConflict;
        }

        if (fn == nullptr || invoke == nullptr || destroy == nullptr)
        {
            destroy_fn(fn, destroy);
            return EStatus::Internal;
        }

        if (entity.is_null())
        {
            destroy_fn(fn, destroy);
            return EStatus::InvalidEntity;
        }

        const auto info = impl_->components_.type_info(type_key);

        if (!info.has_value())
        {
            destroy_fn(fn, destroy);
            return EStatus::InvalidComponent;
        }

        if (has_flag(info.value().flags, EComponentFlags::Singleton))
        {
            destroy_fn(fn, destroy);
            return EStatus::IsSingleton;
        }

        const auto kind_byte = static_cast<std::uint8_t>(kind);

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            EntityObserverId id{};
            bool overflow = false;
            {
                std::lock_guard<std::mutex> lock(watch_mutex());
                Store& store = ensure_store(impl_->watches_);

                if (store.next_pending >= kPendingFlag)
                {
                    overflow = true;
                }
                else
                {
                    id.index = kPendingFlag | store.next_pending;
                    id.generation = 1;
                    ++store.next_pending;
                    PendingFn item;
                    item.id = id;
                    item.kind = kind_byte;
                    item.type_key = type_key;
                    item.fn = fn;
                    item.invoke = invoke;
                    item.destroy = destroy;
                    store.pending.push_back(item);
                }
            }

            if (overflow)
            {
                destroy_fn(fn, destroy);
                return EStatus::CapacityExceeded;
            }

            buf->record_watch(entity, id);

            if (out != nullptr)
            {
                *out = id;
            }

            return EStatus::Ok;
        }

        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            destroy_fn(fn, destroy);
            return EStatus::InvalidEntity;
        }

        EStatus status = EStatus::Ok;
        {
            std::lock_guard<std::mutex> lock(watch_mutex());
            Store& store = ensure_store(impl_->watches_);
            status = insert_slot(impl_->observer_kind_count_,
                                 store,
                                 entity,
                                 kind_byte,
                                 type_key,
                                 info.value().id,
                                 fn,
                                 invoke,
                                 destroy,
                                 nullptr,
                                 out);
        }

        if (status != EStatus::Ok)
        {
            destroy_fn(fn, destroy);
        }

        return status;
    }

    EStatus World::realize_watch(Entity entity, EntityObserverId id)
    {
        PendingFn item{};
        {
            std::lock_guard<std::mutex> lock(watch_mutex());
            Store* store = as_store(impl_->watches_);

            if (store == nullptr)
            {
                return EStatus::NotFound;
            }

            const EStatus taken = take_pending(*store, id, item);

            if (taken != EStatus::Ok)
            {
                return taken;
            }
        }

        entity = resolve_pending(entity);

        if (detail::is_pending(entity) || entity.is_null() || !impl_->pool_.alive(entity) ||
            impl_->doomed(entity))
        {
            destroy_fn(item.fn, item.destroy);
            return EStatus::InvalidEntity;
        }

        const auto info = impl_->components_.type_info(item.type_key);

        if (!info.has_value())
        {
            destroy_fn(item.fn, item.destroy);
            return EStatus::InvalidComponent;
        }

        EStatus status = EStatus::Ok;
        {
            std::lock_guard<std::mutex> lock(watch_mutex());
            Store& store = ensure_store(impl_->watches_);
            status = insert_slot(impl_->observer_kind_count_,
                                 store,
                                 entity,
                                 item.kind,
                                 item.type_key,
                                 info.value().id,
                                 item.fn,
                                 item.invoke,
                                 item.destroy,
                                 &id,
                                 nullptr);
        }

        if (status != EStatus::Ok)
        {
            destroy_fn(item.fn, item.destroy);
        }

        return status;
    }

    EStatus World::unobserve_watch(EntityObserverId id)
    {
        if (id.is_null() || impl_ == nullptr)
        {
            return EStatus::NotFound;
        }

        std::vector<Freed> freed;
        EStatus status = EStatus::NotFound;
        {
            std::lock_guard<std::mutex> lock(watch_mutex());
            Store* store = as_store(impl_->watches_);

            if (store == nullptr)
            {
                return EStatus::NotFound;
            }

            if (pending_id(id))
            {
                PendingFn item{};

                if (take_pending(*store, id, item) == EStatus::Ok)
                {
                    freed.push_back(Freed{item.fn, item.destroy});
                    status = EStatus::Ok;
                }
                else
                {
                    EntityObserverId real{};

                    if (find_realized(*store, id, real))
                    {
                        id = real;
                    }
                }
            }

            if (status != EStatus::Ok && slot_live(*store, id))
            {
                kill_slot(impl_->observer_kind_count_, *store, id.index, freed);
                status = EStatus::Ok;
            }
        }

        destroy_list(freed);
        return status;
    }

    EStatus World::unobserve(EntityObserverId id)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (id.is_null())
        {
            return EStatus::NotFound;
        }

        if (impl_->invoking_observer_)
        {
            std::vector<Freed> freed;
            bool removed = false;
            {
                std::lock_guard<std::mutex> lock(watch_mutex());
                Store* store = as_store(impl_->watches_);

                if (store != nullptr)
                {
                    EntityObserverId real = id;

                    if (pending_id(id))
                    {
                        EntityObserverId mapped{};

                        if (find_realized(*store, id, mapped))
                        {
                            real = mapped;
                        }
                    }

                    if (slot_live(*store, real))
                    {
                        kill_slot(impl_->observer_kind_count_, *store, real.index, freed);
                        removed = true;
                    }
                }
            }

            destroy_list(freed);

            if (removed)
            {
                return EStatus::Ok;
            }
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            std::lock_guard<std::mutex> lock(watch_mutex());
            Store* store = as_store(impl_->watches_);
            const bool known = store != nullptr && (pending_known(*store, id) ||
                                                    (!pending_id(id) && slot_live(*store, id)));

            if (!known)
            {
                return EStatus::NotFound;
            }

            buf->record_unwatch(id);
            return EStatus::Ok;
        }

        return unobserve_watch(id);
    }

    EStatus World::CommandSink::realize_watch(Entity entity, EntityObserverId id)
    {
        return world_->realize_watch(entity, id);
    }

    EStatus World::CommandSink::unobserve_watch(EntityObserverId id)
    {
        return world_->unobserve_watch(id);
    }
} // namespace ecs
