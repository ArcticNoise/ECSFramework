#include "command_buffer.hpp"

#include <ecs/World.hpp>

#include <cstring>
#include <vector>

namespace
{
    // Finds value `slot` in a run of {header, bytes} records whose u32 size sits at `size_at`.
    bool find_record(const std::byte* data,
                     std::size_t cursor,
                     std::size_t end,
                     std::size_t size_at,
                     std::size_t header,
                     std::uint32_t slot,
                     std::uint32_t& at,
                     std::uint32_t& size)
    {
        for (std::uint32_t i = 0; i <= slot; ++i)
        {
            if (cursor > end || end - cursor < header)
            {
                return false;
            }

            std::uint32_t bytes = 0;
            std::memcpy(&bytes, data + cursor + size_at, sizeof(bytes));
            cursor += header;

            if (end - cursor < bytes)
            {
                return false;
            }

            if (i == slot)
            {
                at = static_cast<std::uint32_t>(cursor);
                size = bytes;
                return true;
            }

            cursor += bytes;
        }

        return false;
    }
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
        // then the bytes. remap_part_payload (world_parallel.cpp) only walks the ids before it.
        // note_pending_fields may add a trailer after this list.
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

    bool CommandBuffer::last_value(std::uint32_t slot, std::uint32_t& at, std::uint32_t& size) const
    {
        if (commands_.empty())
        {
            return false;
        }

        const Command& cmd = commands_.back();
        const std::size_t begin = cmd.data_offset;
        const std::size_t end = begin + cmd.size;
        constexpr std::size_t kEntity = sizeof(Entity);
        constexpr std::size_t kRecord = sizeof(ComponentTypeId) + sizeof(std::uint32_t);

        if (cmd.size == 0 || end > data_.size())
        {
            return false;
        }

        std::uint32_t count = 0;

        switch (cmd.kind)
        {
        case EKind::Add:
        case EKind::SetSingleton:
            at = cmd.data_offset;
            size = cmd.size;
            return slot == 0;
        case EKind::AddRelation:
            at = cmd.data_offset + static_cast<std::uint32_t>(kEntity);
            size = cmd.size - static_cast<std::uint32_t>(kEntity);
            return slot == 0 && cmd.size > kEntity;
        case EKind::AddSpan:
            return find_record(data_.data(),
                               begin + sizeof(std::uint32_t),
                               end,
                               sizeof(ComponentTypeId),
                               kRecord,
                               slot,
                               at,
                               size);
        case EKind::CreateN:
            // u32 count, u32 type_count, count pending ids, then the type records.
            return read_raw(data_.data() + begin, cmd.size, 0, &count, sizeof(count)) &&
                   find_record(data_.data(),
                               begin + 2 * sizeof(std::uint32_t) + count * kEntity,
                               end,
                               sizeof(ComponentTypeId),
                               kRecord,
                               slot,
                               at,
                               size);
        case EKind::Instantiate:
            // u32 index, generation, count, count pending ids, then patch_instantiate's u32 count
            // and {ordinal, type, size} records.
            return cmd.type == 1 &&
                   read_raw(data_.data() + begin,
                            cmd.size,
                            2 * sizeof(std::uint32_t),
                            &count,
                            sizeof(count)) &&
                   find_record(data_.data(),
                               begin + 4 * sizeof(std::uint32_t) + count * kEntity,
                               end,
                               2 * sizeof(std::uint32_t),
                               3 * sizeof(std::uint32_t),
                               slot,
                               at,
                               size);
        default:
            return false;
        }
    }

    void CommandBuffer::note_pending_fields(std::uint32_t slot,
                                            std::span<const std::uint32_t> offsets)
    {
        // Trailer after the payload, outside cmd.size: u32 count, then each field's offset from
        // data_offset. Recording appends at the end of data_, so the trailer is last here.
        std::uint32_t at = 0;
        std::uint32_t size = 0;

        if (offsets.empty() || !last_value(slot, at, size))
        {
            return;
        }

        Command& cmd = commands_.back();
        const std::uint32_t trailer = cmd.data_offset + cmd.size;

        if (cmd.pending_fields == 0 && data_.size() != trailer)
        {
            return;
        }

        constexpr auto kEntity = static_cast<std::uint32_t>(sizeof(Entity));

        for (const std::uint32_t offset : offsets)
        {
            if (size < kEntity || offset > size - kEntity)
            {
                continue;
            }

            Entity stored{};
            std::memcpy(&stored, data_.data() + at + offset, sizeof(Entity));

            if (!is_pending(stored))
            {
                continue;
            }

            if (cmd.pending_fields == 0)
            {
                const std::uint32_t none = 0;
                append_raw(data_, &none, sizeof(none));
                cmd.pending_fields = 1;
            }

            std::uint32_t count = 0;
            std::memcpy(&count, data_.data() + trailer, sizeof(count));
            ++count;
            std::memcpy(data_.data() + trailer, &count, sizeof(count));
            const std::uint32_t field = at + offset - cmd.data_offset;
            append_raw(data_, &field, sizeof(field));
        }
    }

    template <typename Map>
    void CommandBuffer::map_pending_fields(const Command& cmd, Map map)
    {
        const std::size_t trailer = static_cast<std::size_t>(cmd.data_offset) + cmd.size;

        if (cmd.size < sizeof(Entity) || trailer > data_.size() ||
            data_.size() - trailer < sizeof(std::uint32_t))
        {
            return;
        }

        std::uint32_t count = 0;
        std::memcpy(&count, data_.data() + trailer, sizeof(count));

        if (count > (data_.size() - trailer - sizeof(count)) / sizeof(std::uint32_t))
        {
            return;
        }

        for (std::uint32_t k = 0; k < count; ++k)
        {
            std::uint32_t field = 0;
            std::memcpy(&field,
                        data_.data() + trailer + sizeof(count) + k * sizeof(field),
                        sizeof(field));

            if (field > cmd.size - sizeof(Entity))
            {
                continue;
            }

            std::byte* bytes = data_.data() + cmd.data_offset + field;
            Entity stored{};
            std::memcpy(&stored, bytes, sizeof(Entity));

            if (is_pending(stored))
            {
                const Entity mapped = map(stored);
                std::memcpy(bytes, &mapped, sizeof(Entity));
            }
        }
    }

    void CommandBuffer::resolve_pending_fields(const Command& cmd, EntityIndex pending_base)
    {
        // A pending id this buffer never realized (dropped create, or another system's id)
        // becomes null rather than a stale bit pattern.
        map_pending_fields(cmd,
                           [this, pending_base](Entity stored)
                           {
                               const Entity real = remap(stored, pending_base);
                               return is_pending(real) ? kNullEntity : real;
                           });
    }

    void CommandBuffer::renumber_pending_fields(const Command& cmd,
                                                EntityIndex base,
                                                EntityIndex src_next,
                                                EntityIndex dest_base)
    {
        map_pending_fields(cmd,
                           [=](Entity stored)
                           {
                               return remap_part_id(stored, base, src_next, dest_base);
                           });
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

    EntityIndex CommandBuffer::begin_playback()
    {
        // No create was recorded, so no pending id can resolve. Skip the command walk.
        if (pending_creates_ == 0)
        {
            realized_.clear();
            return next_pending_;
        }

        // Issued ids are a dense range ending at next_pending_. The base is the lowest raw
        // id a create in this buffer actually recorded, so a later recording does not index
        // every id since the buffer was constructed.
        EntityIndex base = next_pending_;

        for (const Command& cmd : commands_)
        {
            Entity issued{};

            if (cmd.kind == EKind::Create || cmd.kind == EKind::CreateN ||
                cmd.kind == EKind::Instantiate)
            {
                issued = cmd.entity;
            }
            else if (cmd.kind == EKind::Clone)
            {
                if (cmd.size < sizeof(Entity) ||
                    static_cast<std::size_t>(cmd.data_offset) + sizeof(Entity) > data_.size())
                {
                    continue;
                }

                std::memcpy(&issued, data_.data() + cmd.data_offset, sizeof(issued));
            }
            else
            {
                continue;
            }

            if (!is_pending(issued))
            {
                continue;
            }

            const EntityIndex raw = issued.index & ~kPendingFlag;

            if (raw < base)
            {
                base = raw;
            }
        }

        const EntityIndex span = next_pending_ > base ? next_pending_ - base : 0;
        realized_.assign(static_cast<std::size_t>(span), std::pair<Entity, Entity>{});
        return base;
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

    void CommandBuffer::bind_pending(Entity pending, Entity real, EntityIndex pending_base)
    {
        const EntityIndex raw = pending.index & ~kPendingFlag;

        if (real.is_null() || raw < pending_base)
        {
            return;
        }

        const EntityIndex slot = raw - pending_base;

        if (static_cast<std::size_t>(slot) >= realized_.size())
        {
            return;
        }

        realized_[slot].first = real;
    }

    Entity CommandBuffer::remap(Entity entity, EntityIndex pending_base) const
    {
        // Ids issued by this buffer store origin_ as their generation. Another system's
        // id can share the raw index; the generation check keeps it unresolved.
        if (!is_pending(entity) || entity.generation != static_cast<EntityGeneration>(origin_))
        {
            return entity;
        }

        const EntityIndex raw = entity.index & ~kPendingFlag;

        if (raw < pending_base)
        {
            return entity;
        }

        const EntityIndex slot = raw - pending_base;

        if (static_cast<std::size_t>(slot) >= realized_.size())
        {
            return entity;
        }

        const Entity real = realized_[slot].first;

        if (real.is_null())
        {
            return entity;
        }

        return real;
    }

    static_assert(sizeof(CommandBuffer) ==
                  ((4 * sizeof(std::vector<Entity>) + sizeof(SystemId) + 2 * sizeof(EntityIndex) +
                    alignof(std::vector<Entity>) - 1) /
                   alignof(std::vector<Entity>)) *
                      alignof(std::vector<Entity>));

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
