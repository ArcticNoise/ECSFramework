#pragma once

#include <ecs/ComponentTypeId.hpp>
#include <ecs/EStatus.hpp>
#include <ecs/Entity.hpp>
#include <ecs/EntityIndex.hpp>
#include <ecs/SystemId.hpp>
#include <ecs/World.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

namespace ecs
{
    namespace detail
    {
        inline constexpr EntityIndex kPendingFlag = 0x80000000u;

        [[nodiscard]] constexpr bool is_pending(Entity entity)
        {
            return (entity.index & kPendingFlag) != 0;
        }

        class CommandBuffer
        {
        public:
            Entity create(World& world);
            Entity clone_entity(World& world, Entity source);
            EStatus create_n(World& world,
                             std::uint32_t count,
                             const ComponentTypeId* types,
                             const void* const* bytes,
                             const std::uint32_t* sizes,
                             std::uint32_t type_count,
                             Entity* out);
            void destroy(Entity entity);
            void add(Entity entity, ComponentTypeId type, const void* bytes, std::uint32_t size);
            void add_span(Entity entity,
                          const ComponentTypeId* types,
                          const void* const* bytes,
                          const std::uint32_t* sizes,
                          std::uint32_t count);
            void remove(Entity entity, ComponentTypeId type);
            void remove_span(Entity entity, const ComponentTypeId* types, std::uint32_t count);
            void set_singleton(ComponentTypeId type, const void* bytes, std::uint32_t size);
            void remove_singleton(ComponentTypeId type);
            void add_relation(Entity source,
                              Entity target,
                              ComponentTypeId relation,
                              const void* payload = nullptr,
                              std::uint32_t payload_size = 0);
            void remove_relation(Entity source, Entity target, ComponentTypeId relation);
            void set_enabled(Entity entity, bool enabled);
            void array_resize(Entity entity, std::uint16_t array_id, std::uint32_t count);
            void record_watch(Entity entity, EntityObserverId id);
            void record_unwatch(EntityObserverId id);
            void set_name(Entity entity, const void* bytes, std::uint32_t size);
            EStatus instantiate(World& world,
                                std::uint32_t index,
                                std::uint32_t generation,
                                std::uint32_t count,
                                std::uint32_t extra,
                                Entity* out);
            // Adds per-call overrides to the Instantiate command just recorded.
            void patch_instantiate(const World::PrefabPatch* patches, std::uint32_t count);
            // Notes each declared Entity field of value `slot` in the command just recorded that
            // holds a pending id, so playback resolves it. Slot 0 is the value of an add, a
            // singleton set, or a relation payload; a span, create_n, or override list counts from
            // 0 in recorded order. No-op when no such field holds a pending id.
            void note_pending_fields(std::uint32_t slot, std::span<const std::uint32_t> offsets);
            void set_pending_origin(SystemId origin);

            template <typename Sink>
            EStatus playback(Sink& sink)
            {
                const EntityIndex pending_base = begin_playback();
                statuses_.assign(commands_.size(), EStatus::Internal);
                EStatus first = EStatus::Ok;

                for (std::size_t i = 0; i < commands_.size(); ++i)
                {
                    const Command& cmd = commands_[i];
                    EStatus s = EStatus::Internal;

                    if (cmd.pending_fields != 0)
                    {
                        resolve_pending_fields(cmd, pending_base);
                    }

                    switch (cmd.kind)
                    {
                    case EKind::Create:
                    {
                        const Entity real = sink.create();

                        if (real.is_null())
                        {
                            s = EStatus::CapacityExceeded;
                        }
                        else
                        {
                            bind_pending(cmd.entity, real, pending_base);
                            sink.note_pending(cmd.entity, real);
                            s = EStatus::Ok;
                        }

                        break;
                    }
                    case EKind::Destroy:
                        s = sink.destroy(remap(cmd.entity, pending_base));
                        break;
                    case EKind::Add:
                        s = sink.add(remap(cmd.entity, pending_base),
                                     cmd.type,
                                     payload(cmd),
                                     cmd.size);
                        break;
                    case EKind::AddSpan:
                    {
                        std::vector<ComponentTypeId> types;
                        std::vector<std::uint32_t> sizes;
                        std::vector<const void*> bytes;

                        if (!decode_add_span(cmd, types, sizes, bytes))
                        {
                            s = EStatus::CorruptData;
                            break;
                        }

                        s = sink.add_span(remap(cmd.entity, pending_base),
                                          types.data(),
                                          bytes.data(),
                                          sizes.data(),
                                          static_cast<std::uint32_t>(types.size()));
                        break;
                    }
                    case EKind::Remove:
                        s = sink.remove(remap(cmd.entity, pending_base), cmd.type);
                        break;
                    case EKind::RemoveSpan:
                    {
                        std::vector<ComponentTypeId> types;

                        if (!decode_remove_span(cmd, types))
                        {
                            s = EStatus::CorruptData;
                            break;
                        }

                        s = sink.remove_span(remap(cmd.entity, pending_base),
                                             types.data(),
                                             static_cast<std::uint32_t>(types.size()));
                        break;
                    }
                    case EKind::SetSingleton:
                        s = sink.set_singleton(cmd.type, payload(cmd), cmd.size);
                        break;
                    case EKind::RemoveSingleton:
                        s = sink.remove_singleton(cmd.type);
                        break;
                    case EKind::SetEnabled:
                        s = sink.set_enabled(remap(cmd.entity, pending_base), cmd.type != 0);
                        break;
                    case EKind::AddRelation:
                    {
                        Entity target{};
                        const void* bytes = payload(cmd);

                        if (bytes == nullptr || cmd.size < sizeof(Entity))
                        {
                            s = EStatus::InvalidEntity;
                        }
                        else
                        {
                            std::memcpy(&target, bytes, sizeof(Entity));
                            const std::uint32_t extra =
                                cmd.size > sizeof(Entity)
                                    ? cmd.size - static_cast<std::uint32_t>(sizeof(Entity))
                                    : 0u;
                            const void* rel_payload =
                                extra == 0 ? nullptr
                                           : static_cast<const std::byte*>(bytes) + sizeof(Entity);
                            s = sink.add_relation(remap(cmd.entity, pending_base),
                                                  remap(target, pending_base),
                                                  cmd.type,
                                                  rel_payload,
                                                  extra);
                        }

                        break;
                    }
                    case EKind::RemoveRelation:
                    {
                        Entity target{};
                        const void* bytes = payload(cmd);

                        if (bytes == nullptr || cmd.size < sizeof(Entity))
                        {
                            s = EStatus::InvalidEntity;
                        }
                        else
                        {
                            std::memcpy(&target, bytes, sizeof(Entity));
                            s = sink.remove_relation(remap(cmd.entity, pending_base),
                                                     remap(target, pending_base),
                                                     cmd.type);
                        }

                        break;
                    }
                    case EKind::Clone:
                    {
                        Entity pending{};
                        const void* bytes = payload(cmd);

                        if (bytes == nullptr || cmd.size < sizeof(Entity))
                        {
                            s = EStatus::CorruptData;
                            break;
                        }

                        std::memcpy(&pending, bytes, sizeof(Entity));
                        Entity real{};
                        s = sink.clone_entity(remap(cmd.entity, pending_base), real);

                        if (s == EStatus::Ok && !real.is_null())
                        {
                            bind_pending(pending, real, pending_base);
                            sink.note_pending(pending, real);
                        }
                        else if (s == EStatus::Ok)
                        {
                            s = EStatus::CapacityExceeded;
                        }

                        break;
                    }
                    case EKind::CreateN:
                    {
                        struct Header
                        {
                            std::uint32_t count = 0;
                            std::uint32_t type_count = 0;
                        };
                        Header header{};
                        std::vector<Entity> pendings;
                        const void* bytes = payload(cmd);

                        if (!read_raw(bytes, cmd.size, 0, &header, sizeof(Header)) ||
                            header.count == 0 ||
                            !read_entities(bytes, cmd.size, sizeof(Header), header.count, pendings))
                        {
                            s = EStatus::CorruptData;
                            break;
                        }

                        std::vector<ComponentTypeId> types(header.type_count);
                        std::vector<std::uint32_t> sizes(header.type_count);
                        std::vector<const void*> values(header.type_count);
                        std::uint32_t offset = static_cast<std::uint32_t>(
                            sizeof(Header) + pendings.size() * sizeof(Entity));
                        bool decoded = true;

                        for (std::uint32_t t = 0; t < header.type_count; ++t)
                        {
                            if (!read_raw(bytes,
                                          cmd.size,
                                          offset,
                                          &types[t],
                                          sizeof(ComponentTypeId)))
                            {
                                decoded = false;
                                break;
                            }

                            offset += static_cast<std::uint32_t>(sizeof(ComponentTypeId));

                            if (!read_raw(bytes,
                                          cmd.size,
                                          offset,
                                          &sizes[t],
                                          sizeof(std::uint32_t)))
                            {
                                decoded = false;
                                break;
                            }

                            offset += static_cast<std::uint32_t>(sizeof(std::uint32_t));

                            if (offset > cmd.size || sizes[t] > cmd.size - offset)
                            {
                                decoded = false;
                                break;
                            }

                            values[t] = sizes[t] == 0
                                            ? nullptr
                                            : static_cast<const std::byte*>(bytes) + offset;
                            offset += sizes[t];
                        }

                        if (!decoded)
                        {
                            s = EStatus::CorruptData;
                            break;
                        }

                        std::vector<Entity> real(header.count);
                        s = sink.create_n(header.count,
                                          real.data(),
                                          header.type_count == 0 ? nullptr : types.data(),
                                          header.type_count == 0 ? nullptr : values.data(),
                                          header.type_count == 0 ? nullptr : sizes.data(),
                                          header.type_count);

                        if (s == EStatus::Ok)
                        {
                            for (std::uint32_t n = 0; n < header.count; ++n)
                            {
                                bind_pending(pendings[n], real[n], pending_base);
                                sink.note_pending(pendings[n], real[n]);
                            }
                        }

                        break;
                    }
                    case EKind::ArrayResize:
                    {
                        std::uint32_t count = 0;

                        if (cmd.size != sizeof(count) ||
                            !read_raw(payload(cmd), cmd.size, 0, &count, sizeof(count)))
                        {
                            s = EStatus::CorruptData;
                            break;
                        }

                        s = sink.array_resize(remap(cmd.entity, pending_base), cmd.type, count);
                        break;
                    }
                    case EKind::Instantiate:
                    {
                        struct Header
                        {
                            std::uint32_t index = 0;
                            std::uint32_t generation = 0;
                            std::uint32_t count = 0;
                        };
                        Header header{};
                        std::vector<Entity> pendings;
                        std::vector<World::PrefabPatch> patches;
                        std::vector<std::byte> patch_bytes;
                        const void* bytes = payload(cmd);

                        if (!read_raw(bytes, cmd.size, 0, &header, sizeof(Header)) ||
                            header.count == 0 ||
                            !read_entities(bytes,
                                           cmd.size,
                                           sizeof(Header),
                                           header.count,
                                           pendings) ||
                            (cmd.type != 0 &&
                             !read_patches(bytes,
                                           cmd.size,
                                           sizeof(Header) + header.count * sizeof(Entity),
                                           patches,
                                           patch_bytes)))
                        {
                            s = EStatus::CorruptData;
                            break;
                        }

                        for (Entity pending : pendings)
                        {
                            Entity real{};
                            const EStatus step =
                                sink.instantiate_prefab(header.index,
                                                        header.generation,
                                                        real,
                                                        patches.data(),
                                                        static_cast<std::uint32_t>(patches.size()));

                            if (step != EStatus::Ok || real.is_null())
                            {
                                s = step == EStatus::Ok ? EStatus::CapacityExceeded : step;
                                break;
                            }

                            bind_pending(pending, real, pending_base);
                            sink.note_pending(pending, real);
                            s = EStatus::Ok;
                        }

                        break;
                    }
                    case EKind::Observe:
                    {
                        EntityObserverId id{};

                        if (cmd.size != sizeof(id) ||
                            !read_raw(payload(cmd), cmd.size, 0, &id, sizeof(id)))
                        {
                            s = EStatus::CorruptData;
                            break;
                        }

                        s = sink.watch_activate(remap(cmd.entity, pending_base), id);
                        break;
                    }
                    case EKind::Unobserve:
                    {
                        EntityObserverId id{};

                        if (cmd.size != sizeof(id) ||
                            !read_raw(payload(cmd), cmd.size, 0, &id, sizeof(id)))
                        {
                            s = EStatus::CorruptData;
                            break;
                        }

                        s = sink.watch_release(id);
                        break;
                    }
                    case EKind::SetName:
                        s = sink.set_name(remap(cmd.entity, pending_base),
                                          cmd.size == 0 ? nullptr : payload(cmd),
                                          cmd.size);
                        break;
                    }

                    statuses_[i] = s;

                    if (s != EStatus::Ok && first == EStatus::Ok)
                    {
                        first = s;
                    }
                }

                return first;
            }

            [[nodiscard]] std::size_t size() const;
            [[nodiscard]] EStatus status_at(std::size_t index) const;
            void clear();
            [[nodiscard]] EntityIndex pending_cursor() const
            {
                return next_pending_;
            }
            [[nodiscard]] EntityIndex pending_creates() const
            {
                return pending_creates_;
            }
            [[nodiscard]] SystemId pending_origin() const
            {
                return origin_;
            }

        private:
            enum class EKind : std::uint8_t
            {
                Create,
                Destroy,
                Add,
                AddSpan,
                Remove,
                RemoveSpan,
                SetSingleton,
                RemoveSingleton,
                AddRelation,
                RemoveRelation,
                Instantiate,
                Clone,
                CreateN,
                SetEnabled,
                ArrayResize,
                Observe,
                Unobserve,
                SetName,
            };

            struct Command
            {
                EKind kind = EKind::Create;
                // Set when a trailer after the payload lists Entity fields recorded holding a
                // pending id. It sits in the padding after kind, so Command and Impl keep their
                // size.
                std::uint8_t pending_fields = 0;
                Entity entity{};
                ComponentTypeId type = 0;
                std::uint32_t size = 0;
                std::uint32_t data_offset = 0;
            };

            static_assert(sizeof(Command) == 24);

            std::uint32_t append_bytes(const void* bytes, std::uint32_t size);
            [[nodiscard]] const void* payload(const Command& cmd) const;
            static void append_raw(std::vector<std::byte>& blob,
                                   const void* data,
                                   std::uint32_t size);
            [[nodiscard]] static bool read_raw(const void* payload,
                                               std::uint32_t payload_size,
                                               std::uint32_t offset,
                                               void* out,
                                               std::uint32_t size);
            [[nodiscard]] static bool read_entities(const void* payload,
                                                    std::uint32_t payload_size,
                                                    std::uint32_t offset,
                                                    std::uint32_t count,
                                                    std::vector<Entity>& out);
            [[nodiscard]] bool decode_add_span(const Command& cmd,
                                               std::vector<ComponentTypeId>& types,
                                               std::vector<std::uint32_t>& sizes,
                                               std::vector<const void*>& bytes) const;
            [[nodiscard]] bool decode_remove_span(const Command& cmd,
                                                  std::vector<ComponentTypeId>& types) const;
            [[nodiscard]] EntityIndex begin_playback();
            void bind_pending(Entity pending, Entity real, EntityIndex pending_base);
            [[nodiscard]] Entity remap(Entity entity, EntityIndex pending_base) const;
            [[nodiscard]] bool last_value(std::uint32_t slot,
                                          std::uint32_t& at,
                                          std::uint32_t& size) const;
            void resolve_pending_fields(const Command& cmd, EntityIndex pending_base);
            void renumber_pending_fields(const Command& cmd,
                                         EntityIndex base,
                                         EntityIndex src_next,
                                         EntityIndex dest_base);
            template <typename Map>
            void map_pending_fields(const Command& cmd, Map map);
            [[nodiscard]] static bool read_patches(const void* payload,
                                                   std::uint32_t payload_size,
                                                   std::size_t offset,
                                                   std::vector<World::PrefabPatch>& out,
                                                   std::vector<std::byte>& storage);

            std::vector<Command> commands_;
            std::vector<std::byte> data_;
            std::vector<EStatus> statuses_;
            // `first` is the realized entity at raw id minus the playback base, or null when
            // that id was not realized. The element stays a pair so this member's type does
            // not change.
            std::vector<std::pair<Entity, Entity>> realized_;
            SystemId origin_ = 0;
            EntityIndex next_pending_ = 1;
            EntityIndex pending_creates_ = 0;

            [[nodiscard]] static Entity remap_part_id(Entity entity,
                                                      EntityIndex base,
                                                      EntityIndex src_next,
                                                      EntityIndex dest_base)
            {
                if (!is_pending(entity))
                {
                    return entity;
                }

                const EntityIndex raw = entity.index & ~kPendingFlag;

                if (raw < base || raw >= src_next)
                {
                    return entity;
                }

                entity.index = kPendingFlag | (dest_base + (raw - base));
                return entity;
            }

            void remap_part_payload(Command& cmd,
                                    EntityIndex base,
                                    EntityIndex src_next,
                                    EntityIndex dest_base)
            {
                if (cmd.size < sizeof(Entity) || cmd.data_offset >= data_.size())
                {
                    return;
                }

                std::byte* bytes = data_.data() + cmd.data_offset;

                if (cmd.kind == EKind::Clone || cmd.kind == EKind::AddRelation ||
                    cmd.kind == EKind::RemoveRelation)
                {
                    Entity stored{};
                    std::memcpy(&stored, bytes, sizeof(Entity));
                    stored = remap_part_id(stored, base, src_next, dest_base);
                    std::memcpy(bytes, &stored, sizeof(Entity));
                    return;
                }

                if (cmd.kind != EKind::CreateN && cmd.kind != EKind::Instantiate)
                {
                    return;
                }

                std::uint32_t count = 0;
                std::uint32_t header = 0;

                if (cmd.kind == EKind::CreateN)
                {
                    struct Header
                    {
                        std::uint32_t count = 0;
                        std::uint32_t type_count = 0;
                    };
                    Header decoded{};

                    if (cmd.size < sizeof(Header))
                    {
                        return;
                    }

                    std::memcpy(&decoded, bytes, sizeof(Header));
                    count = decoded.count;
                    header = static_cast<std::uint32_t>(sizeof(Header));
                }
                else
                {
                    struct Header
                    {
                        std::uint32_t index = 0;
                        std::uint32_t generation = 0;
                        std::uint32_t count = 0;
                    };
                    Header decoded{};

                    if (cmd.size < sizeof(Header))
                    {
                        return;
                    }

                    std::memcpy(&decoded, bytes, sizeof(Header));
                    count = decoded.count;
                    header = static_cast<std::uint32_t>(sizeof(Header));
                }

                if (count == 0)
                {
                    return;
                }

                const std::uint32_t bytes_needed =
                    header + count * static_cast<std::uint32_t>(sizeof(Entity));

                if (bytes_needed > cmd.size || cmd.data_offset > data_.size() ||
                    bytes_needed > data_.size() - cmd.data_offset)
                {
                    return;
                }

                for (std::uint32_t i = 0; i < count; ++i)
                {
                    Entity stored{};
                    std::byte* slot = bytes + header + static_cast<std::size_t>(i) * sizeof(Entity);
                    std::memcpy(&stored, slot, sizeof(Entity));
                    stored = remap_part_id(stored, base, src_next, dest_base);
                    std::memcpy(slot, &stored, sizeof(Entity));
                }
            }

        public:
            void arm_part(EntityIndex base, EntityIndex already_pending)
            {
                next_pending_ = base == 0 ? static_cast<EntityIndex>(1) : base;
                pending_creates_ = already_pending;
            }

            void take_from(CommandBuffer& src, EntityIndex base, EntityIndex already_pending)
            {
                const EntityIndex src_next = src.next_pending_;
                const EntityIndex local_count = src_next > base ? src_next - base : 0;
                const EntityIndex created = src.pending_creates_ > already_pending
                                                ? src.pending_creates_ - already_pending
                                                : 0;

                if (!src.commands_.empty())
                {
                    const auto shift = static_cast<std::uint32_t>(data_.size());
                    const EntityIndex dest_base = next_pending_;
                    data_.insert(data_.end(), src.data_.begin(), src.data_.end());

                    for (Command cmd : src.commands_)
                    {
                        if (cmd.size != 0)
                        {
                            cmd.data_offset += shift;
                        }

                        cmd.entity = remap_part_id(cmd.entity, base, src_next, dest_base);
                        commands_.push_back(cmd);
                        remap_part_payload(commands_.back(), base, src_next, dest_base);

                        if (cmd.pending_fields != 0)
                        {
                            renumber_pending_fields(cmd, base, src_next, dest_base);
                        }
                    }

                    pending_creates_ += created;
                    next_pending_ += local_count;
                }

                src.clear();
                src.next_pending_ = 1;
            }
        };
    } // namespace detail

    class World::Commands : public detail::CommandBuffer
    {
    };
} // namespace ecs
