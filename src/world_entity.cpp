#include "world_impl.hpp"

#include <ecs/CommandSink.hpp>

#include <algorithm>
#include <cstring>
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

    void note_target(void* user, ecs::Entity target)
    {
        static_cast<std::vector<ecs::Entity>*>(user)->push_back(target);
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
        const auto offsets = entity_offsets_for(type_key);

        if (!offsets.empty())
        {
            commands->note_value_fields(0,
                                        size,
                                        offsets.data(),
                                        static_cast<std::uint32_t>(offsets.size()));
        }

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
        const void* key_stack[kStack];
        std::uint32_t size_stack[kStack];
        std::vector<ComponentTypeId> id_heap;
        std::vector<const void*> byte_heap;
        std::vector<const void*> key_heap;
        std::vector<std::uint32_t> size_heap;
        ComponentTypeId* ids = id_stack;
        const void** out_bytes = byte_stack;
        const void** keys = key_stack;
        std::uint32_t* out_sizes = size_stack;

        if (count > kStack)
        {
            id_heap.resize(count);
            byte_heap.resize(count);
            key_heap.resize(count);
            size_heap.resize(count);
            ids = id_heap.data();
            out_bytes = byte_heap.data();
            keys = key_heap.data();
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
            keys[kept] = type_keys[i];
            ++kept;
        }

        if (kept > 0)
        {
            commands->add_span(entity, ids, out_bytes, out_sizes, kept);

            for (std::uint32_t i = 0; i < kept; ++i)
            {
                const auto offsets = entity_offsets_for(keys[i]);

                if (!offsets.empty())
                {
                    commands->note_last_span_fields(i,
                                                    offsets.data(),
                                                    static_cast<std::uint32_t>(offsets.size()));
                }
            }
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

    EStatus World::CommandSink::add_relation(Entity source,
                                             Entity target,
                                             ComponentTypeId relation,
                                             const void* payload,
                                             std::uint32_t payload_size)
    {
        return world_->apply_add_relation(relation, source, target, payload, payload_size);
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

        // Hooks for watches recorded since the last playback go in first, so an event this
        // playback queues reaches a watch whatever the command order.
        if (const Extras* extras = impl_->extras(); extras != nullptr && extras->watches != nullptr)
        {
            watches_prepare();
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
                EStatus arrays = EStatus::Ok;

                if (impl_->arrays_ != nullptr)
                {
                    arrays = arrays_release_entity(dying);
                }

                const EStatus step = destroy_components(dying);
                impl_->relations_->cascade_unmark(dying.index);

                if (arrays != EStatus::Ok && status == EStatus::Ok)
                {
                    status = arrays;
                }

                if (step != EStatus::Ok && status == EStatus::Ok)
                {
                    status = step;
                }
            }

            return status;
        }

        EStatus arrays = EStatus::Ok;

        if (impl_->arrays_ != nullptr)
        {
            arrays = arrays_release_entity(entity);
        }

        const EStatus step = destroy_components(entity);

        if (arrays != EStatus::Ok)
        {
            return arrays;
        }

        return step;
    }

    EStatus World::destroy_components(Entity entity)
    {
        if (!impl_->pool_.alive(entity))
        {
            return EStatus::InvalidEntity;
        }

        if (const Extras* extras = impl_->extras())
        {
            if (extras->names != nullptr)
            {
                names_release(entity);
            }

            // With an OnRemoved observer the watches stay until that batch has fired; the
            // destroy loop in drain_observers drops them.
            if (extras->watches != nullptr && !impl_->has_kind(EObserverKind::Removed))
            {
                watches_drop(entity);
            }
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
        const bool hash_disabled = impl_->store_.any_disabled();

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

            if (hash_disabled && !impl_->store_.row_is_enabled(loc.archetype, loc.row))
            {
                // Fed where a component id would go; no component has this id.
                const ComponentTypeId disabled_marker = kNoTermType;
                fnv1a_feed(hash, &disabled_marker, sizeof(disabled_marker));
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
                const World* world = nullptr;
            };
            Feed feed{&hash, this};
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
                    const void* bytes = nullptr;
                    std::uint32_t size = 0;
                    state->world->read_relation_payload(id, source, target, bytes, size);

                    if (bytes != nullptr && size != 0)
                    {
                        fnv1a_feed(*state->hash, bytes, size);
                    }
                });
        }

        if (impl_->messages_ != nullptr)
        {
            struct Feed
            {
                std::uint64_t* hash = nullptr;
            };
            Feed feed{&hash};
            impl_->messages_->visit(
                &feed,
                [](void* user,
                   std::uint16_t id,
                   const void* bytes,
                   std::uint32_t size,
                   std::uint32_t count)
                {
                    auto* state = static_cast<Feed*>(user);
                    fnv1a_feed(*state->hash, &id, sizeof(id));
                    fnv1a_feed(*state->hash, &count, sizeof(count));

                    if (bytes != nullptr && size != 0 && count != 0)
                    {
                        fnv1a_feed(*state->hash, bytes, static_cast<std::size_t>(size) * count);
                    }
                });
        }

        if (impl_->arrays_ != nullptr)
        {
            arrays_feed_hash(hash, &fnv1a_feed);
        }

        if (const Extras* extras = impl_->extras(); extras != nullptr && extras->names != nullptr)
        {
            names_feed_hash(hash, &fnv1a_feed);
        }

        return hash;
    }

    EStatus World::create_n(std::uint32_t count, Entity* out)
    {
        return create_n_impl(count, out, nullptr, nullptr, nullptr, 0);
    }

    EStatus World::create_n_impl(std::uint32_t count,
                                 Entity* out,
                                 const void* const* type_keys,
                                 const void* const* bytes,
                                 const std::uint32_t* sizes,
                                 std::uint32_t type_count)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (count == 0)
        {
            return EStatus::Ok;
        }

        if (out == nullptr)
        {
            return EStatus::InvalidEntity;
        }

        if (type_count > 0)
        {
            if (type_keys == nullptr)
            {
                return EStatus::InvalidComponent;
            }

            for (std::uint32_t i = 0; i < type_count; ++i)
            {
                if (check_declared_access(type_keys[i], true) != EStatus::Ok)
                {
                    return EStatus::AccessConflict;
                }
            }

            if (!impl_->built_)
            {
                return EStatus::WorldNotBuilt;
            }
        }

        std::vector<ComponentTypeId> ids(type_count);
        std::vector<const void*> kept_bytes(type_count);
        std::vector<std::uint32_t> kept_sizes(type_count);

        for (std::uint32_t i = 0; i < type_count; ++i)
        {
            ComponentTypeId id = 0;
            EStatus status = EStatus::Ok;

            if (!impl_->resolve_regular(type_keys[i], id, status))
            {
                return status;
            }

            for (std::uint32_t k = 0; k < i; ++k)
            {
                if (ids[k] == id)
                {
                    return EStatus::AlreadyExists;
                }
            }

            ids[i] = id;
            kept_bytes[i] = bytes != nullptr ? bytes[i] : nullptr;
            kept_sizes[i] = sizes != nullptr ? sizes[i] : 0;
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            return buf->create_n(*this,
                                 count,
                                 type_count == 0 ? nullptr : ids.data(),
                                 type_count == 0 ? nullptr : kept_bytes.data(),
                                 type_count == 0 ? nullptr : kept_sizes.data(),
                                 type_count,
                                 out);
        }

        return create_n_now(count,
                            out,
                            type_count == 0 ? nullptr : ids.data(),
                            type_count == 0 ? nullptr : kept_bytes.data(),
                            type_count == 0 ? nullptr : kept_sizes.data(),
                            type_count);
    }

    EStatus World::create_n_now(std::uint32_t count,
                                Entity* out,
                                const ComponentTypeId* types,
                                const void* const* bytes,
                                const std::uint32_t* sizes,
                                std::uint32_t type_count)
    {
        if (count == 0)
        {
            return EStatus::Ok;
        }

        if (out == nullptr)
        {
            return EStatus::InvalidEntity;
        }

        const EntityIndex cap =
            impl_->config_.max_entities < 1 ? 0 : impl_->config_.max_entities - 1;

        if (count > cap || impl_->pool_.living_count() > cap - count)
        {
            return EStatus::CapacityExceeded;
        }

        std::vector<Entity> made;
        made.reserve(count);

        for (std::uint32_t i = 0; i < count; ++i)
        {
            const Entity entity = impl_->pool_.create();

            if (entity.is_null())
            {
                for (Entity doomed : made)
                {
                    static_cast<void>(impl_->pool_.destroy(doomed));
                }

                return EStatus::CapacityExceeded;
            }

            made.push_back(entity);
        }

        std::vector<ComponentTypeId> signature;

        if (type_count > 0 && types != nullptr)
        {
            signature.assign(types, types + type_count);
            std::sort(signature.begin(), signature.end());
        }

        const detail::ArchetypeId arch =
            impl_->store_.create_or_get(signature.empty() ? nullptr : signature.data(),
                                        signature.size());
        const std::vector<ComponentTypeId>& columns = impl_->store_.signature(arch);
        std::vector<const void*> values(columns.size(), nullptr);

        for (std::uint32_t i = 0; i < type_count; ++i)
        {
            const std::uint32_t column = impl_->store_.component_index(arch, types[i]);
            const std::uint32_t size = sizes != nullptr ? sizes[i] : 0;

            if (column != 0xffffffffu && column < values.size() && size != 0 && bytes != nullptr)
            {
                values[column] = bytes[i];
            }
        }

        auto rollback = [&](std::uint32_t placed_count)
        {
            for (std::uint32_t i = placed_count; i > 0; --i)
            {
                impl_->detach(made[i - 1]);
            }

            for (Entity entity : made)
            {
                static_cast<void>(impl_->pool_.destroy(entity));
            }
        };

        std::uint32_t placed = 0;

        while (placed < count)
        {
            const std::uint32_t space = impl_->store_.prepare_append_space(arch);

            if (space == 0)
            {
                rollback(placed);
                return EStatus::Internal;
            }

            const std::uint32_t n = space < count - placed ? space : count - placed;
            const std::uint32_t row =
                impl_->store_.append_repeated(arch,
                                              made.data() + placed,
                                              n,
                                              values.empty() ? nullptr : values.data());

            for (std::uint32_t i = 0; i < n; ++i)
            {
                impl_->locations_[made[placed + i].index] = Impl::Location{arch, row + i};
            }

            if (impl_->any_track())
            {
                for (ComponentTypeId type : signature)
                {
                    if (!impl_->tracks_added(type))
                    {
                        continue;
                    }

                    const std::uint32_t column = impl_->store_.component_index(arch, type);
                    impl_->store_.fill_mark_span(arch, row, n, column, detail::EColumnMark::Added);
                }
            }

            placed += n;
        }

        if (type_count > 0 && impl_->has_kind(EObserverKind::Added))
        {
            const bool immediate =
                !impl_->in_update_ && impl_->defer_observer_drain_ == 0 && !impl_->draining_;
            EStatus drained = EStatus::Ok;

            for (Entity entity : made)
            {
                const Impl::Location loc = impl_->locations_[entity.index];

                for (std::uint32_t i = 0; i < type_count; ++i)
                {
                    const void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, types[i]);
                    const void* src = bytes != nullptr ? bytes[i] : nullptr;
                    impl_->queue_event(EObserverKind::Added,
                                       entity,
                                       types[i],
                                       ptr != nullptr ? ptr : src);

                    if (immediate)
                    {
                        const EStatus step = drain_observers();

                        if (step != EStatus::Ok && drained == EStatus::Ok)
                        {
                            drained = step;
                        }
                    }
                }
            }

            if (drained != EStatus::Ok)
            {
                for (std::uint32_t i = 0; i < count; ++i)
                {
                    out[i] = made[i];
                }

                return drained;
            }
        }

        for (std::uint32_t i = 0; i < count; ++i)
        {
            out[i] = made[i];
        }

        return EStatus::Ok;
    }

    Entity World::clone(Entity source)
    {
        const auto report = [&](EStatus status, const char* name)
        {
            if (Impl::current_thread_frame() == nullptr)
            {
                note_status(status, name);
            }
        };

        if (foreign_running())
        {
            note_foreign_system();
            return kNullEntity;
        }

        if (source.is_null())
        {
            report(EStatus::InvalidEntity, "InvalidEntity");
            return kNullEntity;
        }

        const Entity visible = detail::is_pending(source) ? source : resolve_pending(source);

        if (!detail::is_pending(visible))
        {
            if (!impl_->pool_.alive(visible) || impl_->doomed(visible) ||
                visible.index >= impl_->locations_.size())
            {
                report(EStatus::InvalidEntity, "InvalidEntity");
                return kNullEntity;
            }

            const Impl::Location loc = impl_->locations_[visible.index];
            const std::vector<ComponentTypeId>& signature = impl_->store_.signature(loc.archetype);

            for (ComponentTypeId type : signature)
            {
                const void* key = impl_->components_.key_at(type);

                if (check_declared_access(key, true) != EStatus::Ok)
                {
                    return kNullEntity;
                }
            }

            if (impl_->relations_ != nullptr)
            {
                const std::uint16_t relations = impl_->relations_->type_count();

                for (std::uint16_t id = 0; id < relations; ++id)
                {
                    std::vector<Entity> targets;
                    impl_->relations_->each_from(id, visible, &targets, note_target);

                    if (targets.empty())
                    {
                        continue;
                    }

                    if (check_declared_access(impl_->relations_->key_at(id), true) != EStatus::Ok)
                    {
                        return kNullEntity;
                    }
                }
            }
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            const Entity pending = buf->clone_entity(*this, source);

            if (pending.is_null())
            {
                report(EStatus::CapacityExceeded, "CapacityExceeded");
            }

            return pending;
        }

        EStatus status = EStatus::Ok;
        const Entity cloned = clone_now(source, status);

        if (status != EStatus::Ok)
        {
            const char* name =
                status == EStatus::CapacityExceeded ? "CapacityExceeded" : "InvalidEntity";
            report(status, name);
        }

        return cloned;
    }

    Entity World::clone_now(Entity source, EStatus& status)
    {
        status = EStatus::Ok;
        source = resolve_pending(source);

        if (!impl_->pool_.alive(source) || impl_->doomed(source) ||
            source.index >= impl_->locations_.size())
        {
            status = EStatus::InvalidEntity;
            return kNullEntity;
        }

        if (Impl::SystemRecord* record = impl_->playback_record_)
        {
            const Impl::Location src = impl_->locations_[source.index];
            const std::vector<ComponentTypeId>& signature = impl_->store_.signature(src.archetype);
            auto allowed = [&](const void* key)
            {
                for (const void* write : record->write_keys)
                {
                    if (write == key)
                    {
                        return true;
                    }
                }

                return false;
            };
            auto reject = [&](const char* name)
            {
                status = EStatus::AccessConflict;

                if (record->access_status == EStatus::Ok)
                {
                    record->access_status = EStatus::AccessConflict;
                    const char* system_name = record->name != nullptr ? record->name : "system";
                    const char* component_name =
                        name != nullptr && name[0] != '\0' ? name : "component";
                    record->access_error = std::string(system_name) + " write " + component_name;
                }
            };

            for (ComponentTypeId type : signature)
            {
                const void* key = impl_->components_.key_at(type);

                if (!allowed(key))
                {
                    reject(impl_->components_.name_at(type));
                    return kNullEntity;
                }
            }

            if (impl_->relations_ != nullptr)
            {
                const std::uint16_t relations = impl_->relations_->type_count();

                for (std::uint16_t id = 0; id < relations; ++id)
                {
                    std::vector<Entity> targets;
                    impl_->relations_->each_from(id, source, &targets, note_target);

                    if (targets.empty())
                    {
                        continue;
                    }

                    if (!allowed(impl_->relations_->key_at(id)))
                    {
                        reject(impl_->relations_->name_at(id));
                        return kNullEntity;
                    }
                }
            }
        }

        if (impl_->arrays_ != nullptr)
        {
            const EStatus arrays = arrays_check_clone(source);

            if (arrays != EStatus::Ok)
            {
                status = arrays;
                return kNullEntity;
            }
        }

        const Entity created = impl_->pool_.create();

        if (created.is_null())
        {
            status = EStatus::CapacityExceeded;
            return kNullEntity;
        }

        const Impl::Location src = impl_->locations_[source.index];
        const std::uint32_t row = impl_->store_.insert(src.archetype, created);
        impl_->locations_[created.index] = Impl::Location{src.archetype, row};
        impl_->store_.copy_row(src.archetype, src.row, src.archetype, row);
        const std::vector<ComponentTypeId> signature = impl_->store_.signature(src.archetype);

        if (impl_->any_track())
        {
            for (ComponentTypeId type : signature)
            {
                if (!impl_->tracks_added(type))
                {
                    continue;
                }

                impl_->store_.set_mark(src.archetype, row, type, detail::EColumnMark::Added, true);
            }
        }

        const bool immediate =
            !impl_->in_update_ && impl_->defer_observer_drain_ == 0 && !impl_->draining_;
        EStatus drained = EStatus::Ok;

        for (ComponentTypeId type : signature)
        {
            const void* ptr = impl_->store_.component_ptr(src.archetype, row, type);
            impl_->queue_event(EObserverKind::Added, created, type, ptr);

            if (immediate)
            {
                const EStatus step = drain_observers();

                if (step != EStatus::Ok && drained == EStatus::Ok)
                {
                    drained = step;
                }
            }
        }

        if (impl_->relations_ != nullptr)
        {
            const std::uint16_t relations = impl_->relations_->type_count();

            for (std::uint16_t id = 0; id < relations; ++id)
            {
                std::vector<Entity> targets;
                impl_->relations_->each_from(id, source, &targets, note_target);

                for (Entity target : targets)
                {
                    const Entity original_target = target;

                    if (target == source)
                    {
                        target = created;
                    }

                    const EStatus linked =
                        clone_outgoing_relation(id, source, original_target, created, target);

                    if (linked != EStatus::Ok && status == EStatus::Ok)
                    {
                        status = linked;
                    }
                }
            }
        }

        if (impl_->arrays_ != nullptr)
        {
            const EStatus copied = arrays_copy_entity(source, created);

            if (copied != EStatus::Ok && status == EStatus::Ok)
            {
                status = copied;
            }
        }

        if (status == EStatus::Ok && drained != EStatus::Ok)
        {
            status = drained;
        }

        return created;
    }

    EStatus World::CommandSink::clone_entity(Entity source, Entity& out)
    {
        EStatus status = EStatus::Ok;
        out = world_->clone_now(source, status);
        return status;
    }

    EStatus World::CommandSink::create_n(std::uint32_t count,
                                         Entity* out,
                                         const ComponentTypeId* types,
                                         const void* const* bytes,
                                         const std::uint32_t* sizes,
                                         std::uint32_t type_count)
    {
        return world_->create_n_now(count, out, types, bytes, sizes, type_count);
    }

    EStatus World::reset()
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (impl_->in_update_ || impl_->query_depth_ > 0 || impl_->current_commands_ != nullptr ||
            impl_->draining_ || impl_->relation_draining_ || impl_->invoking_observer_ ||
            impl_->stripping_)
        {
            note_status(EStatus::AccessConflict, "reset");
            return EStatus::AccessConflict;
        }

        return reset_now();
    }

    EStatus World::reset_now()
    {
        impl_->pool_.reset();
        impl_->store_.clear_rows();
        std::fill(impl_->locations_.begin(), impl_->locations_.end(), Impl::Location{});

        for (Impl::SingletonSlot& slot : impl_->singletons_)
        {
            slot.present = false;
        }

        if (impl_->relations_ != nullptr)
        {
            reset_relation_pairs();
        }

        if (impl_->messages_ != nullptr)
        {
            impl_->messages_->clear_all();
        }

        if (impl_->prefabs_ != nullptr)
        {
            impl_->prefabs_->release_all();
        }

        if (impl_->arrays_ != nullptr)
        {
            arrays_reset();
        }

        if (impl_->extras() != nullptr)
        {
            extras_free();
        }

        impl_->frame_ = 0;
        impl_->events_.clear();
        impl_->event_data_.clear();
        impl_->modified_.clear();
        impl_->pending_destroy_.clear();
        impl_->destroy_batch_.clear();
        impl_->pending_realized_.clear();
        impl_->iteration_commands_.clear();
        impl_->commands_.clear();
        impl_->observer_commands_.clear();
        impl_->relation_queue_.clear();
        impl_->relation_overflow_ = false;
        impl_->relation_fired_ = 0;
        impl_->current_commands_ = nullptr;
        impl_->query_depth_ = 0;
        impl_->last_status_ = EStatus::Ok;
        impl_->last_error_.clear();

        for (Impl::SystemRecord& record : impl_->systems_)
        {
            record.commands.clear();
            record.modified.clear();
            record.pending_removes.clear();
            record.pending_enables.clear();
            record.pending_track_changed.clear();
            record.pending_track_added.clear();
            record.access_status = EStatus::Ok;
            record.access_error.clear();
        }

        return EStatus::Ok;
    }
} // namespace ecs
