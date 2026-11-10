#include "world_impl.hpp"

#include <ecs/CommandSink.hpp>

#include <vector>

namespace
{
    constexpr std::uint64_t kFnvOffset = 14695981039346656037ull;
    constexpr std::uint64_t kFnvPrime = 1099511628211ull;

    void fnv1a_feed(std::uint64_t& hash, const void* data, std::size_t size)
    {
        const auto* bytes = static_cast<const std::uint8_t*>(data);

        for (std::size_t i = 0; i < size; ++i)
        {
            hash ^= bytes[i];
            hash *= kFnvPrime;
        }
    }
} // namespace

namespace ecs
{
    Entity World::reserve_entity()
    {
        std::lock_guard<std::mutex> lock(impl_->entity_mutex_);
        return impl_->pool_.reserve();
    }

    EStatus World::commit_reserved(Entity entity)
    {
        if (entity.is_null())
        {
            return EStatus::CapacityExceeded;
        }

        const EStatus s = impl_->pool_.commit(entity);

        if (s != EStatus::Ok)
        {
            return s;
        }

        const std::uint32_t row = impl_->store_.insert(0, entity);
        impl_->locations_[entity.index] = Impl::Location{0, row};
        return EStatus::Ok;
    }

    void World::note_pending(Entity pending, Entity real)
    {
        impl_->pending_realized_.push_back({pending, real});
    }

    void World::forget_pending_for(Entity real)
    {
        auto& table = impl_->pending_realized_;
        table.erase(std::remove_if(table.begin(),
                                   table.end(),
                                   [&](const std::pair<Entity, Entity>& pair)
                                   {
                                       return pair.second == real;
                                   }),
                    table.end());
    }

    Entity World::resolve_pending(Entity entity) const
    {
        if (!detail::is_pending(entity))
        {
            return entity;
        }

        for (const auto& pair : impl_->pending_realized_)
        {
            if (pair.first == entity)
            {
                return pair.second;
            }
        }

        return entity;
    }

    EStatus World::context_add(Commands* commands,
                               Entity entity,
                               const void* type_key,
                               const void* bytes,
                               std::uint32_t size)
    {
        if (commands == nullptr)
        {
            return EStatus::Internal;
        }

        if (entity.is_null())
        {
            return EStatus::InvalidEntity;
        }

        ComponentTypeId id = 0;
        EStatus status = EStatus::Ok;

        if (!impl_->resolve_regular(type_key, id, status))
        {
            return status;
        }

        if (impl_->stripping_ && impl_->is_one_frame(id))
        {
            return EStatus::Internal;
        }

        commands->add(entity, id, bytes, size);
        return EStatus::Ok;
    }

    EStatus World::context_add_span(Commands* commands,
                                    Entity entity,
                                    const void* const* type_keys,
                                    const void* const* bytes,
                                    const std::uint32_t* sizes,
                                    std::uint32_t count)
    {
        if (commands == nullptr || type_keys == nullptr || count == 0)
        {
            return EStatus::Internal;
        }

        if (entity.is_null())
        {
            return EStatus::InvalidEntity;
        }

        constexpr std::uint32_t kStack = 8;
        ComponentTypeId id_stack[kStack];
        const void* byte_stack[kStack];
        std::uint32_t size_stack[kStack];
        std::vector<ComponentTypeId> id_heap;
        std::vector<const void*> byte_heap;
        std::vector<std::uint32_t> size_heap;
        ComponentTypeId* ids = id_stack;
        const void** out_bytes = byte_stack;
        std::uint32_t* out_sizes = size_stack;

        if (count > kStack)
        {
            id_heap.resize(count);
            byte_heap.resize(count);
            size_heap.resize(count);
            ids = id_heap.data();
            out_bytes = byte_heap.data();
            out_sizes = size_heap.data();
        }

        EStatus first = EStatus::Ok;
        std::uint32_t kept = 0;

        for (std::uint32_t i = 0; i < count; ++i)
        {
            ComponentTypeId id = 0;
            EStatus status = EStatus::Ok;

            if (!impl_->resolve_regular(type_keys[i], id, status))
            {
                if (first == EStatus::Ok)
                {
                    first = status;
                }

                continue;
            }

            if (impl_->stripping_ && impl_->is_one_frame(id))
            {
                if (first == EStatus::Ok)
                {
                    first = EStatus::Internal;
                }

                continue;
            }

            ids[kept] = id;
            out_bytes[kept] = bytes != nullptr ? bytes[i] : nullptr;
            out_sizes[kept] = sizes != nullptr ? sizes[i] : 0;
            ++kept;
        }

        if (kept > 0)
        {
            commands->add_span(entity, ids, out_bytes, out_sizes, kept);
        }

        return first;
    }

    EStatus World::context_remove(Commands* commands, Entity entity, const void* type_key)
    {
        if (commands == nullptr)
        {
            return EStatus::Internal;
        }

        if (entity.is_null())
        {
            return EStatus::InvalidEntity;
        }

        ComponentTypeId id = 0;
        EStatus status = EStatus::Ok;

        if (!impl_->resolve_regular(type_key, id, status))
        {
            return status;
        }

        commands->remove(entity, id);
        return EStatus::Ok;
    }

    EStatus World::context_remove_span(Commands* commands,
                                       Entity entity,
                                       const void* const* type_keys,
                                       std::uint32_t count)
    {
        if (commands == nullptr || type_keys == nullptr || count == 0)
        {
            return EStatus::Internal;
        }

        if (entity.is_null())
        {
            return EStatus::InvalidEntity;
        }

        constexpr std::uint32_t kStack = 8;
        ComponentTypeId id_stack[kStack];
        std::vector<ComponentTypeId> id_heap;
        ComponentTypeId* ids = id_stack;

        if (count > kStack)
        {
            id_heap.resize(count);
            ids = id_heap.data();
        }

        EStatus first = EStatus::Ok;
        std::uint32_t kept = 0;

        for (std::uint32_t i = 0; i < count; ++i)
        {
            ComponentTypeId id = 0;
            EStatus status = EStatus::Ok;

            if (!impl_->resolve_regular(type_keys[i], id, status))
            {
                if (first == EStatus::Ok)
                {
                    first = status;
                }

                continue;
            }

            ids[kept] = id;
            ++kept;
        }

        if (kept > 0)
        {
            commands->remove_span(entity, ids, kept);
        }

        return first;
    }

    Entity World::CommandSink::create()
    {
        return world_->create();
    }

    EStatus World::CommandSink::destroy(Entity entity)
    {
        return world_->destroy(entity);
    }

    EStatus World::CommandSink::add(Entity entity,
                                    ComponentTypeId type,
                                    const void* bytes,
                                    std::uint32_t size)
    {
        return world_->apply_add(entity, type, bytes, size);
    }

    EStatus World::CommandSink::add_span(Entity entity,
                                         const ComponentTypeId* types,
                                         const void* const* bytes,
                                         const std::uint32_t* sizes,
                                         std::uint32_t count)
    {
        return world_->apply_add_span(entity, types, bytes, sizes, count);
    }

    EStatus World::CommandSink::remove(Entity entity, ComponentTypeId type)
    {
        return world_->apply_remove(entity, type);
    }

    EStatus World::CommandSink::remove_span(Entity entity,
                                            const ComponentTypeId* types,
                                            std::uint32_t count)
    {
        return world_->apply_remove_span(entity, types, count);
    }

    EStatus World::CommandSink::set_singleton(ComponentTypeId type,
                                              const void* bytes,
                                              std::uint32_t size)
    {
        return world_->apply_set_singleton(type, bytes, size);
    }

    EStatus World::CommandSink::remove_singleton(ComponentTypeId type)
    {
        return world_->apply_remove_singleton(type);
    }

    void World::CommandSink::note_pending(Entity pending, Entity real)
    {
        world_->note_pending(pending, real);
    }

    EStatus World::CommandSink::add_relation(Entity source, Entity target, ComponentTypeId relation)
    {
        return world_->apply_add_relation(relation, source, target);
    }

    EStatus World::CommandSink::remove_relation(Entity source,
                                                Entity target,
                                                ComponentTypeId relation)
    {
        return world_->apply_remove_relation(relation, source, target);
    }

    EStatus World::play_commands(Commands* commands)
    {
        if (commands == nullptr)
        {
            return EStatus::Internal;
        }

        CommandSink sink{*this};
        return commands->playback(sink);
    }

    Entity World::create()
    {
        if (foreign_running())
        {
            note_foreign_system();
            return kNullEntity;
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            return buf->create(*this);
        }

        const Entity e = impl_->pool_.create();

        if (e.is_null())
        {
            return e;
        }

        const std::uint32_t row = impl_->store_.insert(0, e);
        impl_->locations_[e.index] = Impl::Location{0, row};
        return e;
    }

    EStatus World::destroy(Entity entity)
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

            buf->destroy(entity);
            return EStatus::Ok;
        }

        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            return EStatus::InvalidEntity;
        }

        if (impl_->relations_ != nullptr)
        {
            if (impl_->relations_->cascade_contains(entity.index))
            {
                return EStatus::Ok;
            }

            std::vector<Entity> order;
            plan_relation_cascade(entity, order);

            EStatus status = EStatus::Ok;

            for (Entity dying : order)
            {
                const EStatus relations = cleanup_relations(dying);

                if (relations != EStatus::Ok && status == EStatus::Ok)
                {
                    status = relations;
                }
            }

            for (Entity dying : order)
            {
                const EStatus step = destroy_components(dying);
                impl_->relations_->cascade_unmark(dying.index);

                if (step != EStatus::Ok && status == EStatus::Ok)
                {
                    status = step;
                }
            }

            return status;
        }

        return destroy_components(entity);
    }

    EStatus World::destroy_components(Entity entity)
    {
        if (!impl_->pool_.alive(entity))
        {
            return EStatus::InvalidEntity;
        }

        if (!impl_->has_kind(EObserverKind::Removed))
        {
            impl_->detach(entity);
            const EStatus s = impl_->pool_.destroy(entity);
            forget_pending_for(entity);
            return s;
        }

        const Impl::Location loc = impl_->locations_[entity.index];
        const std::vector<ComponentTypeId> sig = impl_->store_.signature(loc.archetype);

        for (ComponentTypeId type : sig)
        {
            const void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, type);
            impl_->queue_event(EObserverKind::Removed, entity, type, ptr);
        }

        impl_->detach(entity);
        impl_->pending_destroy_.push_back(entity);

        if (!impl_->in_update_ && impl_->defer_observer_drain_ == 0 && !impl_->draining_)
        {
            return drain_observers();
        }

        return EStatus::Ok;
    }

    bool World::alive(Entity entity) const
    {
        return impl_->pool_.alive(resolve_pending(entity));
    }

    const WorldConfig& World::config() const
    {
        return impl_->config_;
    }

    EntityIndex World::living_count() const
    {
        return impl_->pool_.living_count();
    }

    std::uint64_t World::state_hash() const
    {
        std::uint64_t hash = kFnvOffset;
        const EntityIndex hi = impl_->pool_.high_water();

        for (EntityIndex i = 1; i < hi; ++i)
        {
            if (!impl_->pool_.slot_alive(i) || i >= impl_->locations_.size())
            {
                continue;
            }

            const EntityGeneration gen = impl_->pool_.generation_at(i);
            fnv1a_feed(hash, &i, sizeof(i));
            fnv1a_feed(hash, &gen, sizeof(gen));
            const Impl::Location& loc = impl_->locations_[i];
            const std::vector<ComponentTypeId>& sig = impl_->store_.signature(loc.archetype);

            for (ComponentTypeId type : sig)
            {
                fnv1a_feed(hash, &type, sizeof(type));
                const void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, type);
                const auto info = impl_->components_.type_at(type);

                if (ptr != nullptr && info.size != 0)
                {
                    fnv1a_feed(hash, ptr, info.size);
                }
            }
        }

        const std::size_t n = impl_->components_.type_count();

        for (std::size_t i = 0; i < n; ++i)
        {
            const auto t = impl_->components_.type_at(i);

            if (!has_flag(t.flags, EComponentFlags::Singleton) || t.id >= impl_->singletons_.size())
            {
                continue;
            }

            const Impl::SingletonSlot& slot = impl_->singletons_[t.id];

            if (!slot.present)
            {
                continue;
            }

            fnv1a_feed(hash, &t.id, sizeof(t.id));

            if (slot.data && slot.size != 0)
            {
                fnv1a_feed(hash, slot.data.get(), slot.size);
            }
        }

        if (impl_->relations_ != nullptr && !impl_->relations_->empty())
        {
            struct Feed
            {
                std::uint64_t* hash = nullptr;
            };
            Feed feed{&hash};
            impl_->relations_->visit_pairs(
                &feed,
                [](void* user, std::uint16_t id, Entity source, Entity target)
                {
                    auto* state = static_cast<Feed*>(user);
                    fnv1a_feed(*state->hash, &id, sizeof(id));
                    fnv1a_feed(*state->hash, &source.index, sizeof(source.index));
                    fnv1a_feed(*state->hash, &source.generation, sizeof(source.generation));
                    fnv1a_feed(*state->hash, &target.index, sizeof(target.index));
                    fnv1a_feed(*state->hash, &target.generation, sizeof(target.generation));
                });
        }

        return hash;
    }
} // namespace ecs
