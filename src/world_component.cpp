#include "world_impl.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace
{
    constexpr std::uint32_t kSpanStack = 8;

    [[nodiscard]] bool span_can_drain(bool in_update, std::uint32_t defer, bool draining)
    {
        return !in_update && defer == 0 && !draining;
    }

    struct SortedIds
    {
        static constexpr std::size_t kCap = 16;
        ecs::ComponentTypeId stack[kCap]{};
        std::vector<ecs::ComponentTypeId> heap;
        ecs::ComponentTypeId* ids = stack;
        std::size_t count = 0;

        void copy_from(const std::vector<ecs::ComponentTypeId>& src)
        {
            count = src.size();

            if (count > kCap)
            {
                heap.assign(src.begin(), src.end());
                ids = heap.data();
                return;
            }

            for (std::size_t i = 0; i < count; ++i)
            {
                stack[i] = src[i];
            }

            ids = stack;
        }

        void insert(ecs::ComponentTypeId id)
        {
            std::size_t at = 0;

            while (at < count && ids[at] < id)
            {
                ++at;
            }

            if (at < count && ids[at] == id)
            {
                return;
            }

            if (heap.empty() && count + 1 > kCap)
            {
                heap.assign(ids, ids + count);
                ids = heap.data();
            }

            if (!heap.empty())
            {
                heap.insert(heap.begin() + static_cast<std::ptrdiff_t>(at), id);
                ids = heap.data();
                ++count;
                return;
            }

            for (std::size_t i = count; i > at; --i)
            {
                stack[i] = stack[i - 1];
            }

            stack[at] = id;
            ++count;
        }

        void erase(ecs::ComponentTypeId id)
        {
            std::size_t at = 0;

            while (at < count && ids[at] != id)
            {
                ++at;
            }

            if (at == count)
            {
                return;
            }

            if (!heap.empty())
            {
                heap.erase(heap.begin() + static_cast<std::ptrdiff_t>(at));
                ids = heap.data();
                --count;
                return;
            }

            for (std::size_t i = at + 1; i < count; ++i)
            {
                stack[i - 1] = stack[i];
            }

            --count;
        }
    };

    struct ByteBuf
    {
        static constexpr std::size_t kCap = 256;
        std::byte stack[kCap]{};
        std::vector<std::byte> heap;
        std::byte* data = stack;
        std::size_t size = 0;

        void append(const void* src, std::uint32_t n)
        {
            if (n == 0 || src == nullptr)
            {
                return;
            }

            if (heap.empty() && size + n > kCap)
            {
                heap.assign(data, data + size);
                data = heap.data();
            }

            if (!heap.empty())
            {
                const auto* raw = static_cast<const std::byte*>(src);
                heap.insert(heap.end(), raw, raw + n);
                data = heap.data();
                size = heap.size();
                return;
            }

            std::memcpy(stack + size, src, n);
            size += n;
        }
    };
} // namespace

namespace ecs
{
    EStatus World::add_impl(Entity entity,
                            const void* const* type_keys,
                            const void* const* bytes,
                            const std::uint32_t* sizes,
                            std::uint32_t count)
    {
        if (type_keys == nullptr || count == 0)
        {
            return EStatus::InvalidComponent;
        }

        if (count == 1)
        {
            const void* type_key = type_keys[0];
            const void* one = bytes != nullptr ? bytes[0] : nullptr;
            const std::uint32_t size = sizes != nullptr ? sizes[0] : 0;

            if (foreign_running())
            {
                note_foreign_system();
                return EStatus::AccessConflict;
            }

            if (check_declared_access(type_key, true) != EStatus::Ok)
            {
                return EStatus::AccessConflict;
            }

            if (Commands* buf = impl_->active_commands(impl_->current_commands_))
            {
                return context_add(buf, entity, type_key, one, size);
            }

            entity = resolve_pending(entity);

            if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
            {
                return EStatus::InvalidEntity;
            }

            ComponentTypeId id = 0;
            EStatus status = EStatus::Ok;

            if (!impl_->resolve_regular(type_key, id, status))
            {
                return status;
            }

            const EStatus applied = impl_->any_track() ? apply_add_tracked(entity, id, one, size)
                                                       : apply_add_untracked(entity, id, one, size);

            if (applied == EStatus::Ok && !impl_->in_update_ && impl_->defer_observer_drain_ == 0 &&
                !impl_->draining_)
            {
                const EStatus drained = drain_observers();
                return drained != EStatus::Ok ? drained : applied;
            }

            return applied;
        }

        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        for (std::uint32_t i = 0; i < count; ++i)
        {
            if (check_declared_access(type_keys[i], true) != EStatus::Ok)
            {
                return EStatus::AccessConflict;
            }
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            return context_add_span(buf, entity, type_keys, bytes, sizes, count);
        }

        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            return EStatus::InvalidEntity;
        }

        ComponentTypeId id_stack[kSpanStack];
        const void* byte_stack[kSpanStack];
        std::uint32_t size_stack[kSpanStack];
        std::vector<ComponentTypeId> id_heap;
        std::vector<const void*> byte_heap;
        std::vector<std::uint32_t> size_heap;
        ComponentTypeId* ids = id_stack;
        const void** out_bytes = byte_stack;
        std::uint32_t* out_sizes = size_stack;

        if (count > kSpanStack)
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
        const detail::ArchetypeId src = impl_->locations_[entity.index].archetype;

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

            bool present = impl_->store_.has_type(src, id);

            if (!present)
            {
                for (std::uint32_t k = 0; k < kept; ++k)
                {
                    if (ids[k] == id)
                    {
                        present = true;
                        break;
                    }
                }
            }

            if (present)
            {
                if (first == EStatus::Ok)
                {
                    first = EStatus::AlreadyExists;
                }

                continue;
            }

            ids[kept] = id;
            out_bytes[kept] = bytes != nullptr ? bytes[i] : nullptr;
            out_sizes[kept] = sizes != nullptr ? sizes[i] : 0;
            ++kept;
        }

        if (kept == 0)
        {
            return first == EStatus::Ok ? EStatus::InvalidComponent : first;
        }

        const EStatus applied = apply_add_span(entity, ids, out_bytes, out_sizes, kept);

        if (applied == EStatus::Internal || applied == EStatus::InvalidEntity)
        {
            return applied;
        }

        if (first != EStatus::Ok)
        {
            return first;
        }

        return applied;
    }

    void World::Impl::move_to_tracked(Entity entity, detail::ArchetypeId dst)
    {
        Location& loc = locations_[entity.index];
        const detail::ArchetypeId src = loc.archetype;
        const std::uint32_t src_row = loc.row;
        const std::uint32_t chunks_before = store_.chunk_count(dst);
        const std::uint32_t dst_row = store_.insert(dst, entity);

        if (store_.chunk_count(dst) != chunks_before)
        {
            store_.note_chunk_added(dst);
        }

        store_.copy_row(src, src_row, dst, dst_row);
        store_.copy_row_marks(src, src_row, dst, dst_row);
        const Entity moved = store_.erase_swap_tracked(src, src_row);
        apply_swap(moved, src, src_row);
        loc.archetype = dst;
        loc.row = dst_row;
    }

    void World::Impl::detach_tracked(Entity entity)
    {
        Location& loc = locations_[entity.index];
        const Entity moved = store_.erase_swap_tracked(loc.archetype, loc.row);
        apply_swap(moved, loc.archetype, loc.row);
        loc = Location{};
    }

    EStatus World::apply_add_tracked(Entity entity,
                                     ComponentTypeId type,
                                     const void* bytes,
                                     std::uint32_t size)
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            return EStatus::InvalidEntity;
        }

        EStatus status = EStatus::Ok;

        if (!impl_->validate_regular_id(type, status))
        {
            return status;
        }

        if (impl_->stripping_ && impl_->is_one_frame(type))
        {
            return EStatus::Internal;
        }

        Impl::Location& loc = impl_->locations_[entity.index];

        if (impl_->store_.has_type(loc.archetype, type))
        {
            return EStatus::AlreadyExists;
        }

        const detail::ArchetypeId dst = impl_->store_.edge_add(loc.archetype, type);
        impl_->move_to_tracked(entity, dst);

        if (impl_->tracks_added(type))
        {
            impl_->store_.set_mark(loc.archetype, loc.row, type, detail::EColumnMark::Added, true);
        }

        void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, type);

        if (ptr != nullptr && bytes != nullptr && size != 0)
        {
            std::memcpy(ptr, bytes, size);
        }

        impl_->queue_event(EObserverKind::Added, entity, type, ptr != nullptr ? ptr : bytes);
        return EStatus::Ok;
    }

    EStatus World::apply_add_untracked(Entity entity,
                                       ComponentTypeId type,
                                       const void* bytes,
                                       std::uint32_t size)
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            return EStatus::InvalidEntity;
        }

        EStatus status = EStatus::Ok;

        if (!impl_->validate_regular_id(type, status))
        {
            return status;
        }

        if (impl_->stripping_ && impl_->is_one_frame(type))
        {
            return EStatus::Internal;
        }

        Impl::Location& loc = impl_->locations_[entity.index];

        if (impl_->store_.has_type(loc.archetype, type))
        {
            return EStatus::AlreadyExists;
        }

        const detail::ArchetypeId dst = impl_->store_.edge_add(loc.archetype, type);
        impl_->move_to(entity, dst);

        void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, type);

        if (ptr != nullptr && bytes != nullptr && size != 0)
        {
            std::memcpy(ptr, bytes, size);
        }

        impl_->queue_event(EObserverKind::Added, entity, type, ptr != nullptr ? ptr : bytes);
        return EStatus::Ok;
    }

    EStatus World::apply_add(Entity entity,
                             ComponentTypeId type,
                             const void* bytes,
                             std::uint32_t size)
    {
        if (impl_->any_track())
        {
            return apply_add_tracked(entity, type, bytes, size);
        }

        return apply_add_untracked(entity, type, bytes, size);
    }

    EStatus World::apply_add_span(Entity entity,
                                  const ComponentTypeId* types,
                                  const void* const* bytes,
                                  const std::uint32_t* sizes,
                                  std::uint32_t count)
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity) ||
            entity.index >= impl_->locations_.size())
        {
            return EStatus::InvalidEntity;
        }

        if (types == nullptr || count == 0)
        {
            return EStatus::InvalidComponent;
        }

        std::uint32_t index_stack[kSpanStack];
        std::vector<std::uint32_t> index_heap;
        std::uint32_t* indexes = index_stack;

        if (count > kSpanStack)
        {
            index_heap.resize(count);
            indexes = index_heap.data();
        }

        Impl::Location& loc = impl_->locations_[entity.index];
        const detail::ArchetypeId src = loc.archetype;
        EStatus first = EStatus::Ok;
        std::uint32_t accepted = 0;

        for (std::uint32_t i = 0; i < count; ++i)
        {
            EStatus status = EStatus::Ok;

            if (!impl_->validate_regular_id(types[i], status))
            {
                if (first == EStatus::Ok)
                {
                    first = status;
                }

                continue;
            }

            if (impl_->stripping_ && impl_->is_one_frame(types[i]))
            {
                if (first == EStatus::Ok)
                {
                    first = EStatus::Internal;
                }

                continue;
            }

            if (impl_->store_.has_type(src, types[i]))
            {
                if (first == EStatus::Ok)
                {
                    first = EStatus::AlreadyExists;
                }

                continue;
            }

            bool duplicate = false;

            for (std::uint32_t k = 0; k < accepted; ++k)
            {
                if (types[indexes[k]] == types[i])
                {
                    duplicate = true;
                    break;
                }
            }

            if (duplicate)
            {
                if (first == EStatus::Ok)
                {
                    first = EStatus::AlreadyExists;
                }

                continue;
            }

            indexes[accepted] = i;
            ++accepted;
        }

        if (accepted == 0)
        {
            return first == EStatus::Ok ? EStatus::InvalidComponent : first;
        }

        detail::ArchetypeId dst = src;

        if (accepted == 1)
        {
            dst = impl_->store_.edge_add(src, types[indexes[0]]);
        }
        else
        {
            SortedIds next;
            next.copy_from(impl_->store_.signature(src));

            for (std::uint32_t n = 0; n < accepted; ++n)
            {
                next.insert(types[indexes[n]]);
            }

            const ComponentTypeId* sig = next.count == 0 ? nullptr : next.ids;
            dst = impl_->store_.create_or_get(sig, next.count);
        }

        if (impl_->any_track())
        {
            impl_->move_to_tracked(entity, dst);
        }
        else
        {
            impl_->move_to(entity, dst);
        }

        for (std::uint32_t n = 0; n < accepted; ++n)
        {
            const std::uint32_t slot = indexes[n];
            const ComponentTypeId id = types[slot];
            const std::uint32_t size = sizes != nullptr ? sizes[slot] : 0;
            const void* src_bytes = bytes != nullptr ? bytes[slot] : nullptr;

            if (impl_->tracks_added(id))
            {
                impl_->store_.set_mark(loc.archetype,
                                       loc.row,
                                       id,
                                       detail::EColumnMark::Added,
                                       true);
            }

            void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, id);

            if (ptr != nullptr && src_bytes != nullptr && size != 0)
            {
                std::memcpy(ptr, src_bytes, size);
            }
        }

        const bool immediate =
            span_can_drain(impl_->in_update_, impl_->defer_observer_drain_, impl_->draining_);
        EStatus drain_status = EStatus::Ok;

        for (std::uint32_t n = 0; n < accepted; ++n)
        {
            const std::uint32_t slot = indexes[n];
            const ComponentTypeId id = types[slot];
            const void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, id);
            const void* src_bytes = bytes != nullptr ? bytes[slot] : nullptr;
            impl_->queue_event(EObserverKind::Added, entity, id, ptr != nullptr ? ptr : src_bytes);

            if (immediate)
            {
                const EStatus drained = drain_observers();

                if (drained != EStatus::Ok && drain_status == EStatus::Ok)
                {
                    drain_status = drained;
                }
            }
        }

        if (drain_status != EStatus::Ok)
        {
            return drain_status;
        }

        return first;
    }

    EStatus World::set_impl(Entity entity,
                            const void* type_key,
                            const void* bytes,
                            std::uint32_t size)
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

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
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

            if (impl_->pool_.alive(entity) && !impl_->doomed(entity))
            {
                const Impl::Location& loc = impl_->locations_[entity.index];

                if (impl_->store_.has_type(loc.archetype, id))
                {
                    void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, id);

                    if (ptr != nullptr && bytes != nullptr && size != 0)
                    {
                        std::memcpy(ptr, bytes, size);
                    }

                    mark_modified(entity, id);
                    return EStatus::Ok;
                }
            }

            return context_add(buf, entity, type_key, bytes, size);
        }

        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            return EStatus::InvalidEntity;
        }

        ComponentTypeId id = 0;
        EStatus status = EStatus::Ok;

        if (!impl_->resolve_regular(type_key, id, status))
        {
            return status;
        }

        Impl::Location& loc = impl_->locations_[entity.index];

        if (!impl_->store_.has_type(loc.archetype, id))
        {
            const void* keys[] = {type_key};
            const void* stored[] = {bytes};
            const std::uint32_t size_one[] = {size};
            return add_impl(entity, keys, stored, size_one, 1);
        }

        void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, id);

        if (ptr != nullptr && bytes != nullptr && size != 0)
        {
            std::memcpy(ptr, bytes, size);
        }

        mark_modified(entity, id);

        if (!impl_->in_update_ && impl_->defer_observer_drain_ == 0 && !impl_->draining_)
        {
            const EStatus d = drain_observers();
            return d != EStatus::Ok ? d : EStatus::Ok;
        }

        return EStatus::Ok;
    }

    EStatus World::remove_impl(Entity entity, const void* const* type_keys, std::uint32_t count)
    {
        if (type_keys == nullptr || count == 0)
        {
            return EStatus::InvalidComponent;
        }

        if (count == 1)
        {
            const void* type_key = type_keys[0];

            if (foreign_running())
            {
                note_foreign_system();
                return EStatus::AccessConflict;
            }

            if (check_declared_access(type_key, true) != EStatus::Ok)
            {
                return EStatus::AccessConflict;
            }

            if (Commands* buf = impl_->active_commands(impl_->current_commands_))
            {
                return context_remove(buf, entity, type_key);
            }

            entity = resolve_pending(entity);

            if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
            {
                return EStatus::InvalidEntity;
            }

            ComponentTypeId id = 0;
            EStatus status = EStatus::Ok;

            if (!impl_->resolve_regular(type_key, id, status))
            {
                return status;
            }

            const EStatus applied = impl_->any_track() ? apply_remove_tracked(entity, id)
                                                       : apply_remove_untracked(entity, id);

            if (applied == EStatus::Ok && !impl_->in_update_ && impl_->defer_observer_drain_ == 0 &&
                !impl_->draining_)
            {
                const EStatus drained = drain_observers();
                return drained != EStatus::Ok ? drained : applied;
            }

            return applied;
        }

        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        for (std::uint32_t i = 0; i < count; ++i)
        {
            if (check_declared_access(type_keys[i], true) != EStatus::Ok)
            {
                return EStatus::AccessConflict;
            }
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            return context_remove_span(buf, entity, type_keys, count);
        }

        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            return EStatus::InvalidEntity;
        }

        ComponentTypeId id_stack[kSpanStack];
        std::vector<ComponentTypeId> id_heap;
        ComponentTypeId* ids = id_stack;

        if (count > kSpanStack)
        {
            id_heap.resize(count);
            ids = id_heap.data();
        }

        EStatus first = EStatus::Ok;
        std::uint32_t kept = 0;
        const detail::ArchetypeId src = impl_->locations_[entity.index].archetype;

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

            bool absent = !impl_->store_.has_type(src, id);

            if (!absent)
            {
                for (std::uint32_t k = 0; k < kept; ++k)
                {
                    if (ids[k] == id)
                    {
                        absent = true;
                        break;
                    }
                }
            }

            if (absent)
            {
                if (first == EStatus::Ok)
                {
                    first = EStatus::NotFound;
                }

                continue;
            }

            ids[kept] = id;
            ++kept;
        }

        if (kept == 0)
        {
            return first == EStatus::Ok ? EStatus::InvalidComponent : first;
        }

        const EStatus applied = apply_remove_span(entity, ids, kept);

        if (applied == EStatus::Internal || applied == EStatus::InvalidEntity)
        {
            return applied;
        }

        if (first != EStatus::Ok)
        {
            return first;
        }

        return applied;
    }

    EStatus World::apply_remove_tracked(Entity entity, ComponentTypeId type)
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            return EStatus::InvalidEntity;
        }

        EStatus status = EStatus::Ok;

        if (!impl_->validate_regular_id(type, status))
        {
            return status;
        }

        Impl::Location& loc = impl_->locations_[entity.index];

        if (!impl_->store_.has_type(loc.archetype, type))
        {
            return EStatus::NotFound;
        }

        const void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, type);
        impl_->queue_event(EObserverKind::Removed, entity, type, ptr);
        const detail::ArchetypeId dst = impl_->store_.edge_remove(loc.archetype, type);
        impl_->move_to_tracked(entity, dst);
        return EStatus::Ok;
    }

    EStatus World::apply_remove_untracked(Entity entity, ComponentTypeId type)
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity))
        {
            return EStatus::InvalidEntity;
        }

        EStatus status = EStatus::Ok;

        if (!impl_->validate_regular_id(type, status))
        {
            return status;
        }

        Impl::Location& loc = impl_->locations_[entity.index];

        if (!impl_->store_.has_type(loc.archetype, type))
        {
            return EStatus::NotFound;
        }

        const void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, type);
        impl_->queue_event(EObserverKind::Removed, entity, type, ptr);
        const detail::ArchetypeId dst = impl_->store_.edge_remove(loc.archetype, type);
        impl_->move_to(entity, dst);
        return EStatus::Ok;
    }

    EStatus World::apply_remove(Entity entity, ComponentTypeId type)
    {
        if (impl_->any_track())
        {
            return apply_remove_tracked(entity, type);
        }

        return apply_remove_untracked(entity, type);
    }

    EStatus World::apply_remove_span(Entity entity,
                                     const ComponentTypeId* types,
                                     std::uint32_t count)
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity) || impl_->doomed(entity) ||
            entity.index >= impl_->locations_.size())
        {
            return EStatus::InvalidEntity;
        }

        if (types == nullptr || count == 0)
        {
            return EStatus::InvalidComponent;
        }

        std::uint32_t index_stack[kSpanStack];
        std::vector<std::uint32_t> index_heap;
        std::uint32_t* indexes = index_stack;

        if (count > kSpanStack)
        {
            index_heap.resize(count);
            indexes = index_heap.data();
        }

        Impl::Location& loc = impl_->locations_[entity.index];
        const detail::ArchetypeId src = loc.archetype;
        const std::uint32_t src_row = loc.row;
        EStatus first = EStatus::Ok;
        std::uint32_t accepted = 0;

        for (std::uint32_t i = 0; i < count; ++i)
        {
            EStatus status = EStatus::Ok;

            if (!impl_->validate_regular_id(types[i], status))
            {
                if (first == EStatus::Ok)
                {
                    first = status;
                }

                continue;
            }

            if (!impl_->store_.has_type(src, types[i]))
            {
                if (first == EStatus::Ok)
                {
                    first = EStatus::NotFound;
                }

                continue;
            }

            bool duplicate = false;

            for (std::uint32_t k = 0; k < accepted; ++k)
            {
                if (types[indexes[k]] == types[i])
                {
                    duplicate = true;
                    break;
                }
            }

            if (duplicate)
            {
                if (first == EStatus::Ok)
                {
                    first = EStatus::NotFound;
                }

                continue;
            }

            indexes[accepted] = i;
            ++accepted;
        }

        if (accepted == 0)
        {
            return first == EStatus::Ok ? EStatus::NotFound : first;
        }

        if (accepted == 1)
        {
            const ComponentTypeId id = types[indexes[0]];
            const void* ptr = impl_->store_.component_ptr(src, src_row, id);
            impl_->queue_event(EObserverKind::Removed, entity, id, ptr);
            const detail::ArchetypeId dst = impl_->store_.edge_remove(src, id);

            if (impl_->any_track())
            {
                impl_->move_to_tracked(entity, dst);
            }
            else
            {
                impl_->move_to(entity, dst);
            }

            if (span_can_drain(impl_->in_update_, impl_->defer_observer_drain_, impl_->draining_))
            {
                const EStatus drained = drain_observers();

                if (drained != EStatus::Ok)
                {
                    return drained;
                }
            }

            return first;
        }

        struct Saved
        {
            ComponentTypeId id = 0;
            std::uint32_t size = 0;
            std::uint32_t offset = 0;
        };

        Saved saved_stack[kSpanStack];
        std::vector<Saved> saved_heap;
        Saved* saved = saved_stack;
        ByteBuf blob;

        if (accepted > kSpanStack)
        {
            saved_heap.resize(accepted);
            saved = saved_heap.data();
        }

        for (std::uint32_t n = 0; n < accepted; ++n)
        {
            const ComponentTypeId id = types[indexes[n]];
            const auto info = impl_->components_.type_at(id);
            const void* ptr = impl_->store_.component_ptr(src, src_row, id);
            Saved item;
            item.id = id;
            item.size = info.size;
            item.offset = static_cast<std::uint32_t>(blob.size);
            saved[n] = item;

            if (info.size > 0 && ptr != nullptr)
            {
                blob.append(ptr, info.size);
            }
        }

        detail::ArchetypeId dst = src;

        if (accepted == 1)
        {
            dst = impl_->store_.edge_remove(src, saved[0].id);
        }
        else
        {
            SortedIds next;
            next.copy_from(impl_->store_.signature(src));

            for (std::uint32_t n = 0; n < accepted; ++n)
            {
                next.erase(saved[n].id);
            }

            const ComponentTypeId* sig = next.count == 0 ? nullptr : next.ids;
            dst = impl_->store_.create_or_get(sig, next.count);
        }

        if (impl_->any_track())
        {
            impl_->move_to_tracked(entity, dst);
        }
        else
        {
            impl_->move_to(entity, dst);
        }

        const bool immediate =
            span_can_drain(impl_->in_update_, impl_->defer_observer_drain_, impl_->draining_);
        EStatus drain_status = EStatus::Ok;

        for (std::uint32_t n = 0; n < accepted; ++n)
        {
            const void* ptr = nullptr;

            if (saved[n].size > 0 &&
                static_cast<std::size_t>(saved[n].offset) + saved[n].size <= blob.size)
            {
                ptr = blob.data + saved[n].offset;
            }

            impl_->queue_event(EObserverKind::Removed, entity, saved[n].id, ptr);

            if (immediate)
            {
                const EStatus drained = drain_observers();

                if (drained != EStatus::Ok && drain_status == EStatus::Ok)
                {
                    drain_status = drained;
                }
            }
        }

        if (drain_status != EStatus::Ok)
        {
            return drain_status;
        }

        return first;
    }

    bool World::has_impl(Entity entity, const void* type_key) const
    {
        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity))
        {
            return false;
        }

        ComponentTypeId id = 0;
        EStatus status = EStatus::Ok;

        if (!impl_->resolve_regular(type_key, id, status))
        {
            return false;
        }

        const Impl::Location& loc = impl_->locations_[entity.index];
        return impl_->store_.has_type(loc.archetype, id);
    }

    const void* World::get_impl(Entity entity, const void* type_key) const
    {
        if (check_declared_access(type_key, false) != EStatus::Ok)
        {
            return nullptr;
        }

        entity = resolve_pending(entity);

        if (!impl_->pool_.alive(entity))
        {
            return nullptr;
        }

        ComponentTypeId id = 0;
        EStatus status = EStatus::Ok;

        if (!impl_->resolve_regular(type_key, id, status))
        {
            return nullptr;
        }

        const Impl::Location& loc = impl_->locations_[entity.index];
        return impl_->store_.component_ptr(loc.archetype, loc.row, id);
    }

    void* World::get_mut_impl(Entity entity, const void* type_key)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return nullptr;
        }

        if (check_declared_access(type_key, true) != EStatus::Ok)
        {
            return nullptr;
        }

        void* ptr = const_cast<void*>(get_impl(entity, type_key));

        if (ptr == nullptr)
        {
            return nullptr;
        }

        ComponentTypeId id = 0;
        EStatus status = EStatus::Ok;

        if (impl_->resolve_regular(type_key, id, status))
        {
            mark_modified(resolve_pending(entity), id);
        }

        return ptr;
    }

    EStatus World::set_singleton_impl(const void* type_key, const void* bytes, std::uint32_t size)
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

        ComponentTypeId id = 0;
        EStatus status = EStatus::Ok;

        if (!impl_->resolve_singleton(type_key, id, status))
        {
            return status;
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            if (impl_->stripping_ && impl_->is_one_frame(id) &&
                (id >= impl_->singletons_.size() || !impl_->singletons_[id].present))
            {
                return EStatus::Internal;
            }

            buf->set_singleton(id, bytes, size);
            buf->note_pending_fields(0, entity_offsets_for(type_key));
            return EStatus::Ok;
        }

        const EStatus s = apply_set_singleton(id, bytes, size);

        if (s == EStatus::Ok && !impl_->in_update_ && impl_->defer_observer_drain_ == 0 &&
            !impl_->draining_)
        {
            const EStatus d = drain_observers();
            return d != EStatus::Ok ? d : s;
        }

        return s;
    }

    EStatus World::apply_set_singleton(ComponentTypeId type, const void* bytes, std::uint32_t size)
    {
        EStatus status = EStatus::Ok;

        if (!impl_->validate_singleton_id(type, status))
        {
            return status;
        }

        if (type >= impl_->singletons_.size())
        {
            return EStatus::Internal;
        }

        if (impl_->stripping_ && impl_->is_one_frame(type) && !impl_->singletons_[type].present)
        {
            return EStatus::Internal;
        }

        Impl::SingletonSlot& slot = impl_->singletons_[type];
        const bool added = !slot.present;

        if (bytes != nullptr && size != 0 && slot.data != nullptr)
        {
            std::memcpy(slot.data.get(), bytes, size);
        }

        slot.present = true;
        const void* ptr = slot.data != nullptr ? slot.data.get() : bytes;

        if (added)
        {
            impl_->queue_event(EObserverKind::Added, kNullEntity, type, ptr);
        }
        else
        {
            mark_modified(kNullEntity, type);
        }

        return EStatus::Ok;
    }

    EStatus World::remove_singleton_impl(const void* type_key)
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

        ComponentTypeId id = 0;
        EStatus status = EStatus::Ok;

        if (!impl_->resolve_singleton(type_key, id, status))
        {
            return status;
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            buf->remove_singleton(id);
            return EStatus::Ok;
        }

        const EStatus s = apply_remove_singleton(id);

        if (s == EStatus::Ok && !impl_->in_update_ && impl_->defer_observer_drain_ == 0 &&
            !impl_->draining_)
        {
            const EStatus d = drain_observers();
            return d != EStatus::Ok ? d : s;
        }

        return s;
    }

    EStatus World::apply_remove_singleton(ComponentTypeId type)
    {
        EStatus status = EStatus::Ok;

        if (!impl_->validate_singleton_id(type, status))
        {
            return status;
        }

        if (type >= impl_->singletons_.size())
        {
            return EStatus::Internal;
        }

        Impl::SingletonSlot& slot = impl_->singletons_[type];

        if (!slot.present)
        {
            return EStatus::NotFound;
        }

        const void* ptr = slot.data != nullptr ? slot.data.get() : nullptr;
        impl_->queue_event(EObserverKind::Removed, kNullEntity, type, ptr);
        slot.present = false;
        return EStatus::Ok;
    }

    bool World::has_singleton_impl(const void* type_key) const
    {
        ComponentTypeId id = 0;
        EStatus status = EStatus::Ok;

        if (!impl_->resolve_singleton(type_key, id, status))
        {
            return false;
        }

        if (id >= impl_->singletons_.size())
        {
            return false;
        }

        return impl_->singletons_[id].present;
    }

    const void* World::singleton_impl(const void* type_key) const
    {
        if (check_declared_access(type_key, false) != EStatus::Ok)
        {
            return nullptr;
        }

        ComponentTypeId id = 0;
        EStatus status = EStatus::Ok;

        if (!impl_->resolve_singleton(type_key, id, status))
        {
            return nullptr;
        }

        if (id >= impl_->singletons_.size())
        {
            return nullptr;
        }

        const Impl::SingletonSlot& slot = impl_->singletons_[id];

        if (!slot.present)
        {
            return nullptr;
        }

        if (slot.size == 0)
        {
            return detail::empty_component_sentinel();
        }

        return slot.data.get();
    }

    void* World::singleton_mut_impl(const void* type_key)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return nullptr;
        }

        if (check_declared_access(type_key, true) != EStatus::Ok)
        {
            return nullptr;
        }

        void* ptr = const_cast<void*>(singleton_impl(type_key));

        if (ptr == nullptr)
        {
            return nullptr;
        }

        ComponentTypeId id = 0;
        EStatus status = EStatus::Ok;

        if (impl_->resolve_singleton(type_key, id, status))
        {
            mark_modified(kNullEntity, id);
        }

        return ptr;
    }

    EStatus World::Impl::transfer_component_rows(detail::ArchetypeId src,
                                                 detail::ArchetypeId dst,
                                                 ComponentTypeId removed)
    {
        const std::vector<ComponentTypeId> signature = store_.signature(src);
        std::vector<std::uint32_t> src_indices;
        std::vector<std::uint32_t> dst_indices;
        std::vector<std::uint32_t> sizes;
        src_indices.reserve(signature.size());
        dst_indices.reserve(signature.size());
        sizes.reserve(signature.size());

        for (ComponentTypeId id : signature)
        {
            if (id == removed)
            {
                continue;
            }

            const std::uint32_t src_index = store_.component_index(src, id);
            const std::uint32_t dst_index = store_.component_index(dst, id);

            if (src_index == 0xffffffffu || dst_index == 0xffffffffu)
            {
                continue;
            }

            src_indices.push_back(src_index);
            dst_indices.push_back(dst_index);
            sizes.push_back(store_.component_size(src, src_index));
        }

        std::vector<const void*> bases(src_indices.size());
        const std::uint32_t nchunks = store_.chunk_count(src);

        for (std::uint32_t chunk = 0; chunk < nchunks; ++chunk)
        {
            for (;;)
            {
                std::uint32_t rows = 0;
                const Entity* entities = store_.chunk_entities(src, chunk, rows);

                if (entities == nullptr || rows == 0)
                {
                    break;
                }

                const std::uint32_t space = store_.prepare_append_space(dst);

                if (space == 0)
                {
                    return EStatus::Internal;
                }

                std::uint32_t n = rows;

                if (n > space)
                {
                    n = space;
                }

                const std::uint32_t begin = rows - n;

                for (std::size_t i = 0; i < src_indices.size(); ++i)
                {
                    void* column = store_.chunk_column(src, chunk, src_indices[i]);

                    if (column == nullptr || sizes[i] == 0)
                    {
                        bases[i] = nullptr;
                        continue;
                    }

                    bases[i] = static_cast<const std::byte*>(column) +
                               static_cast<std::size_t>(begin) * sizes[i];
                }

                const std::uint32_t row0 =
                    store_.append_copied(dst,
                                         entities + begin,
                                         n,
                                         dst_indices.empty() ? nullptr : dst_indices.data(),
                                         bases.empty() ? nullptr : bases.data(),
                                         sizes.empty() ? nullptr : sizes.data(),
                                         dst_indices.size());

                if (store_.marks_present())
                {
                    for (std::size_t column = 0; column < src_indices.size(); ++column)
                    {
                        store_.copy_mark_range(src,
                                               chunk,
                                               src_indices[column],
                                               begin,
                                               n,
                                               dst,
                                               row0,
                                               dst_indices[column],
                                               detail::EColumnMark::Changed);
                        store_.copy_mark_range(src,
                                               chunk,
                                               src_indices[column],
                                               begin,
                                               n,
                                               dst,
                                               row0,
                                               dst_indices[column],
                                               detail::EColumnMark::Added);
                    }
                }

                for (std::uint32_t i = 0; i < n; ++i)
                {
                    const Entity entity = entities[begin + i];

                    if (entity.index == 0 || entity.index >= locations_.size())
                    {
                        return EStatus::InvalidEntity;
                    }

                    locations_[entity.index].archetype = dst;
                    locations_[entity.index].row = row0 + i;
                }

                if (store_.any_disabled())
                {
                    store_.copy_enabled_rows(src,
                                             chunk * store_.chunk_capacity(src) + begin,
                                             dst,
                                             row0,
                                             n);
                }

                store_.discard_suffix(src, chunk, n);
            }
        }

        store_.trim_empty_chunks(src);
        return EStatus::Ok;
    }

    EStatus World::bulk_remove_type(ComponentTypeId type)
    {
        std::vector<detail::ArchetypeId> sources;
        const std::size_t narch = impl_->store_.archetype_count();
        sources.reserve(narch);

        for (std::size_t arch = 0; arch < narch; ++arch)
        {
            const auto id = static_cast<detail::ArchetypeId>(arch);

            if (impl_->store_.has_type(id, type))
            {
                sources.push_back(id);
            }
        }

        const bool record = impl_->has_kind(EObserverKind::Removed);

        for (detail::ArchetypeId src : sources)
        {
            if (impl_->store_.entity_count(src) == 0)
            {
                continue;
            }

            const std::uint32_t removed_index = impl_->store_.component_index(src, type);

            if (removed_index == 0xffffffffu)
            {
                continue;
            }

            if (record)
            {
                const std::uint32_t removed_size = impl_->store_.component_size(src, removed_index);
                const std::uint32_t nchunks = impl_->store_.chunk_count(src);

                for (std::uint32_t chunk = 0; chunk < nchunks; ++chunk)
                {
                    std::uint32_t rows = 0;
                    const Entity* entities = impl_->store_.chunk_entities(src, chunk, rows);
                    void* column = impl_->store_.chunk_column(src, chunk, removed_index);

                    if (entities == nullptr || rows == 0)
                    {
                        continue;
                    }

                    for (std::uint32_t local = 0; local < rows; ++local)
                    {
                        const void* bytes = nullptr;

                        if (column != nullptr && removed_size != 0)
                        {
                            bytes = static_cast<const std::byte*>(column) +
                                    static_cast<std::size_t>(local) * removed_size;
                        }

                        impl_->queue_event(EObserverKind::Removed, entities[local], type, bytes);
                    }
                }
            }

            const detail::ArchetypeId dst = impl_->store_.edge_remove(src, type);
            const EStatus moved = impl_->transfer_component_rows(src, dst, type);

            if (moved != EStatus::Ok)
            {
                return moved;
            }
        }

        return EStatus::Ok;
    }
} // namespace ecs
