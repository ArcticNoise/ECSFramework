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
            void add_relation(Entity source, Entity target, ComponentTypeId relation);
            void remove_relation(Entity source, Entity target, ComponentTypeId relation);
            EStatus instantiate(World& world,
                                std::uint32_t index,
                                std::uint32_t generation,
                                std::uint32_t count,
                                std::uint32_t extra,
                                Entity* out);
            void set_pending_origin(SystemId origin);

            template <typename Sink>
            EStatus playback(Sink& sink)
            {
                realized_.clear();
                statuses_.assign(commands_.size(), EStatus::Internal);
                EStatus first = EStatus::Ok;

                for (std::size_t i = 0; i < commands_.size(); ++i)
                {
                    const Command& cmd = commands_[i];
                    EStatus s = EStatus::Internal;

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
                            realized_.push_back({cmd.entity, real});
                            sink.note_pending(cmd.entity, real);
                            s = EStatus::Ok;
                        }

                        break;
                    }
                    case EKind::Destroy:
                        s = sink.destroy(remap(cmd.entity));
                        break;
                    case EKind::Add:
                        s = sink.add(remap(cmd.entity), cmd.type, payload(cmd), cmd.size);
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

                        s = sink.add_span(remap(cmd.entity),
                                          types.data(),
                                          bytes.data(),
                                          sizes.data(),
                                          static_cast<std::uint32_t>(types.size()));
                        break;
                    }
                    case EKind::Remove:
                        s = sink.remove(remap(cmd.entity), cmd.type);
                        break;
                    case EKind::RemoveSpan:
                    {
                        std::vector<ComponentTypeId> types;

                        if (!decode_remove_span(cmd, types))
                        {
                            s = EStatus::CorruptData;
                            break;
                        }

                        s = sink.remove_span(remap(cmd.entity),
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
                            s = sink.add_relation(remap(cmd.entity), remap(target), cmd.type);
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
                            s = sink.remove_relation(remap(cmd.entity), remap(target), cmd.type);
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
                        s = sink.clone_entity(remap(cmd.entity), real);

                        if (s == EStatus::Ok && !real.is_null())
                        {
                            realized_.push_back({pending, real});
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
                        const void* bytes = payload(cmd);

                        if (bytes == nullptr || cmd.size < sizeof(Header))
                        {
                            s = EStatus::CorruptData;
                            break;
                        }

                        std::memcpy(&header, bytes, sizeof(Header));
                        const std::size_t pending_bytes =
                            static_cast<std::size_t>(header.count) * sizeof(Entity);

                        if (header.count == 0 || cmd.size < sizeof(Header) + pending_bytes)
                        {
                            s = EStatus::CorruptData;
                            break;
                        }

                        std::vector<Entity> pendings(header.count);
                        std::memcpy(pendings.data(),
                                    static_cast<const std::byte*>(bytes) + sizeof(Header),
                                    pending_bytes);
                        std::vector<ComponentTypeId> types(header.type_count);
                        std::vector<std::uint32_t> sizes(header.type_count);
                        std::vector<const void*> values(header.type_count);
                        const auto* cursor =
                            static_cast<const std::byte*>(bytes) + sizeof(Header) + pending_bytes;
                        const auto* end = static_cast<const std::byte*>(bytes) +
                                          static_cast<std::size_t>(cmd.size);
                        bool decoded = true;

                        for (std::uint32_t t = 0; t < header.type_count; ++t)
                        {
                            if (static_cast<std::size_t>(end - cursor) <
                                sizeof(ComponentTypeId) + sizeof(std::uint32_t))
                            {
                                decoded = false;
                                break;
                            }

                            std::memcpy(&types[t], cursor, sizeof(ComponentTypeId));
                            cursor += sizeof(ComponentTypeId);
                            std::memcpy(&sizes[t], cursor, sizeof(std::uint32_t));
                            cursor += sizeof(std::uint32_t);

                            if (static_cast<std::size_t>(end - cursor) < sizes[t])
                            {
                                decoded = false;
                                break;
                            }

                            values[t] = sizes[t] == 0 ? nullptr : cursor;
                            cursor += sizes[t];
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
                                realized_.push_back({pendings[n], real[n]});
                                sink.note_pending(pendings[n], real[n]);
                            }
                        }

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
                        const void* bytes = payload(cmd);

                        if (bytes == nullptr || cmd.size < sizeof(Header))
                        {
                            s = EStatus::CorruptData;
                            break;
                        }

                        std::memcpy(&header, bytes, sizeof(Header));
                        const auto* pendings = reinterpret_cast<const Entity*>(
                            static_cast<const std::byte*>(bytes) + sizeof(Header));
                        const std::uint32_t bytes_needed = static_cast<std::uint32_t>(
                            sizeof(Header) + header.count * sizeof(Entity));

                        if (header.count == 0 || cmd.size < bytes_needed)
                        {
                            s = EStatus::CorruptData;
                            break;
                        }

                        for (std::uint32_t n = 0; n < header.count; ++n)
                        {
                            Entity real{};
                            const EStatus step =
                                sink.instantiate_prefab(header.index, header.generation, real);

                            if (step != EStatus::Ok || real.is_null())
                            {
                                s = step == EStatus::Ok ? EStatus::CapacityExceeded : step;
                                break;
                            }

                            Entity pending{};
                            std::memcpy(&pending,
                                        static_cast<const std::byte*>(bytes) + sizeof(Header) +
                                            n * sizeof(Entity),
                                        sizeof(Entity));
                            realized_.push_back({pending, real});
                            sink.note_pending(pending, real);
                            s = EStatus::Ok;
                        }

                        static_cast<void>(pendings);
                        break;
                    }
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
            };

            struct Command
            {
                EKind kind = EKind::Create;
                Entity entity{};
                ComponentTypeId type = 0;
                std::uint32_t size = 0;
                std::uint32_t data_offset = 0;
            };

            std::uint32_t append_bytes(const void* bytes, std::uint32_t size);
            [[nodiscard]] const void* payload(const Command& cmd) const;
            [[nodiscard]] bool decode_add_span(const Command& cmd,
                                               std::vector<ComponentTypeId>& types,
                                               std::vector<std::uint32_t>& sizes,
                                               std::vector<const void*>& bytes) const;
            [[nodiscard]] bool decode_remove_span(const Command& cmd,
                                                  std::vector<ComponentTypeId>& types) const;
            [[nodiscard]] Entity remap(Entity entity) const;

            std::vector<Command> commands_;
            std::vector<std::byte> data_;
            std::vector<EStatus> statuses_;
            std::vector<std::pair<Entity, Entity>> realized_;
            SystemId origin_ = 0;
            EntityIndex next_pending_ = 1;
            EntityIndex pending_creates_ = 0;
        };
    } // namespace detail

    class World::Commands : public detail::CommandBuffer
    {
    };
} // namespace ecs
