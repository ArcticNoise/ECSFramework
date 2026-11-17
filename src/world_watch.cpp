#include "world_impl.hpp"

#include <ecs/CommandSink.hpp>

#include <map>
#include <mutex>
#include <vector>

// Per-entity watches ride on the type-wide observer list. Each (kind, type) with a live watch
// owns one internal observer whose invoke is watch_dispatch, so has_kind, queue_event, and fire
// are unchanged, and a world without watches pays nothing.
namespace
{
    using ecs::Entity;
    using ecs::EntityObserverId;
    using ecs::ObserverId;

    struct WatchTable;

    // The fn of a hook observer. The observer slot owns it.
    struct HookContext
    {
        WatchTable* table = nullptr;
        std::uint8_t kind = 0;
        const void* type_key = nullptr;
    };

    struct Hook
    {
        std::uint8_t kind = 0;
        const void* type_key = nullptr;
        // Null until the next playback or a direct observe registers it.
        ObserverId id = ecs::kNullObserver;
        // Allocated watches of this (kind, type), recorded or active.
        std::uint32_t count = 0;
    };

    struct Watch
    {
        Entity entity{};
        std::uint8_t kind = 0;
        const void* type_key = nullptr;
        void* fn = nullptr;
        void (*invoke)(void*, Entity, const void*) = nullptr;
        void (*destroy)(void*) = nullptr;
        std::uint32_t generation = 1;
        bool used = false;
        // Linked under its entity. A recorded watch becomes active when its command plays.
        bool active = false;
        // Unobserved from a buffer: skipped now, freed when that command plays.
        bool dead = false;
        // False for a recorded OnModified watch until its activating drain ends.
        bool armed = true;
    };

    struct WatchTable
    {
        std::vector<Watch> slots = std::vector<Watch>(1); // index 0 is the null id
        std::vector<std::uint32_t> free;
        // Active watches per entity, in activation order.
        std::map<Entity, std::vector<std::uint32_t>> by_entity;
        std::vector<Hook> hooks;
        bool unarmed = false;
    };

    // observe and unobserve can run in parallel parts; everything else runs on one thread.
    std::mutex& watch_mutex()
    {
        static std::mutex mutex;
        return mutex;
    }

    [[nodiscard]] WatchTable* table_of(const ecs::Extras* extras)
    {
        return extras != nullptr ? static_cast<WatchTable*>(extras->watches) : nullptr;
    }

    [[nodiscard]] Watch* live(WatchTable* table, EntityObserverId id)
    {
        if (table == nullptr || id.index == 0 || id.index >= table->slots.size())
        {
            return nullptr;
        }

        Watch& watch = table->slots[id.index];
        return watch.used && watch.generation == id.generation ? &watch : nullptr;
    }

    [[nodiscard]] Hook* find_hook(WatchTable& table, std::uint8_t kind, const void* type_key)
    {
        for (Hook& hook : table.hooks)
        {
            if (hook.kind == kind && hook.type_key == type_key)
            {
                return &hook;
            }
        }

        return nullptr;
    }

    void destroy_context(void* fn)
    {
        delete static_cast<HookContext*>(fn);
    }
} // namespace

namespace ecs
{
    void detail::watch_dispatch(void* fn, Entity entity, const void* payload)
    {
        const HookContext& context = *static_cast<const HookContext*>(fn);
        WatchTable& table = *context.table;
        const auto found = table.by_entity.find(entity);

        if (found == table.by_entity.end())
        {
            return;
        }

        // A callback records observe and unobserve, so this list and these watches stay put.
        // slots can grow, so index it each time.
        for (std::uint32_t index : found->second)
        {
            const Watch& watch = table.slots[index];

            if (watch.dead || !watch.armed || watch.kind != context.kind ||
                watch.type_key != context.type_key)
            {
                continue;
            }

            watch.invoke(watch.fn, entity, payload);
        }
    }

    EStatus World::observe_impl(Entity entity,
                                EObserverKind kind,
                                const void* type_key,
                                void* fn,
                                void (*invoke)(void*, Entity, const void*),
                                void (*destroy)(void*),
                                EntityObserverId* out)
    {
        *out = kNullEntityObserver;
        EStatus status = EStatus::Ok;
        const auto info = impl_->components_.type_info(type_key);
        Commands* buf = nullptr;

        if (foreign_running())
        {
            note_foreign_system();
            status = EStatus::AccessConflict;
        }
        else if (fn == nullptr || invoke == nullptr || destroy == nullptr ||
                 static_cast<std::uint8_t>(kind) > 2)
        {
            status = EStatus::Internal;
        }
        else if (entity.is_null())
        {
            status = EStatus::InvalidEntity;
        }
        else if (!info.has_value())
        {
            status = EStatus::InvalidComponent;
        }
        else if (has_flag(info.value().flags, EComponentFlags::Singleton))
        {
            status = EStatus::IsSingleton;
        }
        else
        {
            buf = impl_->active_commands(impl_->current_commands_);

            if (buf == nullptr)
            {
                entity = resolve_pending(entity);

                if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
                {
                    status = EStatus::InvalidEntity;
                }
            }
        }

        if (status != EStatus::Ok)
        {
            if (fn != nullptr && destroy != nullptr)
            {
                destroy(fn);
            }

            return status;
        }

        EntityObserverId id{};
        const auto kind_byte = static_cast<std::uint8_t>(kind);
        {
            const std::lock_guard<std::mutex> lock(watch_mutex());
            Extras& extras = impl_->ensure_extras();

            if (extras.watches == nullptr)
            {
                extras.watches = new WatchTable();
            }

            WatchTable& table = *table_of(&extras);

            if (!table.free.empty())
            {
                id.index = table.free.back();
                table.free.pop_back();
            }
            else
            {
                id.index = static_cast<std::uint32_t>(table.slots.size());
                table.slots.emplace_back();
            }

            Watch& watch = table.slots[id.index];
            watch.kind = kind_byte;
            watch.type_key = type_key;
            watch.fn = fn;
            watch.invoke = invoke;
            watch.destroy = destroy;
            watch.used = true;
            watch.armed = buf == nullptr || kind != EObserverKind::Modified;
            id.generation = watch.generation;
            Hook* hook = find_hook(table, kind_byte, type_key);

            if (hook == nullptr)
            {
                table.hooks.push_back(Hook{kind_byte, type_key, kNullObserver, 0});
                hook = &table.hooks.back();
            }

            ++hook->count;
        }

        if (buf != nullptr)
        {
            buf->record_watch(entity, id);
            *out = id;
            return EStatus::Ok;
        }

        status = watch_activate(entity, id);

        if (status == EStatus::Ok)
        {
            *out = id;
        }

        return status;
    }

    EStatus World::unobserve(EntityObserverId id)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        Commands* buf = impl_->active_commands(impl_->current_commands_);
        {
            const std::lock_guard<std::mutex> lock(watch_mutex());
            Watch* watch = live(table_of(impl_->extras()), id);

            if (watch == nullptr || watch->dead)
            {
                return EStatus::NotFound;
            }

            if (buf != nullptr)
            {
                watch->dead = true;
            }
        }

        if (buf != nullptr)
        {
            buf->record_unwatch(id);
            return EStatus::Ok;
        }

        watch_free(id.index);
        return EStatus::Ok;
    }

    EStatus World::watch_activate(Entity entity, EntityObserverId id)
    {
        WatchTable* table = table_of(impl_->extras());
        Watch* watch = live(table, id);

        if (watch == nullptr || watch->active)
        {
            return EStatus::NotFound;
        }

        entity = resolve_pending(entity);

        if (watch->dead)
        {
            watch_free(id.index);
            return EStatus::Ok;
        }

        if (detail::is_pending(entity) || entity.is_null() || !impl_->pool_.alive(entity) ||
            impl_->doomed(entity))
        {
            watch_free(id.index);
            return EStatus::InvalidEntity;
        }

        const EStatus hooked = watches_prepare();
        const Hook* hook = find_hook(*table, watch->kind, watch->type_key);

        if (hook == nullptr || hook->id.is_null())
        {
            watch_free(id.index);
            return hooked != EStatus::Ok ? hooked : EStatus::Internal;
        }

        watch->entity = entity;
        watch->active = true;
        table->unarmed = table->unarmed || !watch->armed;
        table->by_entity[entity].push_back(id.index);
        return EStatus::Ok;
    }

    EStatus World::watch_release(EntityObserverId id)
    {
        if (live(table_of(impl_->extras()), id) == nullptr)
        {
            return EStatus::NotFound;
        }

        watch_free(id.index);
        return EStatus::Ok;
    }

    void World::watch_free(std::uint32_t index)
    {
        WatchTable& table = *table_of(impl_->extras());
        Watch& watch = table.slots[index];
        void* fn = watch.fn;
        void (*destroy)(void*) = watch.destroy;
        ObserverId unused = kNullObserver;

        if (watch.active)
        {
            const auto found = table.by_entity.find(watch.entity);
            std::vector<std::uint32_t>& list = found->second;
            list.erase(std::find(list.begin(), list.end(), index));

            if (list.empty())
            {
                table.by_entity.erase(found);
            }
        }

        for (std::size_t i = 0; i < table.hooks.size(); ++i)
        {
            Hook& hook = table.hooks[i];

            if (hook.kind == watch.kind && hook.type_key == watch.type_key)
            {
                if (--hook.count == 0)
                {
                    unused = hook.id;
                    table.hooks.erase(table.hooks.begin() + static_cast<std::ptrdiff_t>(i));
                }

                break;
            }
        }

        std::uint32_t generation = watch.generation + 1;

        if (generation == 0)
        {
            generation = 1;
        }

        watch = Watch{};
        watch.generation = generation;
        table.free.push_back(index);
        destroy(fn);

        if (!unused.is_null())
        {
            static_cast<void>(remove_observer_now(unused));
        }
    }

    EStatus World::watches_prepare()
    {
        WatchTable& table = *table_of(impl_->extras());
        EStatus status = EStatus::Ok;

        for (Hook& hook : table.hooks)
        {
            if (!hook.id.is_null())
            {
                continue;
            }

            auto* context = new HookContext{&table, hook.kind, hook.type_key};
            const EStatus made = observer_impl(static_cast<EObserverKind>(hook.kind),
                                               hook.type_key,
                                               context,
                                               &detail::watch_dispatch,
                                               &destroy_context,
                                               false,
                                               &hook.id);

            if (made != EStatus::Ok && status == EStatus::Ok)
            {
                status = made;
            }
        }

        return status;
    }

    void World::watches_drop(Entity entity)
    {
        WatchTable& table = *table_of(impl_->extras());
        const auto found = table.by_entity.find(entity);

        if (found == table.by_entity.end())
        {
            return;
        }

        const std::vector<std::uint32_t> doomed = found->second;

        for (std::uint32_t index : doomed)
        {
            watch_free(index);
        }
    }

    void World::watches_arm()
    {
        WatchTable& table = *table_of(impl_->extras());

        if (!table.unarmed)
        {
            return;
        }

        for (Watch& watch : table.slots)
        {
            watch.armed = watch.armed || watch.active;
        }

        table.unarmed = false;
    }

    void World::watches_free() noexcept
    {
        Extras& extras = *impl_->extras();
        auto* table = table_of(&extras);

        for (const Hook& hook : table->hooks)
        {
            if (!hook.id.is_null())
            {
                static_cast<void>(remove_observer_now(hook.id));
            }
        }

        for (Watch& watch : table->slots)
        {
            if (watch.used)
            {
                watch.destroy(watch.fn);
            }
        }

        delete table;
        extras.watches = nullptr;
    }

    EStatus World::CommandSink::watch_activate(Entity entity, EntityObserverId id)
    {
        return world_->watch_activate(entity, id);
    }

    EStatus World::CommandSink::watch_release(EntityObserverId id)
    {
        return world_->watch_release(id);
    }
} // namespace ecs
