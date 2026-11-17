#include "world_impl.hpp"

#include <ecs/CommandSink.hpp>

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    using ecs::Entity;

    // One map owns the strings and finds an entity by name. by_index points from an entity
    // index back to its map entry, so name() and destroy cost one array read. Map nodes never
    // move, so name() can return a view of the key.
    struct NameTable
    {
        using Map = std::map<std::string, Entity, std::less<>>;
        using Entry = Map::value_type;

        Map by_name;
        std::vector<const Entry*> by_index;

        [[nodiscard]] const Entry* of(Entity entity) const
        {
            if (entity.index >= by_index.size())
            {
                return nullptr;
            }

            const Entry* entry = by_index[entity.index];
            return entry != nullptr && entry->second == entity ? entry : nullptr;
        }

        void drop(const Entry* entry)
        {
            by_index[entry->second.index] = nullptr;
            by_name.erase(by_name.find(entry->first));
        }
    };

    [[nodiscard]] NameTable* table(const ecs::Extras* extras)
    {
        return extras != nullptr ? static_cast<NameTable*>(extras->names) : nullptr;
    }
} // namespace

namespace ecs
{
    EStatus World::set_name(Entity entity, std::string_view name)
    {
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
        const NameTable* names = table(impl_->extras());

        if (names == nullptr)
        {
            return {};
        }

        const NameTable::Entry* entry = names->of(resolve_pending(entity));
        return entry != nullptr ? std::string_view(entry->first) : std::string_view{};
    }

    Entity World::find_by_name(std::string_view name) const
    {
        const NameTable* names = table(impl_->extras());

        if (names == nullptr)
        {
            return kNullEntity;
        }

        const NameTable::Map& by_name = names->by_name;
        const auto found = by_name.find(name);
        return found != by_name.end() ? found->second : kNullEntity;
    }

    EStatus World::set_name_now(Entity entity, std::string_view name)
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            return EStatus::InvalidEntity;
        }

        Extras& extras = impl_->ensure_extras();

        if (extras.names == nullptr)
        {
            extras.names = new NameTable();
        }

        NameTable& names = *table(&extras);
        const auto [entry, inserted] = names.by_name.try_emplace(std::string(name), entity);

        if (!inserted)
        {
            return entry->second == entity ? EStatus::Ok : EStatus::AlreadyExists;
        }

        if (const NameTable::Entry* previous = names.of(entity))
        {
            names.drop(previous);
        }

        if (names.by_index.size() <= entity.index)
        {
            names.by_index.resize(static_cast<std::size_t>(entity.index) + 1, nullptr);
        }

        names.by_index[entity.index] = &*entry;
        return EStatus::Ok;
    }

    EStatus World::clear_name_now(Entity entity)
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity))
        {
            return EStatus::InvalidEntity;
        }

        names_release(entity);
        return EStatus::Ok;
    }

    void World::names_release(Entity entity)
    {
        NameTable* names = table(impl_->extras());

        if (names == nullptr)
        {
            return;
        }

        if (const NameTable::Entry* entry = names->of(entity))
        {
            names->drop(entry);
        }
    }

    void World::names_free() noexcept
    {
        Extras* extras = impl_->extras();

        if (extras != nullptr)
        {
            delete table(extras);
            extras->names = nullptr;
        }
    }

    void World::names_feed_hash(std::uint64_t& hash,
                                void (*feed)(std::uint64_t&, const void*, std::size_t)) const
    {
        const NameTable* names = table(impl_->extras());

        if (names == nullptr)
        {
            return;
        }

        for (const NameTable::Entry* entry : names->by_index)
        {
            if (entry == nullptr)
            {
                continue;
            }

            const auto length = static_cast<std::uint32_t>(entry->first.size());
            feed(hash, &entry->second.index, sizeof(entry->second.index));
            feed(hash, &entry->second.generation, sizeof(entry->second.generation));
            feed(hash, &length, sizeof(length));
            feed(hash, entry->first.data(), entry->first.size());
        }
    }

    EStatus World::CommandSink::set_name(Entity entity, const void* bytes, std::uint32_t size)
    {
        if (size == 0)
        {
            return world_->clear_name_now(entity);
        }

        return world_->set_name_now(
            entity,
            std::string_view(static_cast<const char*>(bytes), static_cast<std::size_t>(size)));
    }

    bool World::testing_names_allocated() const
    {
        return table(impl_->extras()) != nullptr;
    }
} // namespace ecs
