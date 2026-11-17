#include "world_impl.hpp"

#include <map>
#include <mutex>
#include <new>
#include <string>
#include <string_view>
#include <utility>

namespace
{
    using ecs::Entity;
    using ecs::EntityGeneration;
    using ecs::EntityIndex;
    using ecs::EStatus;
    using ecs::kMaxEntityName;
    using ecs::kNullEntity;

    struct Slot
    {
        EntityGeneration generation = 0;
        const std::string* text = nullptr;
    };

    static_assert(sizeof(void (*)(void*)) == sizeof(void (*)(void*, Entity)));
    static_assert(sizeof(void (*)(void*)) ==
                  sizeof(void (*)(void*,
                                  std::uint64_t*,
                                  void (*)(std::uint64_t&, const void*, std::size_t))));

    struct Store
    {
        void (*free_store)(void*) = nullptr;
        void (*release_entity)(void*, Entity) = nullptr;
        void (*feed_hash)(void*,
                          std::uint64_t*,
                          void (*)(std::uint64_t&, const void*, std::size_t)) = nullptr;
        std::map<std::string, EntityIndex, std::less<>> by_name;
        std::map<EntityIndex, Slot> by_index;
    };

    void drop_index(Store& store, EntityIndex index)
    {
        const auto slot = store.by_index.find(index);

        if (slot == store.by_index.end())
        {
            return;
        }

        const std::string* text = slot->second.text;
        store.by_index.erase(slot);

        if (text == nullptr)
        {
            return;
        }

        const auto named = store.by_name.find(*text);

        if (named != store.by_name.end() && named->second == index)
        {
            store.by_name.erase(named);
        }
    }

    void destroy_store(void* memory)
    {
        auto* store = static_cast<Store*>(memory);
        store->~Store();
        ::operator delete(memory);
    }

    void release_one(void* memory, Entity entity)
    {
        auto* store = static_cast<Store*>(memory);
        const auto slot = store->by_index.find(entity.index);

        if (slot == store->by_index.end() || slot->second.generation != entity.generation)
        {
            return;
        }

        drop_index(*store, entity.index);
    }

    void feed_hash(void* memory,
                   std::uint64_t* hash,
                   void (*fn)(std::uint64_t&, const void*, std::size_t))
    {
        if (hash == nullptr || fn == nullptr)
        {
            return;
        }

        const auto* store = static_cast<const Store*>(memory);

        for (const auto& entry : store->by_index)
        {
            const Slot& slot = entry.second;

            if (slot.text == nullptr)
            {
                continue;
            }

            const EntityIndex index = entry.first;
            const auto length = static_cast<std::uint32_t>(slot.text->size());
            fn(*hash, &index, sizeof(index));
            fn(*hash, &slot.generation, sizeof(slot.generation));
            fn(*hash, &length, sizeof(length));
            fn(*hash, slot.text->data(), slot.text->size());
        }
    }

    Store* ensure(void*& slot)
    {
        if (slot != nullptr)
        {
            return static_cast<Store*>(slot);
        }

        void* memory = ::operator new(sizeof(Store), std::nothrow);

        if (memory == nullptr)
        {
            return nullptr;
        }

        auto* store = new (memory) Store();
        store->free_store = &destroy_store;
        store->release_entity = &release_one;
        store->feed_hash = &feed_hash;
        slot = store;
        return store;
    }

    void arm_name_apply(ecs::detail::NameApplyFn apply)
    {
        static std::once_flag once;
        std::call_once(once,
                       [apply]
                       {
                           ecs::detail::name_apply = apply;
                       });
    }

    [[nodiscard]] bool listed(const Entity* filter, std::uint32_t filter_count, Entity entity)
    {
        if (filter == nullptr)
        {
            return true;
        }

        for (std::uint32_t i = 0; i < filter_count; ++i)
        {
            if (filter[i] == entity)
            {
                return true;
            }
        }

        return false;
    }
} // namespace

namespace ecs
{
    // Recorded names play back from world_entity.cpp. The pointer keeps that file from
    // naming a symbol defined in this translation unit.
    EStatus World::set_name(Entity entity, std::string_view name)
    {
        arm_name_apply(&World::apply_recorded_name);

        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (name.empty())
        {
            return EStatus::InvalidComponent;
        }

        if (name.size() > kMaxEntityName)
        {
            return EStatus::CapacityExceeded;
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            if (entity.is_null())
            {
                return EStatus::InvalidEntity;
            }

            buf->set_name(entity, name.data(), static_cast<std::uint32_t>(name.size()));
            return EStatus::Ok;
        }

        return set_name_now(entity, name);
    }

    EStatus World::clear_name(Entity entity)
    {
        arm_name_apply(&World::apply_recorded_name);

        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            if (entity.is_null())
            {
                return EStatus::InvalidEntity;
            }

            buf->set_name(entity, nullptr, 0);
            return EStatus::Ok;
        }

        return clear_name_now(entity);
    }

    std::string_view World::name(Entity entity) const
    {
        entity = resolve_pending(entity);

        if (impl_->names_ == nullptr || !impl_->pool_.alive(entity))
        {
            return {};
        }

        const auto* store = static_cast<const Store*>(impl_->names_);
        const auto slot = store->by_index.find(entity.index);

        if (slot == store->by_index.end() || slot->second.generation != entity.generation ||
            slot->second.text == nullptr)
        {
            return {};
        }

        return std::string_view(*slot->second.text);
    }

    Entity World::find_by_name(std::string_view name) const
    {
        if (impl_->names_ == nullptr || name.empty())
        {
            return kNullEntity;
        }

        const auto* store = static_cast<const Store*>(impl_->names_);
        const auto named = store->by_name.find(name);

        if (named == store->by_name.end())
        {
            return kNullEntity;
        }

        const auto slot = store->by_index.find(named->second);

        if (slot == store->by_index.end() || slot->second.text == nullptr)
        {
            return kNullEntity;
        }

        const Entity found{named->second, slot->second.generation};

        if (!impl_->pool_.alive(found))
        {
            return kNullEntity;
        }

        return found;
    }

    EStatus World::set_name_now(Entity entity, std::string_view name)
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity))
        {
            return EStatus::InvalidEntity;
        }

        if (name.empty())
        {
            return EStatus::InvalidComponent;
        }

        if (name.size() > kMaxEntityName)
        {
            return EStatus::CapacityExceeded;
        }

        Store* store = static_cast<Store*>(impl_->names_);

        if (store != nullptr)
        {
            const auto slot = store->by_index.find(entity.index);

            if (slot != store->by_index.end() && slot->second.generation == entity.generation &&
                slot->second.text != nullptr && std::string_view(*slot->second.text) == name)
            {
                return EStatus::Ok;
            }

            const auto taken = store->by_name.find(name);

            if (taken != store->by_name.end() && taken->second != entity.index)
            {
                return EStatus::AlreadyExists;
            }
        }
        else
        {
            store = ensure(impl_->names_);

            if (store == nullptr)
            {
                return EStatus::CapacityExceeded;
            }
        }

        const auto [ins, inserted] = store->by_name.emplace(std::string(name), entity.index);

        if (!inserted && ins->second != entity.index)
        {
            return EStatus::AlreadyExists;
        }

        const std::string* previous = nullptr;
        const auto slot = store->by_index.find(entity.index);

        if (slot != store->by_index.end() && slot->second.text != nullptr &&
            slot->second.text != &ins->first)
        {
            previous = slot->second.text;
        }

        store->by_index[entity.index] = Slot{entity.generation, &ins->first};

        if (previous != nullptr)
        {
            const auto old = store->by_name.find(*previous);

            if (old != store->by_name.end() && old->second == entity.index)
            {
                store->by_name.erase(old);
            }
        }

        return EStatus::Ok;
    }

    EStatus World::clear_name_now(Entity entity)
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity))
        {
            return EStatus::InvalidEntity;
        }

        auto* store = static_cast<Store*>(impl_->names_);

        if (store == nullptr)
        {
            return EStatus::Ok;
        }

        const auto slot = store->by_index.find(entity.index);

        if (slot == store->by_index.end() || slot->second.generation != entity.generation)
        {
            return EStatus::Ok;
        }

        drop_index(*store, entity.index);
        return EStatus::Ok;
    }

    EStatus World::apply_recorded_name(Entity entity, const void* bytes, std::uint32_t size)
    {
        if (size == 0)
        {
            return clear_name_now(entity);
        }

        if (bytes == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        return set_name_now(
            entity,
            std::string_view(static_cast<const char*>(bytes), static_cast<std::size_t>(size)));
    }

    void World::export_names(const Entity* filter,
                             std::uint32_t filter_count,
                             void* user,
                             void (*emit)(void*, Entity, const char*, std::uint32_t)) const
    {
        if (impl_->names_ == nullptr || emit == nullptr)
        {
            return;
        }

        const auto* store = static_cast<const Store*>(impl_->names_);

        for (const auto& entry : store->by_index)
        {
            const Slot& slot = entry.second;

            if (slot.text == nullptr)
            {
                continue;
            }

            const Entity entity{entry.first, slot.generation};

            if (!impl_->pool_.alive(entity) || !listed(filter, filter_count, entity))
            {
                continue;
            }

            emit(user, entity, slot.text->data(), static_cast<std::uint32_t>(slot.text->size()));
        }
    }

    bool World::testing_names_allocated() const
    {
        return impl_->names_ != nullptr;
    }
} // namespace ecs
