#include "command_buffer.hpp"

#include <ecs/World.hpp>

#include <cstring>
#include <vector>

namespace ecs::detail
{
    Entity CommandBuffer::create(World& world)
    {
        const EntityIndex max_entities = world.config().max_entities;

        if (max_entities < 2)
        {
            return kNullEntity;
        }

        const EntityIndex live_cap = max_entities - 1;
        const EntityIndex living = world.living_count();

        if (living >= live_cap || pending_creates_ >= live_cap - living)
        {
            return kNullEntity;
        }

        if (next_pending_ == 0 || next_pending_ >= kPendingFlag)
        {
            return kNullEntity;
        }

        Entity pending;
        pending.index = kPendingFlag | next_pending_;
        pending.generation = origin_;
        ++next_pending_;
        ++pending_creates_;
        Command cmd;
        cmd.kind = EKind::Create;
        cmd.entity = pending;
        commands_.push_back(cmd);
        return pending;
    }

    void CommandBuffer::destroy(Entity entity)
    {
        Command cmd;
        cmd.kind = EKind::Destroy;
        cmd.entity = entity;
        commands_.push_back(cmd);
    }

    void CommandBuffer::add(Entity entity,
                            ComponentTypeId type,
                            const void* bytes,
                            std::uint32_t size)
    {
        Command cmd;
        cmd.kind = EKind::Add;
        cmd.entity = entity;
        cmd.type = type;
        cmd.size = size;
        cmd.data_offset = append_bytes(bytes, size);
        commands_.push_back(cmd);
    }

    void CommandBuffer::remove(Entity entity, ComponentTypeId type)
    {
        Command cmd;
        cmd.kind = EKind::Remove;
        cmd.entity = entity;
        cmd.type = type;
        commands_.push_back(cmd);
    }

    void CommandBuffer::set_singleton(ComponentTypeId type, const void* bytes, std::uint32_t size)
    {
        Command cmd;
        cmd.kind = EKind::SetSingleton;
        cmd.type = type;
        cmd.size = size;
        cmd.data_offset = append_bytes(bytes, size);
        commands_.push_back(cmd);
    }

    void CommandBuffer::remove_singleton(ComponentTypeId type)
    {
        Command cmd;
        cmd.kind = EKind::RemoveSingleton;
        cmd.type = type;
        commands_.push_back(cmd);
    }

    EStatus CommandBuffer::instantiate(World& world,
                                       std::uint32_t index,
                                       std::uint32_t generation,
                                       std::uint32_t count,
                                       std::uint32_t extra,
                                       Entity* out)
    {
        if (out == nullptr || count == 0)
        {
            return EStatus::InvalidEntity;
        }

        const EntityIndex max_entities = world.config().max_entities;

        if (max_entities < 2)
        {
            return EStatus::CapacityExceeded;
        }

        const EntityIndex live_cap = max_entities - 1;
        const EntityIndex living = world.living_count();
        const EntityIndex need = count + extra;

        if (living >= live_cap || pending_creates_ > live_cap - living ||
            need > live_cap - living - pending_creates_)
        {
            return EStatus::CapacityExceeded;
        }

        if (next_pending_ == 0 || next_pending_ + count >= kPendingFlag)
        {
            return EStatus::CapacityExceeded;
        }

        std::vector<Entity> pendings;
        pendings.reserve(count);

        for (std::uint32_t n = 0; n < count; ++n)
        {
            Entity pending;
            pending.index = kPendingFlag | next_pending_;
            pending.generation = origin_;
            ++next_pending_;
            ++pending_creates_;
            pendings.push_back(pending);
            out[n] = pending;
        }

        pending_creates_ += extra;
        struct Header
        {
            std::uint32_t index = 0;
            std::uint32_t generation = 0;
            std::uint32_t count = 0;
        };
        Header header{index, generation, count};
        std::vector<std::byte> blob(sizeof(Header) + pendings.size() * sizeof(Entity));
        std::memcpy(blob.data(), &header, sizeof(Header));
        std::memcpy(blob.data() + sizeof(Header),
                    pendings.data(),
                    pendings.size() * sizeof(Entity));
        Command cmd;
        cmd.kind = EKind::Instantiate;
        cmd.entity = pendings.front();
        cmd.size = static_cast<std::uint32_t>(blob.size());
        cmd.data_offset = append_bytes(blob.data(), cmd.size);
        commands_.push_back(cmd);
        return EStatus::Ok;
    }

    void CommandBuffer::add_relation(Entity source, Entity target, ComponentTypeId relation)
    {
        Command cmd;
        cmd.kind = EKind::AddRelation;
        cmd.entity = source;
        cmd.type = relation;
        cmd.size = static_cast<std::uint32_t>(sizeof(Entity));
        cmd.data_offset = append_bytes(&target, cmd.size);
        commands_.push_back(cmd);
    }

    void CommandBuffer::remove_relation(Entity source, Entity target, ComponentTypeId relation)
    {
        Command cmd;
        cmd.kind = EKind::RemoveRelation;
        cmd.entity = source;
        cmd.type = relation;
        cmd.size = static_cast<std::uint32_t>(sizeof(Entity));
        cmd.data_offset = append_bytes(&target, cmd.size);
        commands_.push_back(cmd);
    }

    void CommandBuffer::set_pending_origin(SystemId origin)
    {
        origin_ = origin;
    }

    std::size_t CommandBuffer::size() const
    {
        return commands_.size();
    }

    EStatus CommandBuffer::status_at(std::size_t index) const
    {
        if (index >= statuses_.size())
        {
            return EStatus::Internal;
        }

        return statuses_[index];
    }

    void CommandBuffer::clear()
    {
        commands_.clear();
        data_.clear();
        statuses_.clear();
        realized_.clear();
        pending_creates_ = 0;
    }

    std::uint32_t CommandBuffer::append_bytes(const void* bytes, std::uint32_t size)
    {
        const auto offset = static_cast<std::uint32_t>(data_.size());

        if (bytes != nullptr && size > 0)
        {
            const auto* src = static_cast<const std::byte*>(bytes);
            data_.insert(data_.end(), src, src + size);
        }

        return offset;
    }

    const void* CommandBuffer::payload(const Command& cmd) const
    {
        if (cmd.size == 0 || cmd.data_offset >= data_.size())
        {
            return nullptr;
        }

        return data_.data() + cmd.data_offset;
    }

    Entity CommandBuffer::remap(Entity entity) const
    {
        if (!is_pending(entity))
        {
            return entity;
        }

        for (const auto& pair : realized_)
        {
            if (pair.first == entity)
            {
                return pair.second;
            }
        }

        return entity;
    }
} // namespace ecs::detail
