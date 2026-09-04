#include "command_buffer.hpp"

#include <ecs/world.hpp>

namespace ecs::detail {

Entity CommandBuffer::create(World& world) {
    const EntityIndex max_entities = world.config().max_entities;
    if (max_entities < 2) {
        return kNullEntity;
    }
    const EntityIndex live_cap = max_entities - 1;
    const EntityIndex living = world.living_count();
    if (living >= live_cap || pending_creates_ >= live_cap - living) {
        return kNullEntity;
    }
    if (next_pending_ == 0 || next_pending_ >= kPendingFlag) {
        return kNullEntity;
    }
    Entity pending;
    pending.index = kPendingFlag | next_pending_;
    pending.generation = origin_;
    ++next_pending_;
    ++pending_creates_;
    Command cmd;
    cmd.kind = Kind::Create;
    cmd.entity = pending;
    commands_.push_back(cmd);
    return pending;
}

void CommandBuffer::destroy(Entity entity) {
    Command cmd;
    cmd.kind = Kind::Destroy;
    cmd.entity = entity;
    commands_.push_back(cmd);
}

void CommandBuffer::add(Entity entity,
                        ComponentTypeId type,
                        const void* bytes,
                        std::uint32_t size) {
    Command cmd;
    cmd.kind = Kind::Add;
    cmd.entity = entity;
    cmd.type = type;
    cmd.size = size;
    cmd.data_offset = append_bytes(bytes, size);
    commands_.push_back(cmd);
}

void CommandBuffer::remove(Entity entity, ComponentTypeId type) {
    Command cmd;
    cmd.kind = Kind::Remove;
    cmd.entity = entity;
    cmd.type = type;
    commands_.push_back(cmd);
}

void CommandBuffer::set_singleton(ComponentTypeId type, const void* bytes, std::uint32_t size) {
    Command cmd;
    cmd.kind = Kind::SetSingleton;
    cmd.type = type;
    cmd.size = size;
    cmd.data_offset = append_bytes(bytes, size);
    commands_.push_back(cmd);
}

void CommandBuffer::remove_singleton(ComponentTypeId type) {
    Command cmd;
    cmd.kind = Kind::RemoveSingleton;
    cmd.type = type;
    commands_.push_back(cmd);
}

void CommandBuffer::set_pending_origin(SystemId origin) {
    origin_ = origin;
}

Status CommandBuffer::playback(World& world) {
    realized_.clear();
    statuses_.assign(commands_.size(), Status::Internal);
    Status first = Status::Ok;
    for (std::size_t i = 0; i < commands_.size(); ++i) {
        const Command& cmd = commands_[i];
        Status s = Status::Internal;
        switch (cmd.kind) {
        case Kind::Create: {
            const Entity real = world.create();
            if (real.is_null()) {
                s = Status::CapacityExceeded;
            } else {
                realized_.push_back({cmd.entity, real});
                world.note_pending(cmd.entity, real);
                s = Status::Ok;
            }
            break;
        }
        case Kind::Destroy:
            s = world.destroy(remap(cmd.entity));
            break;
        case Kind::Add:
            s = world.apply_add(remap(cmd.entity), cmd.type, payload(cmd), cmd.size);
            break;
        case Kind::Remove:
            s = world.apply_remove(remap(cmd.entity), cmd.type);
            break;
        case Kind::SetSingleton:
            s = world.apply_set_singleton(cmd.type, payload(cmd), cmd.size);
            break;
        case Kind::RemoveSingleton:
            s = world.apply_remove_singleton(cmd.type);
            break;
        }
        statuses_[i] = s;
        if (s != Status::Ok && first == Status::Ok) {
            first = s;
        }
    }
    return first;
}

std::size_t CommandBuffer::size() const {
    return commands_.size();
}

Status CommandBuffer::status_at(std::size_t index) const {
    if (index >= statuses_.size()) {
        return Status::Internal;
    }
    return statuses_[index];
}

void CommandBuffer::clear() {
    commands_.clear();
    data_.clear();
    statuses_.clear();
    realized_.clear();
    pending_creates_ = 0;
}

std::uint32_t CommandBuffer::append_bytes(const void* bytes, std::uint32_t size) {
    const auto offset = static_cast<std::uint32_t>(data_.size());
    if (bytes != nullptr && size > 0) {
        const auto* src = static_cast<const std::byte*>(bytes);
        data_.insert(data_.end(), src, src + size);
    }
    return offset;
}

const void* CommandBuffer::payload(const Command& cmd) const {
    if (cmd.size == 0 || cmd.data_offset >= data_.size()) {
        return nullptr;
    }
    return data_.data() + cmd.data_offset;
}

Entity CommandBuffer::remap(Entity entity) const {
    if (!is_pending(entity)) {
        return entity;
    }
    for (const auto& pair : realized_) {
        if (pair.first == entity) {
            return pair.second;
        }
    }
    return entity;
}

} // namespace ecs::detail
