#include "world_impl.hpp"

namespace ecs {

Status World::add_impl(Entity entity, const void* type_key, const void* bytes, std::uint32_t size) {
    if (detail::CommandBuffer* buf = active_commands(impl_->current_commands_)) {
        return context_add(buf, entity, type_key, bytes, size);
    }
    entity = resolve_pending(entity);
    if (!impl_->pool_.alive(entity) || impl_->doomed(entity)) {
        return Status::InvalidEntity;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return status;
    }
    const Status s = apply_add(entity, id, bytes, size);
    if (s == Status::Ok && !impl_->in_update_ && impl_->defer_observer_drain_ == 0 &&
        !impl_->draining_) {
        const Status d = drain_observers();
        return d != Status::Ok ? d : s;
    }
    return s;
}

Status World::apply_add(Entity entity,
                        ComponentTypeId type,
                        const void* bytes,
                        std::uint32_t size) {
    entity = resolve_pending(entity);
    if (!impl_->pool_.alive(entity) || impl_->doomed(entity)) {
        return Status::InvalidEntity;
    }
    Status status = Status::Ok;
    if (!impl_->validate_regular_id(type, status)) {
        return status;
    }
    if (impl_->stripping_ && impl_->is_one_frame(type)) {
        return Status::Internal;
    }
    Impl::Location& loc = impl_->locations_[entity.index];
    if (impl_->store_.has_type(loc.archetype, type)) {
        return Status::AlreadyExists;
    }
    const detail::ArchetypeId dst = impl_->store_.edge_add(loc.archetype, type);
    impl_->move_to(entity, dst);
    void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, type);
    if (ptr != nullptr && bytes != nullptr && size != 0) {
        std::memcpy(ptr, bytes, size);
    }
    impl_->queue_event(ObserverKind::Added, entity, type, ptr != nullptr ? ptr : bytes);
    return Status::Ok;
}

Status World::set_impl(Entity entity, const void* type_key, const void* bytes, std::uint32_t size) {
    if (detail::CommandBuffer* buf = active_commands(impl_->current_commands_)) {
        if (entity.is_null()) {
            return Status::InvalidEntity;
        }
        ComponentTypeId id = 0;
        Status status = Status::Ok;
        if (!impl_->resolve_regular(type_key, id, status)) {
            return status;
        }
        if (impl_->pool_.alive(entity) && !impl_->doomed(entity)) {
            const Impl::Location& loc = impl_->locations_[entity.index];
            if (impl_->store_.has_type(loc.archetype, id)) {
                void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, id);
                if (ptr != nullptr && bytes != nullptr && size != 0) {
                    std::memcpy(ptr, bytes, size);
                }
                mark_modified(entity, id);
                return Status::Ok;
            }
        }
        return context_add(buf, entity, type_key, bytes, size);
    }
    entity = resolve_pending(entity);
    if (!impl_->pool_.alive(entity) || impl_->doomed(entity)) {
        return Status::InvalidEntity;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return status;
    }
    Impl::Location& loc = impl_->locations_[entity.index];
    if (!impl_->store_.has_type(loc.archetype, id)) {
        return add_impl(entity, type_key, bytes, size);
    }
    void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, id);
    if (ptr != nullptr && bytes != nullptr && size != 0) {
        std::memcpy(ptr, bytes, size);
    }
    mark_modified(entity, id);
    if (!impl_->in_update_ && impl_->defer_observer_drain_ == 0 && !impl_->draining_) {
        const Status d = drain_observers();
        return d != Status::Ok ? d : Status::Ok;
    }
    return Status::Ok;
}

Status World::remove_impl(Entity entity, const void* type_key) {
    if (detail::CommandBuffer* buf = active_commands(impl_->current_commands_)) {
        return context_remove(buf, entity, type_key);
    }
    entity = resolve_pending(entity);
    if (!impl_->pool_.alive(entity) || impl_->doomed(entity)) {
        return Status::InvalidEntity;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return status;
    }
    const Status s = apply_remove(entity, id);
    if (s == Status::Ok && !impl_->in_update_ && impl_->defer_observer_drain_ == 0 &&
        !impl_->draining_) {
        const Status d = drain_observers();
        return d != Status::Ok ? d : s;
    }
    return s;
}

Status World::apply_remove(Entity entity, ComponentTypeId type) {
    entity = resolve_pending(entity);
    if (!impl_->pool_.alive(entity) || impl_->doomed(entity)) {
        return Status::InvalidEntity;
    }
    Status status = Status::Ok;
    if (!impl_->validate_regular_id(type, status)) {
        return status;
    }
    Impl::Location& loc = impl_->locations_[entity.index];
    if (!impl_->store_.has_type(loc.archetype, type)) {
        return Status::NotFound;
    }
    const void* ptr = impl_->store_.component_ptr(loc.archetype, loc.row, type);
    impl_->queue_event(ObserverKind::Removed, entity, type, ptr);
    const detail::ArchetypeId dst = impl_->store_.edge_remove(loc.archetype, type);
    impl_->move_to(entity, dst);
    return Status::Ok;
}

bool World::has_impl(Entity entity, const void* type_key) const {
    entity = resolve_pending(entity);
    if (!impl_->pool_.alive(entity)) {
        return false;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return false;
    }
    const Impl::Location& loc = impl_->locations_[entity.index];
    return impl_->store_.has_type(loc.archetype, id);
}

const void* World::get_impl(Entity entity, const void* type_key) const {
    entity = resolve_pending(entity);
    if (!impl_->pool_.alive(entity)) {
        return nullptr;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_regular(type_key, id, status)) {
        return nullptr;
    }
    const Impl::Location& loc = impl_->locations_[entity.index];
    return impl_->store_.component_ptr(loc.archetype, loc.row, id);
}

void* World::get_mut_impl(Entity entity, const void* type_key) {
    void* ptr = const_cast<void*>(get_impl(entity, type_key));
    if (ptr == nullptr) {
        return nullptr;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (impl_->resolve_regular(type_key, id, status)) {
        mark_modified(resolve_pending(entity), id);
    }
    return ptr;
}

Status World::set_singleton_impl(const void* type_key, const void* bytes, std::uint32_t size) {
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_singleton(type_key, id, status)) {
        return status;
    }
    if (detail::CommandBuffer* buf = active_commands(impl_->current_commands_)) {
        if (impl_->stripping_ && impl_->is_one_frame(id) &&
            (id >= impl_->singletons_.size() || !impl_->singletons_[id].present)) {
            return Status::Internal;
        }
        buf->set_singleton(id, bytes, size);
        return Status::Ok;
    }
    const Status s = apply_set_singleton(id, bytes, size);
    if (s == Status::Ok && !impl_->in_update_ && impl_->defer_observer_drain_ == 0 &&
        !impl_->draining_) {
        const Status d = drain_observers();
        return d != Status::Ok ? d : s;
    }
    return s;
}

Status World::apply_set_singleton(ComponentTypeId type, const void* bytes, std::uint32_t size) {
    Status status = Status::Ok;
    if (!impl_->validate_singleton_id(type, status)) {
        return status;
    }
    if (type >= impl_->singletons_.size()) {
        return Status::Internal;
    }
    if (impl_->stripping_ && impl_->is_one_frame(type) && !impl_->singletons_[type].present) {
        return Status::Internal;
    }
    Impl::SingletonSlot& slot = impl_->singletons_[type];
    const bool added = !slot.present;
    if (bytes != nullptr && size != 0 && slot.data != nullptr) {
        std::memcpy(slot.data.get(), bytes, size);
    }
    slot.present = true;
    const void* ptr = slot.data != nullptr ? slot.data.get() : bytes;
    if (added) {
        impl_->queue_event(ObserverKind::Added, kNullEntity, type, ptr);
    } else {
        mark_modified(kNullEntity, type);
    }
    return Status::Ok;
}

Status World::remove_singleton_impl(const void* type_key) {
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_singleton(type_key, id, status)) {
        return status;
    }
    if (detail::CommandBuffer* buf = active_commands(impl_->current_commands_)) {
        buf->remove_singleton(id);
        return Status::Ok;
    }
    const Status s = apply_remove_singleton(id);
    if (s == Status::Ok && !impl_->in_update_ && impl_->defer_observer_drain_ == 0 &&
        !impl_->draining_) {
        const Status d = drain_observers();
        return d != Status::Ok ? d : s;
    }
    return s;
}

Status World::apply_remove_singleton(ComponentTypeId type) {
    Status status = Status::Ok;
    if (!impl_->validate_singleton_id(type, status)) {
        return status;
    }
    if (type >= impl_->singletons_.size()) {
        return Status::Internal;
    }
    Impl::SingletonSlot& slot = impl_->singletons_[type];
    if (!slot.present) {
        return Status::NotFound;
    }
    const void* ptr = slot.data != nullptr ? slot.data.get() : nullptr;
    impl_->queue_event(ObserverKind::Removed, kNullEntity, type, ptr);
    slot.present = false;
    return Status::Ok;
}

bool World::has_singleton_impl(const void* type_key) const {
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_singleton(type_key, id, status)) {
        return false;
    }
    if (id >= impl_->singletons_.size()) {
        return false;
    }
    return impl_->singletons_[id].present;
}

const void* World::singleton_impl(const void* type_key) const {
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (!impl_->resolve_singleton(type_key, id, status)) {
        return nullptr;
    }
    if (id >= impl_->singletons_.size()) {
        return nullptr;
    }
    const Impl::SingletonSlot& slot = impl_->singletons_[id];
    if (!slot.present) {
        return nullptr;
    }
    return slot.data.get();
}

void* World::singleton_mut_impl(const void* type_key) {
    void* ptr = const_cast<void*>(singleton_impl(type_key));
    if (ptr == nullptr) {
        return nullptr;
    }
    ComponentTypeId id = 0;
    Status status = Status::Ok;
    if (impl_->resolve_singleton(type_key, id, status)) {
        mark_modified(kNullEntity, id);
    }
    return ptr;
}

} // namespace ecs
