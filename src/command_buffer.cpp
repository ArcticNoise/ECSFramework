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

    Entity CommandBuffer::clone_entity(World& world, Entity source)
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
        cmd.kind = EKind::Clone;
        cmd.entity = source;
        cmd.size = static_cast<std::uint32_t>(sizeof(Entity));
        cmd.data_offset = append_bytes(&pending, cmd.size);
        commands_.push_back(cmd);
        return pending;
    }

    EStatus CommandBuffer::create_n(World& world,
                                    std::uint32_t count,
                                    const ComponentTypeId* types,
                                    const void* const* bytes,
                                    const std::uint32_t* sizes,
                                    std::uint32_t type_count,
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

        if (living >= live_cap || pending_creates_ > live_cap - living ||
            count > live_cap - living - pending_creates_)
        {
            return EStatus::CapacityExceeded;
        }

        if (next_pending_ == 0 || next_pending_ >= kPendingFlag ||
            count >= kPendingFlag - next_pending_)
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

        struct Header
        {
            std::uint32_t count = 0;
            std::uint32_t type_count = 0;
        };
        Header header{count, type_count};
        std::vector<std::byte> blob;
        append_raw(blob, &header, sizeof(Header));
        append_raw(blob,
                   pendings.data(),
                   static_cast<std::uint32_t>(pendings.size() * sizeof(Entity)));

        for (std::uint32_t t = 0; t < type_count; ++t)
        {
            const std::uint32_t size = sizes != nullptr ? sizes[t] : 0;
            const std::size_t at = blob.size();
            blob.resize(at + sizeof(ComponentTypeId) + sizeof(std::uint32_t) + size);
            std::byte* cursor = blob.data() + at;
            const ComponentTypeId id = types != nullptr ? types[t] : 0;
            std::memcpy(cursor, &id, sizeof(id));
            std::memcpy(cursor + sizeof(ComponentTypeId), &size, sizeof(size));

            if (size > 0 && bytes != nullptr && bytes[t] != nullptr)
            {
                std::memcpy(cursor + sizeof(ComponentTypeId) + sizeof(std::uint32_t),
                            bytes[t],
                            size);
            }
        }

        Command cmd;
        cmd.kind = EKind::CreateN;
        cmd.entity = pendings.front();
        cmd.size = static_cast<std::uint32_t>(blob.size());
        cmd.data_offset = append_bytes(blob.data(), cmd.size);
        commands_.push_back(cmd);
        return EStatus::Ok;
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

    void CommandBuffer::add_span(Entity entity,
                                 const ComponentTypeId* types,
                                 const void* const* bytes,
                                 const std::uint32_t* sizes,
                                 std::uint32_t count)
    {
        if (count == 0 || types == nullptr)
        {
            return;
        }

        if (count == 1)
        {
            const void* one = bytes != nullptr ? bytes[0] : nullptr;
            const std::uint32_t size = sizes != nullptr ? sizes[0] : 0;
            add(entity, types[0], one, size);
            return;
        }

        std::vector<std::byte> blob(sizeof(std::uint32_t));
        std::memcpy(blob.data(), &count, sizeof(count));

        for (std::uint32_t i = 0; i < count; ++i)
        {
            const std::uint32_t size = sizes != nullptr ? sizes[i] : 0;
            const std::size_t at = blob.size();
            blob.resize(at + sizeof(ComponentTypeId) + sizeof(std::uint32_t) + size);
            std::byte* cursor = blob.data() + at;
            std::memcpy(cursor, &types[i], sizeof(ComponentTypeId));
            std::memcpy(cursor + sizeof(ComponentTypeId), &size, sizeof(size));

            if (size > 0 && bytes != nullptr && bytes[i] != nullptr)
            {
                std::memcpy(cursor + sizeof(ComponentTypeId) + sizeof(std::uint32_t),
                            bytes[i],
                            size);
            }
        }

        Command cmd;
        cmd.kind = EKind::AddSpan;
        cmd.entity = entity;
        cmd.size = static_cast<std::uint32_t>(blob.size());
        cmd.data_offset = append_bytes(blob.data(), cmd.size);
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

    void CommandBuffer::remove_span(Entity entity,
                                    const ComponentTypeId* types,
                                    std::uint32_t count)
    {
        if (count == 0 || types == nullptr)
        {
            return;
        }

        if (count == 1)
        {
            remove(entity, types[0]);
            return;
        }

        std::vector<std::byte> blob(sizeof(std::uint32_t) +
                                    static_cast<std::size_t>(count) * sizeof(ComponentTypeId));
        std::memcpy(blob.data(), &count, sizeof(count));
        std::memcpy(blob.data() + sizeof(std::uint32_t),
                    types,
                    static_cast<std::size_t>(count) * sizeof(ComponentTypeId));

        Command cmd;
        cmd.kind = EKind::RemoveSpan;
        cmd.entity = entity;
        cmd.size = static_cast<std::uint32_t>(blob.size());
        cmd.data_offset = append_bytes(blob.data(), cmd.size);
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
                                       Entity* out,
                                       const std::uint32_t* override_indices,
                                       const std::uint32_t* override_generations,
                                       const ComponentTypeId* override_types,
                                       const void* const* override_bytes,
                                       const std::uint32_t* override_sizes,
                                       std::uint32_t override_count)
    {
        if (out == nullptr || count == 0)
        {
            return EStatus::InvalidEntity;
        }

        if (override_count != 0 &&
            (override_indices == nullptr || override_generations == nullptr ||
             override_types == nullptr || override_bytes == nullptr || override_sizes == nullptr))
        {
            return EStatus::InvalidEntity;
        }

        for (std::uint32_t slot = 0; slot < override_count; ++slot)
        {
            if (override_sizes[slot] != 0 && override_bytes[slot] == nullptr)
            {
                return EStatus::InvalidEntity;
            }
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

        if (next_pending_ == 0 || next_pending_ >= kPendingFlag ||
            count >= kPendingFlag - next_pending_)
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
        // Records sit after the pending entities. remap_part_payload walks this
        // 12-byte header and those entities, and that function is compiled into
        // the parallel translation unit.
        struct Header
        {
            std::uint32_t index = 0;
            std::uint32_t generation = 0;
            std::uint32_t count = 0;
        };
        Header header{index, generation, count};
        std::vector<std::byte> blob;
        append_raw(blob, &header, sizeof(Header));
        append_raw(blob,
                   pendings.data(),
                   static_cast<std::uint32_t>(pendings.size() * sizeof(Entity)));
        append_raw(blob, &override_count, static_cast<std::uint32_t>(sizeof(override_count)));

        for (std::uint32_t slot = 0; slot < override_count; ++slot)
        {
            InstantiateOverrideRecord record{};
            record.node_index = override_indices[slot];
            record.node_generation = override_generations[slot];
            record.type = override_types[slot];
            record.size = override_sizes[slot];
            append_raw(blob, &record, static_cast<std::uint32_t>(sizeof(record)));

            if (record.size != 0)
            {
                append_raw(blob, override_bytes[slot], record.size);
            }
        }

        Command cmd;
        cmd.kind = EKind::Instantiate;
        cmd.entity = pendings.front();
        cmd.size = static_cast<std::uint32_t>(blob.size());
        cmd.data_offset = append_bytes(blob.data(), cmd.size);
        commands_.push_back(cmd);
        return EStatus::Ok;
    }

    void CommandBuffer::add_relation(Entity source,
                                     Entity target,
                                     ComponentTypeId relation,
                                     const void* payload,
                                     std::uint32_t payload_size)
    {
        Command cmd;
        cmd.kind = EKind::AddRelation;
        cmd.entity = source;
        cmd.type = relation;
        cmd.size = static_cast<std::uint32_t>(sizeof(Entity) + payload_size);
        const std::uint32_t offset =
            append_bytes(&target, static_cast<std::uint32_t>(sizeof(Entity)));

        if (payload != nullptr && payload_size != 0)
        {
            static_cast<void>(append_bytes(payload, payload_size));
        }

        cmd.data_offset = offset;
        commands_.push_back(cmd);
    }

    void CommandBuffer::array_resize(Entity entity, std::uint16_t array_id, std::uint32_t count)
    {
        Command cmd;
        cmd.kind = EKind::ArrayResize;
        cmd.entity = entity;
        cmd.type = array_id;
        cmd.size = static_cast<std::uint32_t>(sizeof(count));
        cmd.data_offset = append_bytes(&count, cmd.size);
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

    bool CommandBuffer::decode_add_span(const Command& cmd,
                                        std::vector<ComponentTypeId>& types,
                                        std::vector<std::uint32_t>& sizes,
                                        std::vector<const void*>& bytes) const
    {
        types.clear();
        sizes.clear();
        bytes.clear();
        const auto* raw = static_cast<const std::byte*>(payload(cmd));

        if (raw == nullptr || cmd.size < sizeof(std::uint32_t) ||
            static_cast<std::size_t>(cmd.data_offset) + cmd.size > data_.size())
        {
            return false;
        }

        std::uint32_t count = 0;
        std::memcpy(&count, raw, sizeof(count));

        if (count == 0)
        {
            return false;
        }

        const std::byte* cursor = raw + sizeof(std::uint32_t);
        const std::byte* end = raw + cmd.size;
        types.reserve(count);
        sizes.reserve(count);
        bytes.reserve(count);

        for (std::uint32_t i = 0; i < count; ++i)
        {
            if (static_cast<std::size_t>(end - cursor) <
                sizeof(ComponentTypeId) + sizeof(std::uint32_t))
            {
                return false;
            }

            ComponentTypeId type = 0;
            std::uint32_t size = 0;
            std::memcpy(&type, cursor, sizeof(type));
            std::memcpy(&size, cursor + sizeof(ComponentTypeId), sizeof(size));
            cursor += sizeof(ComponentTypeId) + sizeof(std::uint32_t);

            if (static_cast<std::size_t>(end - cursor) < size)
            {
                return false;
            }

            types.push_back(type);
            sizes.push_back(size);
            bytes.push_back(size == 0 ? nullptr : cursor);
            cursor += size;
        }

        return cursor == end;
    }

    bool CommandBuffer::decode_remove_span(const Command& cmd,
                                           std::vector<ComponentTypeId>& types) const
    {
        types.clear();
        const auto* raw = static_cast<const std::byte*>(payload(cmd));

        if (raw == nullptr || cmd.size < sizeof(std::uint32_t) ||
            static_cast<std::size_t>(cmd.data_offset) + cmd.size > data_.size())
        {
            return false;
        }

        std::uint32_t count = 0;
        std::memcpy(&count, raw, sizeof(count));
        const std::size_t bytes_needed =
            sizeof(std::uint32_t) + static_cast<std::size_t>(count) * sizeof(ComponentTypeId);

        if (count == 0 || cmd.size != bytes_needed)
        {
            return false;
        }

        types.resize(count);
        std::memcpy(types.data(), raw + sizeof(std::uint32_t), count * sizeof(ComponentTypeId));
        return true;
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

    void CommandBuffer::append_raw(std::vector<std::byte>& blob,
                                   const void* data,
                                   std::uint32_t size)
    {
        if (data == nullptr || size == 0)
        {
            return;
        }

        const auto* bytes = static_cast<const std::byte*>(data);
        blob.insert(blob.end(), bytes, bytes + size);
    }

    bool CommandBuffer::decode_instantiate(const Command& cmd, InstantiateArgs& out) const
    {
        out = {};
        struct Header
        {
            std::uint32_t index = 0;
            std::uint32_t generation = 0;
            std::uint32_t count = 0;
        };
        static_assert(sizeof(Header) == 12);
        static_assert(sizeof(InstantiateOverrideRecord) == 16);
        Header header{};
        const void* raw = payload(cmd);

        if (!read_raw(raw, cmd.size, 0, &header, sizeof(Header)) || header.count == 0 ||
            !read_entities(raw,
                           cmd.size,
                           static_cast<std::uint32_t>(sizeof(Header)),
                           header.count,
                           out.pendings))
        {
            return false;
        }

        const std::uint32_t entity_bytes =
            header.count * static_cast<std::uint32_t>(sizeof(Entity));

        if (entity_bytes / static_cast<std::uint32_t>(sizeof(Entity)) != header.count)
        {
            return false;
        }

        std::uint32_t offset = static_cast<std::uint32_t>(sizeof(Header)) + entity_bytes;
        std::uint32_t override_count = 0;

        if (offset > cmd.size ||
            !read_raw(raw, cmd.size, offset, &override_count, sizeof(override_count)))
        {
            return false;
        }

        offset += static_cast<std::uint32_t>(sizeof(override_count));

        if (override_count > (cmd.size - offset) / sizeof(InstantiateOverrideRecord))
        {
            return false;
        }

        out.index = header.index;
        out.generation = header.generation;
        out.node_indices.resize(override_count);
        out.node_generations.resize(override_count);
        out.types.resize(override_count);
        out.bytes.resize(override_count);
        out.sizes.resize(override_count);
        const auto* base = static_cast<const std::byte*>(raw);

        for (std::uint32_t slot = 0; slot < override_count; ++slot)
        {
            InstantiateOverrideRecord record{};

            if (!read_raw(raw, cmd.size, offset, &record, sizeof(record)))
            {
                return false;
            }

            offset += static_cast<std::uint32_t>(sizeof(record));

            if (record.type > 0xffffu || record.size > cmd.size - offset)
            {
                return false;
            }

            out.node_indices[slot] = record.node_index;
            out.node_generations[slot] = record.node_generation;
            out.types[slot] = static_cast<ComponentTypeId>(record.type);
            out.sizes[slot] = record.size;
            out.bytes[slot] = record.size == 0 ? nullptr : base + offset;
            offset += record.size;
        }

        return offset == cmd.size;
    }

    bool CommandBuffer::read_raw(const void* payload,
                                 std::uint32_t payload_size,
                                 std::uint32_t offset,
                                 void* out,
                                 std::uint32_t size)
    {
        if (payload == nullptr || offset > payload_size || size > payload_size - offset)
        {
            return false;
        }

        if (size != 0 && out != nullptr)
        {
            std::memcpy(static_cast<std::byte*>(out),
                        static_cast<const std::byte*>(payload) + offset,
                        size);
        }

        return out != nullptr || size == 0;
    }

    bool CommandBuffer::read_entities(const void* payload,
                                      std::uint32_t payload_size,
                                      std::uint32_t offset,
                                      std::uint32_t count,
                                      std::vector<Entity>& out)
    {
        out.clear();

        if (count == 0)
        {
            return true;
        }

        if (payload == nullptr || offset > payload_size ||
            count > (payload_size - offset) / sizeof(Entity))
        {
            return false;
        }

        out.resize(count);
        std::memcpy(out.data(),
                    static_cast<const std::byte*>(payload) + offset,
                    static_cast<std::size_t>(count) * sizeof(Entity));
        return true;
    }
} // namespace ecs::detail
