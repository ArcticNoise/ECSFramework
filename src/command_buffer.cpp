#include "command_buffer.hpp"

#include <ecs/World.hpp>

#include <cstring>
#include <utility>
#include <vector>

namespace
{
    struct PartRemap
    {
        ecs::EntityIndex base = 0;
        ecs::EntityIndex src_next = 0;
        ecs::EntityIndex dest_base = 0;
    };

    struct PendingRemap
    {
        const std::pair<ecs::Entity, ecs::Entity>* pairs = nullptr;
        std::size_t count = 0;
    };
} // namespace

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
        Command cmd;
        cmd.kind = EKind::Instantiate;
        cmd.entity = pendings.front();
        cmd.size = static_cast<std::uint32_t>(blob.size());
        cmd.data_offset = append_bytes(blob.data(), cmd.size);
        commands_.push_back(cmd);
        return EStatus::Ok;
    }

    void CommandBuffer::patch_instantiate(const World::PrefabPatch* patches, std::uint32_t count)
    {
        // Layout after the pending ids: u32 count, then per patch u32 ordinal, u32 type, u32 size,
        // then the bytes. remap_part_payload only walks the ids before that list. Declared Entity
        // fields are a trailer after size, remapped with the same part ids.
        Command& cmd = commands_.back();
        const std::uint32_t start = static_cast<std::uint32_t>(data_.size());
        append_raw(data_, &count, sizeof(count));

        for (std::uint32_t i = 0; i < count; ++i)
        {
            const std::uint32_t record[3] = {patches[i].ordinal, patches[i].type, patches[i].size};
            append_raw(data_, record, sizeof(record));
            append_raw(data_, patches[i].bytes, patches[i].size);
        }

        cmd.type = 1;
        cmd.size += static_cast<std::uint32_t>(data_.size()) - start;
    }

    void CommandBuffer::note_value_fields(std::uint32_t payload_at,
                                          std::uint32_t value_size,
                                          const std::uint32_t* offsets,
                                          std::uint32_t count)
    {
        const std::uint32_t entity_bytes = static_cast<std::uint32_t>(sizeof(Entity));

        if (commands_.empty() || offsets == nullptr || count == 0 || count > 16 ||
            value_size < entity_bytes)
        {
            return;
        }

        Command& cmd = commands_.back();

        if (payload_at > cmd.size || value_size > cmd.size - payload_at)
        {
            return;
        }

        if (cmd.data_offset > data_.size() ||
            static_cast<std::size_t>(cmd.size) > data_.size() - cmd.data_offset)
        {
            return;
        }

        const std::uint32_t payload_end = cmd.data_offset + cmd.size;

        if (cmd.entity_fields == 0)
        {
            if (data_.size() != static_cast<std::size_t>(payload_end))
            {
                return;
            }

            const std::uint32_t regions = 1;
            append_raw(data_, &regions, sizeof(regions));
        }
        else
        {
            if (static_cast<std::size_t>(payload_end) >= data_.size() ||
                data_.size() - payload_end < sizeof(std::uint32_t))
            {
                return;
            }

            std::uint32_t regions = 0;
            std::memcpy(&regions, data_.data() + payload_end, sizeof(regions));

            if (regions == 0xffffffffu)
            {
                return;
            }

            ++regions;
            std::memcpy(data_.data() + payload_end, &regions, sizeof(regions));
        }

        append_raw(data_, &payload_at, sizeof(payload_at));
        append_raw(data_, &value_size, sizeof(value_size));
        append_raw(data_, &count, sizeof(count));
        append_raw(data_, offsets, count * static_cast<std::uint32_t>(sizeof(std::uint32_t)));
        cmd.entity_fields = 1;
    }

    void CommandBuffer::note_last_span_fields(std::uint32_t index,
                                              const std::uint32_t* offsets,
                                              std::uint32_t count)
    {
        if (commands_.empty() || offsets == nullptr || count == 0)
        {
            return;
        }

        const Command& cmd = commands_.back();

        if (cmd.kind == EKind::Add)
        {
            if (index == 0)
            {
                note_value_fields(0, cmd.size, offsets, count);
            }

            return;
        }

        if (cmd.kind != EKind::AddSpan)
        {
            return;
        }

        const auto* raw = static_cast<const std::byte*>(payload(cmd));

        if (raw == nullptr || cmd.size < sizeof(std::uint32_t))
        {
            return;
        }

        std::uint32_t components = 0;
        std::memcpy(&components, raw, sizeof(components));
        std::uint32_t cursor = static_cast<std::uint32_t>(sizeof(std::uint32_t));

        for (std::uint32_t i = 0; i < components; ++i)
        {
            const std::uint32_t header =
                static_cast<std::uint32_t>(sizeof(ComponentTypeId) + sizeof(std::uint32_t));

            if (cursor > cmd.size || cmd.size - cursor < header)
            {
                return;
            }

            std::uint32_t value_size = 0;
            std::memcpy(&value_size, raw + cursor + sizeof(ComponentTypeId), sizeof(value_size));
            const std::uint32_t at = cursor + header;

            if (value_size > cmd.size - at)
            {
                return;
            }

            if (i == index)
            {
                note_value_fields(at, value_size, offsets, count);
                return;
            }

            cursor = at + value_size;
        }
    }

    void CommandBuffer::note_last_patch_fields(std::uint32_t patch_index,
                                               const std::uint32_t* offsets,
                                               std::uint32_t count)
    {
        if (commands_.empty() || offsets == nullptr || count == 0)
        {
            return;
        }

        const Command& cmd = commands_.back();

        if (cmd.kind != EKind::Instantiate || cmd.type == 0)
        {
            return;
        }

        struct Header
        {
            std::uint32_t index = 0;
            std::uint32_t generation = 0;
            std::uint32_t count = 0;
        };
        const auto* raw = static_cast<const std::byte*>(payload(cmd));

        if (raw == nullptr || cmd.size < sizeof(Header))
        {
            return;
        }

        Header header{};
        std::memcpy(&header, raw, sizeof(header));
        const std::uint32_t entity_bytes = static_cast<std::uint32_t>(sizeof(Entity));

        if (header.count > (cmd.size - static_cast<std::uint32_t>(sizeof(Header))) / entity_bytes)
        {
            return;
        }

        std::uint32_t cursor =
            static_cast<std::uint32_t>(sizeof(Header)) + header.count * entity_bytes;

        if (cursor > cmd.size || cmd.size - cursor < sizeof(std::uint32_t))
        {
            return;
        }

        std::uint32_t patches = 0;
        std::memcpy(&patches, raw + cursor, sizeof(patches));
        cursor += static_cast<std::uint32_t>(sizeof(std::uint32_t));

        for (std::uint32_t i = 0; i < patches; ++i)
        {
            if (cursor > cmd.size || cmd.size - cursor < 3u * sizeof(std::uint32_t))
            {
                return;
            }

            std::uint32_t record[3] = {};
            std::memcpy(record, raw + cursor, sizeof(record));
            cursor += static_cast<std::uint32_t>(sizeof(record));

            if (record[2] > cmd.size - cursor)
            {
                return;
            }

            if (i == patch_index)
            {
                note_value_fields(cursor, record[2], offsets, count);
                return;
            }

            cursor += record[2];
        }
    }

    bool CommandBuffer::read_patches(const void* payload,
                                     std::uint32_t payload_size,
                                     std::size_t offset,
                                     std::vector<World::PrefabPatch>& out,
                                     std::vector<std::byte>& storage)
    {
        std::uint32_t count = 0;

        if (offset > payload_size ||
            !read_raw(payload, payload_size, static_cast<std::uint32_t>(offset), &count, 4))
        {
            return false;
        }

        // Copy the bytes out: playback can record into this buffer and move data_.
        const auto* base = static_cast<const std::byte*>(payload);
        storage.assign(base + offset + 4, base + payload_size);
        std::size_t at = 0;
        out.resize(count);

        for (World::PrefabPatch& patch : out)
        {
            std::uint32_t record[3] = {};

            if (storage.size() - at < sizeof(record))
            {
                return false;
            }

            std::memcpy(record, storage.data() + at, sizeof(record));
            at += sizeof(record);

            if (record[1] > 0xffffu || storage.size() - at < record[2])
            {
                return false;
            }

            patch.ordinal = record[0];
            patch.type = static_cast<ComponentTypeId>(record[1]);
            patch.size = record[2];
            patch.bytes = storage.data() + at;
            at += record[2];
        }

        return at == storage.size();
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

    void CommandBuffer::record_watch(Entity entity, EntityObserverId id)
    {
        Command cmd;
        cmd.kind = EKind::Observe;
        cmd.entity = entity;
        cmd.size = static_cast<std::uint32_t>(sizeof(id));
        cmd.data_offset = append_bytes(&id, cmd.size);
        commands_.push_back(cmd);
    }

    void CommandBuffer::record_unwatch(EntityObserverId id)
    {
        Command cmd;
        cmd.kind = EKind::Unobserve;
        cmd.size = static_cast<std::uint32_t>(sizeof(id));
        cmd.data_offset = append_bytes(&id, cmd.size);
        commands_.push_back(cmd);
    }

    void CommandBuffer::set_name(Entity entity, const void* bytes, std::uint32_t size)
    {
        Command cmd;
        cmd.kind = EKind::SetName;
        cmd.entity = entity;
        cmd.size = size;

        if (size != 0)
        {
            cmd.data_offset = append_bytes(bytes, size);
        }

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

    Entity CommandBuffer::map_part_entity(Entity stored, const void* user)
    {
        const auto* part = static_cast<const PartRemap*>(user);
        return remap_part_id(stored, part->base, part->src_next, part->dest_base);
    }

    Entity CommandBuffer::map_playback_entity(Entity stored, const void* user)
    {
        if (!is_pending(stored))
        {
            return stored;
        }

        const auto* map = static_cast<const PendingRemap*>(user);

        if (map == nullptr)
        {
            return kNullEntity;
        }

        for (std::size_t i = 0; i < map->count; ++i)
        {
            if (map->pairs[i].first == stored)
            {
                return map->pairs[i].second;
            }
        }

        return kNullEntity;
    }

    void CommandBuffer::remap_tagged_fields(const Command& cmd,
                                            Entity (*map)(Entity, const void*),
                                            const void* user)
    {
        if (cmd.entity_fields == 0 || map == nullptr)
        {
            return;
        }

        if (cmd.data_offset > data_.size() ||
            static_cast<std::size_t>(cmd.size) > data_.size() - cmd.data_offset)
        {
            return;
        }

        const std::uint32_t trailer = cmd.data_offset + cmd.size;

        if (static_cast<std::size_t>(trailer) >= data_.size() ||
            data_.size() - trailer < sizeof(std::uint32_t))
        {
            return;
        }

        std::uint32_t regions = 0;
        std::memcpy(&regions, data_.data() + trailer, sizeof(regions));
        std::uint32_t cursor = trailer + static_cast<std::uint32_t>(sizeof(std::uint32_t));

        for (std::uint32_t region = 0; region < regions; ++region)
        {
            if (static_cast<std::size_t>(cursor) > data_.size() ||
                data_.size() - cursor < 3u * sizeof(std::uint32_t))
            {
                return;
            }

            std::uint32_t at = 0;
            std::uint32_t value_size = 0;
            std::uint32_t offset_count = 0;
            std::memcpy(&at, data_.data() + cursor, sizeof(at));
            std::memcpy(&value_size,
                        data_.data() + cursor + sizeof(std::uint32_t),
                        sizeof(value_size));
            std::memcpy(&offset_count,
                        data_.data() + cursor + 2u * sizeof(std::uint32_t),
                        sizeof(offset_count));
            cursor += static_cast<std::uint32_t>(3u * sizeof(std::uint32_t));
            const std::uint32_t offset_bytes =
                offset_count * static_cast<std::uint32_t>(sizeof(std::uint32_t));

            if (offset_count > 16 || static_cast<std::size_t>(cursor) > data_.size() ||
                data_.size() - cursor < offset_bytes)
            {
                return;
            }

            std::uint32_t local[16] = {};
            std::memcpy(local, data_.data() + cursor, offset_bytes);
            cursor += offset_bytes;

            if (at > cmd.size || value_size > cmd.size - at)
            {
                continue;
            }

            rewrite_entity_fields(data_.data() + cmd.data_offset + at,
                                  value_size,
                                  local,
                                  offset_count,
                                  map,
                                  user);
        }
    }

    void CommandBuffer::remap_playback_value_fields(const Command& cmd)
    {
        const PendingRemap map{realized_.data(), realized_.size()};
        remap_tagged_fields(cmd, &CommandBuffer::map_playback_entity, &map);
    }

    void CommandBuffer::remap_merged_value_fields(Command& cmd,
                                                  EntityIndex base,
                                                  EntityIndex src_next,
                                                  EntityIndex dest_base)
    {
        const PartRemap part{base, src_next, dest_base};
        remap_tagged_fields(cmd, &CommandBuffer::map_part_entity, &part);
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
