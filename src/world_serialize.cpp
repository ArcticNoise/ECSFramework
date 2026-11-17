#include "world_impl.hpp"

#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>

namespace
{
    constexpr std::uint32_t kMagic = 0x31534345u;
    constexpr std::uint32_t kVersion1 = 1;
    constexpr std::uint32_t kVersion2 = 2;
    constexpr std::uint32_t kVersion3 = 3;
    constexpr std::uint32_t kVersion4 = 4;
    constexpr std::uint32_t kVersion5 = 5;

    struct SavedNameRec
    {
        ecs::Entity entity{};
        std::string text;
    };

    struct SavedArrayBlob
    {
        std::string name;
        ecs::Entity entity{};
        std::uint32_t count = 0;
        std::vector<std::byte> bytes;
    };
    constexpr std::uint32_t kFlagPool = 1u;
    constexpr std::uint32_t kMaxName = 4096;
    constexpr std::uint32_t kMaxBlobField = 16u * 1024u * 1024u;

    struct Writer
    {
        std::vector<std::byte> bytes;

        void u8(std::uint8_t value)
        {
            bytes.push_back(static_cast<std::byte>(value));
        }

        void u16(std::uint16_t value)
        {
            const auto* ptr = reinterpret_cast<const std::byte*>(&value);
            bytes.insert(bytes.end(), ptr, ptr + sizeof(value));
        }

        void u32(std::uint32_t value)
        {
            const auto* ptr = reinterpret_cast<const std::byte*>(&value);
            bytes.insert(bytes.end(), ptr, ptr + sizeof(value));
        }

        void raw(const void* data, std::uint32_t size)
        {
            if (data == nullptr || size == 0)
            {
                return;
            }

            const auto* ptr = static_cast<const std::byte*>(data);
            bytes.insert(bytes.end(), ptr, ptr + size);
        }
    };

    struct Reader
    {
        const std::byte* data = nullptr;
        std::size_t size = 0;
        std::size_t at = 0;
        bool ok = true;

        [[nodiscard]] std::size_t left() const
        {
            return at < size ? size - at : 0;
        }

        [[nodiscard]] bool take(void* dst, std::size_t n)
        {
            if (!ok || n > left())
            {
                ok = false;
                return false;
            }

            if (n != 0 && dst != nullptr)
            {
                std::memcpy(dst, data + at, n);
            }

            at += n;
            return ok;
        }

        [[nodiscard]] std::uint8_t u8()
        {
            std::uint8_t value = 0;
            static_cast<void>(take(&value, sizeof(value)));
            return value;
        }

        [[nodiscard]] std::uint16_t u16()
        {
            std::uint16_t value = 0;
            static_cast<void>(take(&value, sizeof(value)));
            return value;
        }

        [[nodiscard]] std::uint32_t u32()
        {
            std::uint32_t value = 0;
            static_cast<void>(take(&value, sizeof(value)));
            return value;
        }
    };

    struct DirEntry
    {
        std::string name;
        std::uint32_t size = 0;
        ecs::ComponentTypeId id = 0;
        bool singleton = false;
        bool found = false;
    };

    struct Field
    {
        std::uint16_t dir = 0;
        std::vector<std::byte> bytes;
    };

    struct EntRec
    {
        ecs::Entity entity{};
        std::vector<Field> fields;
        bool enabled = true;
    };

    struct SlotRec
    {
        ecs::EntityIndex index = 0;
        ecs::EntityGeneration generation = 0;
        bool alive = false;
    };

    struct RelRec
    {
        std::string name;
        std::uint16_t relation = 0;
        ecs::Entity source{};
        ecs::Entity target{};
        std::vector<std::byte> payload;
    };

    struct SingRec
    {
        std::uint16_t dir = 0;
        std::vector<std::byte> bytes;
    };

    [[nodiscard]] bool contains_entity(const std::vector<ecs::Entity>& entities, ecs::Entity entity)
    {
        return std::binary_search(entities.begin(), entities.end(), entity);
    }

    [[nodiscard]] bool count_fits(std::uint32_t count, std::uint32_t min_bytes, std::size_t left)
    {
        if (min_bytes == 0)
        {
            return false;
        }

        return static_cast<std::size_t>(count) <= left / min_bytes;
    }

    ecs::EStatus encode_component(Writer& out,
                                  std::uint32_t size,
                                  const void* src,
                                  const ecs::ComponentSerializer* serializer)
    {
        if (serializer == nullptr || serializer->write == nullptr)
        {
            out.u32(size);
            out.raw(src, size);
            return ecs::EStatus::Ok;
        }

        std::vector<std::byte> buffer(size == 0 ? 1 : size);
        std::uint32_t written = 0;
        ecs::EStatus status = serializer->write(src,
                                                buffer.data(),
                                                static_cast<std::uint32_t>(buffer.size()),
                                                &written,
                                                serializer->user);

        if (status == ecs::EStatus::CapacityExceeded && written > buffer.size() &&
            written <= kMaxBlobField)
        {
            buffer.resize(written);
            status = serializer->write(src, buffer.data(), written, &written, serializer->user);
        }

        if (status != ecs::EStatus::Ok || written > buffer.size())
        {
            return status == ecs::EStatus::Ok ? ecs::EStatus::CorruptData : status;
        }

        out.u32(written);
        out.raw(buffer.data(), written);
        return ecs::EStatus::Ok;
    }

    ecs::EStatus decode_component(std::uint32_t size,
                                  const std::vector<std::byte>& bytes,
                                  std::vector<std::byte>& dst,
                                  const ecs::ComponentSerializer* serializer)
    {
        dst.assign(size, std::byte{0});

        if (serializer == nullptr || serializer->read == nullptr)
        {
            if (size == 0)
            {
                if (bytes.size() > 1)
                {
                    return ecs::EStatus::CorruptData;
                }

                return ecs::EStatus::Ok;
            }

            if (bytes.size() != size)
            {
                return ecs::EStatus::CorruptData;
            }

            std::memcpy(dst.data(), bytes.data(), size);
            return ecs::EStatus::Ok;
        }

        std::uint32_t consumed = 0;
        const ecs::EStatus status = serializer->read(bytes.data(),
                                                     static_cast<std::uint32_t>(bytes.size()),
                                                     dst.data(),
                                                     &consumed,
                                                     serializer->user);

        if (status != ecs::EStatus::Ok || consumed != bytes.size())
        {
            return status == ecs::EStatus::Ok ? ecs::EStatus::CorruptData : status;
        }

        return ecs::EStatus::Ok;
    }

    [[nodiscard]] const void* tag_src(const ecs::detail::ComponentRegistry::TypeInfo& info)
    {
        if (info.presence != nullptr)
        {
            return info.presence;
        }

        return ecs::detail::empty_component_sentinel();
    }
} // namespace

namespace ecs
{
    const ComponentSerializer* World::serializer_for(ComponentTypeId id) const
    {
        if (id >= impl_->components_.type_count())
        {
            return nullptr;
        }

        const void* key = impl_->components_.key_at(id);

        for (const Impl::SerializerEntry& entry : impl_->serializers_)
        {
            if (entry.key == key)
            {
                return &entry.serializer;
            }
        }

        return nullptr;
    }

    EStatus World::set_serializer_impl(const void* key, const ComponentSerializer& serializer)
    {
        if (key == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        impl_->serializer_entry(key).serializer = serializer;
        return EStatus::Ok;
    }

    EStatus World::place_restored_entity(Entity entity)
    {
        const EStatus status = impl_->pool_.restore_slot(entity.index, entity.generation, true);

        if (status != EStatus::Ok)
        {
            return status;
        }

        const std::uint32_t row = impl_->store_.insert(0, entity);
        impl_->locations_[entity.index] = Impl::Location{0, row};
        return EStatus::Ok;
    }

    EStatus World::note_restored_hole(EntityIndex index, EntityGeneration generation)
    {
        return impl_->pool_.restore_slot(index, generation, false);
    }

    Result<std::vector<std::byte>> World::save(const SaveSelection& selection) const
    {
        if (!impl_->built_)
        {
            note_status(EStatus::WorldNotBuilt, "WorldNotBuilt");
            return Result<std::vector<std::byte>>::err(EStatus::WorldNotBuilt, "WorldNotBuilt");
        }

        if (impl_->in_update_ || impl_->query_depth_ > 0)
        {
            note_status(EStatus::AccessConflict, "save");
            return Result<std::vector<std::byte>>::err(EStatus::AccessConflict, "save");
        }

        const std::size_t type_count = impl_->components_.type_count();
        std::vector<std::uint8_t> include(type_count, selection.components == nullptr ? 1 : 0);

        if (selection.components != nullptr)
        {
            std::fill(include.begin(), include.end(), static_cast<std::uint8_t>(0));

            for (std::uint32_t i = 0; i < selection.component_count; ++i)
            {
                const char* name = selection.components[i];

                if (name == nullptr)
                {
                    note_status(EStatus::InvalidComponent, "InvalidComponent");
                    return Result<std::vector<std::byte>>::err(EStatus::InvalidComponent,
                                                               "InvalidComponent");
                }

                bool found = false;

                for (std::size_t type = 0; type < type_count; ++type)
                {
                    if (std::string_view(impl_->components_.name_at(type)) == name)
                    {
                        include[impl_->components_.type_at(type).id] = 1;
                        found = true;
                        break;
                    }
                }

                if (!found)
                {
                    note_status(EStatus::InvalidComponent, "InvalidComponent");
                    return Result<std::vector<std::byte>>::err(EStatus::InvalidComponent,
                                                               "InvalidComponent");
                }
            }
        }

        std::vector<Entity> entities;

        if (selection.entities == nullptr)
        {
            const EntityIndex high = impl_->pool_.high_water();

            for (EntityIndex index = 1; index < high; ++index)
            {
                if (impl_->pool_.slot_alive(index))
                {
                    entities.push_back(Entity{index, impl_->pool_.generation_at(index)});
                }
            }
        }
        else
        {
            for (std::uint32_t i = 0; i < selection.entity_count; ++i)
            {
                const Entity entity = selection.entities[i];

                if (!impl_->pool_.alive(entity))
                {
                    note_status(EStatus::InvalidEntity, "InvalidEntity");
                    return Result<std::vector<std::byte>>::err(EStatus::InvalidEntity,
                                                               "InvalidEntity");
                }

                entities.push_back(entity);
            }

            std::sort(entities.begin(), entities.end());
            entities.erase(std::unique(entities.begin(), entities.end()), entities.end());
        }

        std::vector<RelRec> relations;

        if (selection.relations && impl_->relations_ != nullptr)
        {
            struct Gather
            {
                std::vector<RelRec>* relations = nullptr;
                const std::vector<Entity>* entities = nullptr;
                const detail::RelationStore* store = nullptr;
            };
            Gather gather{&relations, &entities, impl_->relations_.get()};
            impl_->relations_->visit_pairs(
                &gather,
                [](void* user, std::uint16_t id, Entity source, Entity target)
                {
                    auto* state = static_cast<Gather*>(user);

                    if (!contains_entity(*state->entities, source) ||
                        !contains_entity(*state->entities, target))
                    {
                        return;
                    }

                    RelRec record;
                    record.name = state->store->name_at(id);
                    record.source = source;
                    record.target = target;
                    record.relation = id;
                    const std::uint32_t size = state->store->payload_size_at(id);
                    const void* bytes = state->store->payload_ptr(id, source, target);

                    if (bytes != nullptr && size != 0)
                    {
                        const auto* raw = static_cast<const std::byte*>(bytes);
                        record.payload.assign(raw, raw + size);
                    }

                    state->relations->push_back(std::move(record));
                });
        }

        std::uint32_t singleton_count = 0;

        if (selection.singletons)
        {
            for (std::size_t i = 0; i < type_count; ++i)
            {
                const auto info = impl_->components_.type_at(i);

                if (include[info.id] == 0 || !has_flag(info.flags, EComponentFlags::Singleton))
                {
                    continue;
                }

                if (info.id < impl_->singletons_.size() && impl_->singletons_[info.id].present)
                {
                    ++singleton_count;
                }
            }
        }

        const bool full_pool = selection.entities == nullptr;
        const EntityIndex next = impl_->pool_.high_water();
        const std::uint32_t slot_count =
            full_pool && next > 0 ? static_cast<std::uint32_t>(next - 1) : 0;
        const std::uint32_t free_count = full_pool ? impl_->pool_.free_count() : 0;
        bool write_payloads = false;

        for (const RelRec& record : relations)
        {
            if (!record.payload.empty())
            {
                write_payloads = true;
                break;
            }
        }

        std::vector<SavedArray> saved_entity_arrays;

        if (impl_->arrays_ != nullptr)
        {
            const Entity* filter = selection.entities == nullptr ? nullptr : entities.data();
            const auto filter_count =
                static_cast<std::uint32_t>(selection.entities == nullptr ? 0 : entities.size());
            export_saved_arrays(filter, filter_count, saved_entity_arrays);
        }

        const bool write_arrays = !saved_entity_arrays.empty();
        std::vector<SavedNameRec> saved_names;
        const bool name_subset = selection.entities != nullptr;
        Entity name_none{};
        const Entity* name_filter = nullptr;
        std::uint32_t name_filter_count = 0;

        if (name_subset)
        {
            name_filter = entities.empty() ? &name_none : entities.data();
            name_filter_count = static_cast<std::uint32_t>(entities.size());
        }

        export_names(name_filter,
                     name_filter_count,
                     &saved_names,
                     [](void* user, Entity entity, const char* bytes, std::uint32_t size)
                     {
                         auto* out = static_cast<std::vector<SavedNameRec>*>(user);
                         SavedNameRec record;
                         record.entity = entity;

                         if (bytes != nullptr && size != 0)
                         {
                             record.text.assign(bytes, size);
                         }

                         out->push_back(std::move(record));
                     });

        bool write_disabled = false;

        if (impl_->store_.any_disabled())
        {
            for (Entity entity : entities)
            {
                const Impl::Location loc = impl_->locations_[entity.index];

                if (!impl_->store_.row_is_enabled(loc.archetype, loc.row))
                {
                    write_disabled = true;
                    break;
                }
            }
        }

        std::uint32_t version = kVersion1;

        if (!saved_names.empty())
        {
            version = kVersion5;
        }
        else if (write_arrays)
        {
            version = kVersion4;
        }
        else if (write_disabled)
        {
            version = kVersion3;
        }
        else if (write_payloads)
        {
            version = kVersion2;
        }

        Writer out;
        out.u32(kMagic);
        out.u32(version);
        out.u32(full_pool ? kFlagPool : 0);
        out.u32(static_cast<std::uint32_t>(type_count));
        out.u32(slot_count);
        out.u32(free_count);
        out.u32(static_cast<std::uint32_t>(entities.size()));
        out.u32(singleton_count);
        std::vector<detail::PrefabStore::SavedGraph> prefabs;

        if (impl_->prefabs_ != nullptr)
        {
            impl_->prefabs_->export_graphs(prefabs);
        }

        out.u32(static_cast<std::uint32_t>(relations.size()));
        out.u32(static_cast<std::uint32_t>(prefabs.size()));

        for (std::size_t i = 0; i < type_count; ++i)
        {
            const auto info = impl_->components_.type_at(i);
            const char* name = impl_->components_.name_at(i);
            const std::size_t length = std::strlen(name);

            if (length > kMaxName)
            {
                note_status(EStatus::InvalidComponent, "InvalidComponent");
                return Result<std::vector<std::byte>>::err(EStatus::InvalidComponent,
                                                           "InvalidComponent");
            }

            out.u16(static_cast<std::uint16_t>(length));
            out.raw(name, static_cast<std::uint32_t>(length));
            out.u32(info.size);
            out.u32(info.align);
            out.u8(static_cast<std::uint8_t>(info.flags));
        }

        if (full_pool)
        {
            out.u32(next);

            for (EntityIndex index = 1; index < next; ++index)
            {
                out.u32(index);
                out.u32(impl_->pool_.generation_at(index));
                out.u8(impl_->pool_.slot_alive(index) ? 1 : 0);
            }

            for (std::uint32_t i = 0; i < free_count; ++i)
            {
                out.u32(impl_->pool_.free_at(i));
            }
        }

        for (Entity entity : entities)
        {
            out.u32(entity.index);
            out.u32(entity.generation);
            const Impl::Location loc = impl_->locations_[entity.index];
            const std::vector<ComponentTypeId>& sig = impl_->store_.signature(loc.archetype);
            std::uint16_t count = 0;

            for (ComponentTypeId type : sig)
            {
                if (type < include.size() && include[type] != 0)
                {
                    ++count;
                }
            }

            out.u16(count);

            for (ComponentTypeId type : sig)
            {
                if (type >= include.size() || include[type] == 0)
                {
                    continue;
                }

                out.u16(type);
                const auto info = impl_->components_.type_at(type);
                const void* stored = impl_->store_.component_ptr(loc.archetype, loc.row, type);
                const void* ptr = info.size == 0 ? tag_src(info) : stored;
                const EStatus status = encode_component(out, info.size, ptr, serializer_for(type));

                if (status != EStatus::Ok)
                {
                    note_status(status, "save");
                    return Result<std::vector<std::byte>>::err(status, "save");
                }
            }

            if (version >= kVersion3)
            {
                const std::uint8_t flag =
                    impl_->store_.row_is_enabled(loc.archetype, loc.row) ? 1u : 0u;
                out.u8(flag);
            }
        }

        if (selection.singletons)
        {
            for (std::size_t i = 0; i < type_count; ++i)
            {
                const auto info = impl_->components_.type_at(i);

                if (include[info.id] == 0 || !has_flag(info.flags, EComponentFlags::Singleton) ||
                    info.id >= impl_->singletons_.size() || !impl_->singletons_[info.id].present)
                {
                    continue;
                }

                out.u16(info.id);
                const void* stored = impl_->singletons_[info.id].data.get();
                const void* ptr = info.size == 0 ? tag_src(info) : stored;
                const EStatus status =
                    encode_component(out, info.size, ptr, serializer_for(info.id));

                if (status != EStatus::Ok)
                {
                    note_status(status, "save");
                    return Result<std::vector<std::byte>>::err(status, "save");
                }
            }
        }

        for (const RelRec& record : relations)
        {
            out.u16(static_cast<std::uint16_t>(record.name.size()));
            out.raw(record.name.data(), static_cast<std::uint32_t>(record.name.size()));
            out.u32(record.source.index);
            out.u32(record.source.generation);
            out.u32(record.target.index);
            out.u32(record.target.generation);

            if (version != kVersion1)
            {
                out.u32(static_cast<std::uint32_t>(record.payload.size()));
                out.raw(record.payload.data(), static_cast<std::uint32_t>(record.payload.size()));
            }
        }

        for (const detail::PrefabStore::SavedGraph& graph : prefabs)
        {
            out.u32(graph.index);
            out.u32(graph.generation);
            out.u16(static_cast<std::uint16_t>(graph.nodes.size()));

            for (const detail::PrefabStore::SavedNode& node : graph.nodes)
            {
                out.u32(node.index);
                out.u32(node.generation);
                out.u16(static_cast<std::uint16_t>(node.components.size()));

                for (const detail::PrefabStore::ComponentBlob& blob : node.components)
                {
                    out.u16(blob.type);
                    out.u32(static_cast<std::uint32_t>(blob.bytes.size()));
                    out.raw(blob.bytes.data(), static_cast<std::uint32_t>(blob.bytes.size()));
                }

                out.u16(static_cast<std::uint16_t>(node.relations.size()));

                for (const detail::PrefabStore::RelationLink& link : node.relations)
                {
                    const char* name = impl_->relations_ != nullptr
                                           ? impl_->relations_->name_at(link.relation)
                                           : "";
                    const auto length = static_cast<std::uint16_t>(std::strlen(name));
                    out.u16(length);
                    out.raw(name, length);
                    out.u32(link.target);
                }
            }
        }

        if (version == kVersion4 || version == kVersion5)
        {
            out.u32(static_cast<std::uint32_t>(saved_entity_arrays.size()));

            for (const SavedArray& row : saved_entity_arrays)
            {
                const char* name = row.name != nullptr ? row.name : "";
                const auto length = static_cast<std::uint16_t>(std::strlen(name));
                out.u16(length);
                out.raw(name, length);
                out.u32(row.entity.index);
                out.u32(row.entity.generation);
                out.u32(row.count);
                out.u32(static_cast<std::uint32_t>(row.bytes.size()));
                out.raw(row.bytes.data(), static_cast<std::uint32_t>(row.bytes.size()));
            }
        }

        if (version == kVersion5)
        {
            out.u32(static_cast<std::uint32_t>(saved_names.size()));

            for (const SavedNameRec& record : saved_names)
            {
                const auto length = static_cast<std::uint16_t>(record.text.size());
                out.u16(length);
                out.raw(record.text.data(), length);
                out.u32(record.entity.index);
                out.u32(record.entity.generation);
            }
        }

        note_status(EStatus::Ok, "");
        return Result<std::vector<std::byte>>::ok(std::move(out.bytes));
    }

    EStatus World::load(std::span<const std::byte> bytes, ELoadMode mode)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (impl_->in_update_ || impl_->query_depth_ > 0)
        {
            note_status(EStatus::AccessConflict, "load");
            return EStatus::AccessConflict;
        }

        if (!impl_->built_)
        {
            note_status(EStatus::WorldNotBuilt, "WorldNotBuilt");
            return EStatus::WorldNotBuilt;
        }

        Commands* const paused_commands = impl_->current_commands_;
        impl_->current_commands_ = nullptr;
        struct RestoreCommands
        {
            World::Impl* impl = nullptr;
            Commands* previous = nullptr;

            ~RestoreCommands()
            {
                impl->current_commands_ = previous;
            }
        } restore_commands{impl_.get(), paused_commands};

        Reader in{bytes.data(), bytes.size(), 0, true};
        const std::uint32_t magic = in.u32();
        const std::uint32_t version = in.u32();

        if (!in.ok || magic != kMagic || version < kVersion1 || version > kVersion5)
        {
            note_status(EStatus::CorruptData, "CorruptData");
            return EStatus::CorruptData;
        }

        const std::uint32_t flags = in.u32();
        const std::uint32_t component_count = in.u32();
        const std::uint32_t slot_count = in.u32();
        const std::uint32_t free_count = in.u32();
        const std::uint32_t alive_count = in.u32();
        const std::uint32_t singleton_count = in.u32();
        const std::uint32_t relation_count = in.u32();
        const std::uint32_t prefab_count = in.u32();

        if (!in.ok || component_count > 65535u || !count_fits(component_count, 11, in.left()) ||
            !count_fits(slot_count, 9, in.left()) || !count_fits(free_count, 4, in.left()) ||
            !count_fits(alive_count, 10, in.left()) || !count_fits(singleton_count, 6, in.left()) ||
            !count_fits(relation_count, 2, in.left()) || !count_fits(prefab_count, 10, in.left()) ||
            slot_count > impl_->config_.max_entities || free_count > impl_->config_.max_entities ||
            alive_count > impl_->config_.max_entities)
        {
            note_status(EStatus::CorruptData, "CorruptData");
            return EStatus::CorruptData;
        }

        std::vector<DirEntry> directory;

        for (std::uint32_t i = 0; i < component_count; ++i)
        {
            const std::uint16_t length = in.u16();

            if (!in.ok || length > kMaxName || length > in.left())
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            DirEntry entry;
            entry.name.assign(length, '\0');

            if (length != 0 && !in.take(entry.name.data(), length))
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            entry.size = in.u32();
            static_cast<void>(in.u32());
            static_cast<void>(in.u8());

            if (!in.ok)
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            bool found = false;

            for (std::size_t type = 0; type < impl_->components_.type_count(); ++type)
            {
                if (std::string_view(impl_->components_.name_at(type)) == entry.name)
                {
                    const auto info = impl_->components_.type_at(type);
                    entry.id = info.id;
                    entry.singleton = has_flag(info.flags, EComponentFlags::Singleton);
                    entry.found = true;
                    found = true;
                    break;
                }
            }

            if (!found)
            {
                note_status(EStatus::InvalidComponent, "InvalidComponent");
                return EStatus::InvalidComponent;
            }

            directory.push_back(std::move(entry));
        }

        std::vector<std::uint8_t> seen_component(impl_->components_.type_count(), 0);

        for (const DirEntry& entry : directory)
        {
            if (entry.id >= seen_component.size() || seen_component[entry.id] != 0)
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            seen_component[entry.id] = 1;
        }

        const bool full_pool = (flags & kFlagPool) != 0;
        std::vector<SlotRec> slots;
        std::vector<EntityIndex> free_list;
        EntityIndex next_index = 1;

        if (full_pool)
        {
            next_index = in.u32();

            for (std::uint32_t i = 0; i < slot_count; ++i)
            {
                SlotRec slot;
                slot.index = in.u32();
                slot.generation = in.u32();
                slot.alive = in.u8() != 0;

                if (!in.ok || slot.index == 0 || slot.index >= impl_->config_.max_entities)
                {
                    note_status(in.ok ? EStatus::CapacityExceeded : EStatus::CorruptData,
                                in.ok ? "CapacityExceeded" : "CorruptData");
                    return in.ok ? EStatus::CapacityExceeded : EStatus::CorruptData;
                }

                slots.push_back(slot);
            }

            for (std::uint32_t i = 0; i < free_count; ++i)
            {
                const EntityIndex index = in.u32();

                if (!in.ok || index == 0 || index >= impl_->config_.max_entities)
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                free_list.push_back(index);
            }

            if (!in.ok || next_index == 0 || next_index > impl_->config_.max_entities)
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }
        }
        else if (slot_count != 0 || free_count != 0)
        {
            note_status(EStatus::CorruptData, "CorruptData");
            return EStatus::CorruptData;
        }

        std::vector<EntRec> records;

        for (std::uint32_t i = 0; i < alive_count; ++i)
        {
            EntRec record;
            record.entity.index = in.u32();
            record.entity.generation = in.u32();
            const std::uint16_t fields = in.u16();

            if (!in.ok || record.entity.index == 0 ||
                record.entity.index >= impl_->config_.max_entities ||
                !count_fits(fields, 6, in.left()))
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            for (std::uint16_t field = 0; field < fields; ++field)
            {
                Field item;
                item.dir = in.u16();
                const std::uint32_t nbytes = in.u32();

                if (!in.ok || item.dir >= directory.size() || nbytes > kMaxBlobField ||
                    nbytes > in.left())
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                std::vector<std::byte> encoded(nbytes);

                if (nbytes != 0 && !in.take(encoded.data(), nbytes))
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                if (directory[item.dir].singleton)
                {
                    note_status(EStatus::InvalidComponent, "InvalidComponent");
                    return EStatus::InvalidComponent;
                }

                for (const Field& prior : record.fields)
                {
                    if (prior.dir == item.dir)
                    {
                        note_status(EStatus::CorruptData, "CorruptData");
                        return EStatus::CorruptData;
                    }
                }

                const auto info = impl_->components_.type_at(directory[item.dir].id);
                const EStatus decoded_status =
                    decode_component(info.size,
                                     encoded,
                                     item.bytes,
                                     serializer_for(directory[item.dir].id));

                if (decoded_status != EStatus::Ok)
                {
                    note_status(decoded_status, "load");
                    return decoded_status;
                }

                record.fields.push_back(std::move(item));
            }

            if (version >= kVersion3)
            {
                const std::uint8_t flag = in.u8();

                if (!in.ok || flag > 1u)
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                record.enabled = flag != 0;
            }

            records.push_back(std::move(record));
        }

        std::vector<SingRec> singletons;
        std::vector<std::uint8_t> seen_singleton(directory.size(), 0);

        for (std::uint32_t i = 0; i < singleton_count; ++i)
        {
            SingRec record;
            record.dir = in.u16();
            const std::uint32_t nbytes = in.u32();

            if (!in.ok || record.dir >= directory.size() || nbytes > kMaxBlobField ||
                nbytes > in.left())
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            std::vector<std::byte> encoded(nbytes);

            if (nbytes != 0 && !in.take(encoded.data(), nbytes))
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            if (!directory[record.dir].singleton)
            {
                note_status(EStatus::InvalidComponent, "InvalidComponent");
                return EStatus::InvalidComponent;
            }

            if (seen_singleton[record.dir] != 0)
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            seen_singleton[record.dir] = 1;

            const auto info = impl_->components_.type_at(directory[record.dir].id);
            const EStatus decoded_status =
                decode_component(info.size,
                                 encoded,
                                 record.bytes,
                                 serializer_for(directory[record.dir].id));

            if (decoded_status != EStatus::Ok)
            {
                note_status(decoded_status, "load");
                return decoded_status;
            }

            singletons.push_back(std::move(record));
        }

        std::vector<RelRec> relations;

        for (std::uint32_t i = 0; i < relation_count; ++i)
        {
            const std::uint16_t length = in.u16();

            if (!in.ok || length > kMaxName || length > in.left())
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            RelRec record;
            record.name.assign(length, '\0');

            if (length != 0 && !in.take(record.name.data(), length))
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            record.source.index = in.u32();
            record.source.generation = in.u32();
            record.target.index = in.u32();
            record.target.generation = in.u32();

            if (version != kVersion1)
            {
                const std::uint32_t size = in.u32();

                if (!in.ok || size > kMaxBlobField || size > in.left())
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                record.payload.resize(size);

                if (size != 0 && !in.take(record.payload.data(), size))
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }
            }

            if (!in.ok)
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            std::uint16_t relation = 0;

            if (impl_->relations_ == nullptr ||
                !impl_->relations_->find_name(record.name.c_str(), relation))
            {
                note_status(EStatus::InvalidComponent, "InvalidComponent");
                return EStatus::InvalidComponent;
            }

            record.relation = relation;

            relations.push_back(std::move(record));
        }

        std::vector<detail::PrefabStore::SavedGraph> prefabs;

        for (std::uint32_t g = 0; g < prefab_count; ++g)
        {
            detail::PrefabStore::SavedGraph graph;
            graph.index = in.u32();
            graph.generation = in.u32();
            const std::uint16_t node_count = in.u16();

            if (!in.ok || node_count == 0)
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            for (std::uint16_t n = 0; n < node_count; ++n)
            {
                detail::PrefabStore::SavedNode node;
                node.index = in.u32();
                node.generation = in.u32();
                const std::uint16_t comp_count = in.u16();

                if (!in.ok || comp_count > component_count)
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                for (std::uint16_t c = 0; c < comp_count; ++c)
                {
                    detail::PrefabStore::ComponentBlob blob;
                    const std::uint16_t dir = in.u16();
                    const std::uint32_t nbytes = in.u32();

                    if (!in.ok || dir >= directory.size() || nbytes > kMaxBlobField ||
                        nbytes > in.left() || directory[dir].singleton)
                    {
                        note_status(EStatus::CorruptData, "CorruptData");
                        return EStatus::CorruptData;
                    }

                    std::vector<std::byte> encoded(nbytes);

                    if (nbytes != 0 && !in.take(encoded.data(), nbytes))
                    {
                        note_status(EStatus::CorruptData, "CorruptData");
                        return EStatus::CorruptData;
                    }

                    std::vector<std::byte> decoded;
                    const EStatus decoded_status =
                        decode_component(impl_->components_.type_at(directory[dir].id).size,
                                         encoded,
                                         decoded,
                                         serializer_for(directory[dir].id));

                    if (decoded_status != EStatus::Ok)
                    {
                        note_status(decoded_status, "load");
                        return decoded_status;
                    }

                    blob.type = directory[dir].id;
                    blob.bytes = std::move(decoded);
                    node.components.push_back(std::move(blob));
                }

                const std::uint16_t rel_count = in.u16();

                if (!in.ok)
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                for (std::uint16_t r = 0; r < rel_count; ++r)
                {
                    const std::uint16_t length = in.u16();

                    if (!in.ok || length > kMaxName || length > in.left())
                    {
                        note_status(EStatus::CorruptData, "CorruptData");
                        return EStatus::CorruptData;
                    }

                    std::string name(length, '\0');

                    if (length != 0 && !in.take(name.data(), length))
                    {
                        note_status(EStatus::CorruptData, "CorruptData");
                        return EStatus::CorruptData;
                    }

                    std::uint16_t relation = 0;

                    if (impl_->relations_ == nullptr ||
                        !impl_->relations_->find_name(name.c_str(), relation))
                    {
                        note_status(EStatus::InvalidComponent, "InvalidComponent");
                        return EStatus::InvalidComponent;
                    }

                    detail::PrefabStore::RelationLink link;
                    link.relation = relation;
                    link.target = in.u32();
                    link.exclusive = impl_->relations_->exclusive_at(relation);
                    node.relations.push_back(link);
                }

                graph.nodes.push_back(std::move(node));
            }

            prefabs.push_back(std::move(graph));
        }

        std::vector<SavedArrayBlob> loaded_entity_arrays;

        if (version == kVersion4 || version == kVersion5)
        {
            const std::uint32_t entity_array_count = in.u32();

            if (!in.ok || !count_fits(entity_array_count, 16, in.left()))
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            loaded_entity_arrays.reserve(entity_array_count);

            for (std::uint32_t i = 0; i < entity_array_count; ++i)
            {
                const std::uint16_t length = in.u16();

                if (!in.ok || length == 0 || length > kMaxName || length > in.left())
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                SavedArrayBlob row;
                row.name.assign(length, '\0');

                if (!in.take(row.name.data(), length))
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                row.entity.index = in.u32();
                row.entity.generation = in.u32();
                row.count = in.u32();
                const std::uint32_t size = in.u32();

                if (!in.ok || size > kMaxBlobField || size > in.left())
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                row.bytes.resize(size);

                if (size != 0 && !in.take(row.bytes.data(), size))
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                for (const SavedArrayBlob& prior : loaded_entity_arrays)
                {
                    if (prior.entity.index == row.entity.index && prior.name == row.name)
                    {
                        note_status(EStatus::CorruptData, "CorruptData");
                        return EStatus::CorruptData;
                    }
                }

                loaded_entity_arrays.push_back(std::move(row));
            }
        }

        std::vector<SavedNameRec> loaded_names;

        if (version == kVersion5)
        {
            const std::uint32_t name_count = in.u32();

            if (!in.ok || !count_fits(name_count, 11, in.left()))
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            loaded_names.reserve(name_count);

            for (std::uint32_t i = 0; i < name_count; ++i)
            {
                const std::uint16_t length = in.u16();

                if (!in.ok || length == 0 || length > kMaxEntityName || length > in.left())
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                SavedNameRec record;
                record.text.assign(length, '\0');

                if (!in.take(record.text.data(), length))
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                record.entity.index = in.u32();
                record.entity.generation = in.u32();

                if (!in.ok || record.entity.index == 0 ||
                    record.entity.index >= impl_->config_.max_entities)
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                loaded_names.push_back(std::move(record));
            }
        }

        if (!in.ok || in.at != in.size)
        {
            note_status(EStatus::CorruptData, "CorruptData");
            return EStatus::CorruptData;
        }

        struct IdSlot
        {
            EntityGeneration generation = 0;
            std::uint8_t seen = 0;
        };
        std::vector<IdSlot> ids;

        for (const EntRec& record : records)
        {
            if (record.entity.index == 0 || record.entity.index >= impl_->config_.max_entities)
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            if (ids.size() <= record.entity.index)
            {
                ids.resize(static_cast<std::size_t>(record.entity.index) + 1);
            }

            IdSlot& id_slot = ids[record.entity.index];

            if (id_slot.seen != 0)
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            id_slot.seen = 1;
            id_slot.generation = record.entity.generation;
        }

        const auto known = [&ids](Entity entity) -> bool
        {
            return entity.index < ids.size() && ids[entity.index].seen != 0 &&
                   ids[entity.index].generation == entity.generation;
        };

        if (mode == ELoadMode::RestoreIds)
        {
            if (full_pool)
            {
                std::vector<std::uint8_t> slot_filled;
                std::vector<EntityGeneration> slot_generation;
                std::vector<std::uint8_t> slot_alive_bit;

                for (const SlotRec& slot : slots)
                {
                    if (slot.index == 0 || slot.index >= impl_->config_.max_entities)
                    {
                        note_status(EStatus::CorruptData, "CorruptData");
                        return EStatus::CorruptData;
                    }

                    if (slot_filled.size() <= slot.index)
                    {
                        slot_filled.resize(static_cast<std::size_t>(slot.index) + 1, 0);
                        slot_generation.resize(static_cast<std::size_t>(slot.index) + 1, 0);
                        slot_alive_bit.resize(static_cast<std::size_t>(slot.index) + 1, 0);
                    }

                    if (slot_filled[slot.index] != 0)
                    {
                        note_status(EStatus::CorruptData, "CorruptData");
                        return EStatus::CorruptData;
                    }

                    slot_filled[slot.index] = 1;
                    slot_generation[slot.index] = slot.generation;
                    slot_alive_bit[slot.index] = slot.alive ? 1 : 0;

                    if (impl_->pool_.slot_alive(slot.index))
                    {
                        note_status(EStatus::AlreadyExists, "AlreadyExists");
                        return EStatus::AlreadyExists;
                    }
                }

                for (const EntRec& record : records)
                {
                    if (record.entity.index >= slot_filled.size() ||
                        slot_filled[record.entity.index] == 0 ||
                        slot_alive_bit[record.entity.index] == 0 ||
                        slot_generation[record.entity.index] != record.entity.generation)
                    {
                        note_status(EStatus::CorruptData, "CorruptData");
                        return EStatus::CorruptData;
                    }
                }

                for (const SlotRec& slot : slots)
                {
                    if (!slot.alive)
                    {
                        continue;
                    }

                    if (!known(Entity{slot.index, slot.generation}))
                    {
                        note_status(EStatus::CorruptData, "CorruptData");
                        return EStatus::CorruptData;
                    }
                }
            }
            else
            {
                for (const EntRec& record : records)
                {
                    if (impl_->pool_.slot_alive(record.entity.index))
                    {
                        note_status(EStatus::AlreadyExists, "AlreadyExists");
                        return EStatus::AlreadyExists;
                    }
                }
            }
        }

        for (const RelRec& record : relations)
        {
            if (!known(record.source) || !known(record.target))
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }
        }

        struct RelKey
        {
            std::uint16_t relation = 0;
            EntityIndex source = 0;
            EntityGeneration source_generation = 0;
            EntityIndex target = 0;
            EntityGeneration target_generation = 0;
        };
        std::vector<RelKey> rel_keys;
        rel_keys.reserve(relations.size());

        for (const RelRec& record : relations)
        {
            rel_keys.push_back(RelKey{record.relation,
                                      record.source.index,
                                      record.source.generation,
                                      record.target.index,
                                      record.target.generation});
        }

        std::sort(rel_keys.begin(),
                  rel_keys.end(),
                  [](const RelKey& left, const RelKey& right)
                  {
                      if (left.relation != right.relation)
                      {
                          return left.relation < right.relation;
                      }

                      if (left.source != right.source)
                      {
                          return left.source < right.source;
                      }

                      if (left.source_generation != right.source_generation)
                      {
                          return left.source_generation < right.source_generation;
                      }

                      if (left.target != right.target)
                      {
                          return left.target < right.target;
                      }

                      return left.target_generation < right.target_generation;
                  });

        for (std::size_t index = 1; index < rel_keys.size(); ++index)
        {
            const RelKey& left = rel_keys[index - 1];
            const RelKey& right = rel_keys[index];

            if (left.relation == right.relation && left.source == right.source &&
                left.source_generation == right.source_generation && left.target == right.target &&
                left.target_generation == right.target_generation)
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }
        }

        std::vector<std::uint8_t> graph_seen;
        std::vector<std::uint8_t> node_seen;

        for (const detail::PrefabStore::SavedGraph& graph : prefabs)
        {
            if (graph.index == 0 || graph.index >= detail::PrefabStore::kMaxPrefabIndex ||
                graph.nodes.empty())
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            if (graph_seen.size() <= graph.index)
            {
                graph_seen.resize(static_cast<std::size_t>(graph.index) + 1, 0);
            }

            if (graph_seen[graph.index] != 0)
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            graph_seen[graph.index] = 1;

            if (impl_->prefabs_ != nullptr && impl_->prefabs_->graph_index_alive(graph.index))
            {
                note_status(EStatus::AlreadyExists, "AlreadyExists");
                return EStatus::AlreadyExists;
            }

            for (const detail::PrefabStore::SavedNode& node : graph.nodes)
            {
                if (node.index == 0 || node.index >= detail::PrefabStore::kMaxPrefabIndex)
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                if (node_seen.size() <= node.index)
                {
                    node_seen.resize(static_cast<std::size_t>(node.index) + 1, 0);
                }

                if (node_seen[node.index] != 0)
                {
                    note_status(EStatus::CorruptData, "CorruptData");
                    return EStatus::CorruptData;
                }

                node_seen[node.index] = 1;

                if (impl_->prefabs_ != nullptr && impl_->prefabs_->node_index_alive(node.index))
                {
                    note_status(EStatus::AlreadyExists, "AlreadyExists");
                    return EStatus::AlreadyExists;
                }
            }
        }

        std::vector<std::uint32_t> name_by_text(loaded_names.size());
        std::vector<std::uint32_t> name_by_entity(loaded_names.size());

        for (std::uint32_t i = 0; i < loaded_names.size(); ++i)
        {
            name_by_text[i] = i;
            name_by_entity[i] = i;

            if (!known(loaded_names[i].entity))
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }
        }

        std::sort(name_by_text.begin(),
                  name_by_text.end(),
                  [&](std::uint32_t left, std::uint32_t right)
                  {
                      if (loaded_names[left].text != loaded_names[right].text)
                      {
                          return loaded_names[left].text < loaded_names[right].text;
                      }

                      return loaded_names[left].entity.index < loaded_names[right].entity.index;
                  });

        for (std::size_t i = 1; i < name_by_text.size(); ++i)
        {
            if (loaded_names[name_by_text[i]].text == loaded_names[name_by_text[i - 1]].text)
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }
        }

        std::sort(name_by_entity.begin(),
                  name_by_entity.end(),
                  [&](std::uint32_t left, std::uint32_t right)
                  {
                      return loaded_names[left].entity.index < loaded_names[right].entity.index;
                  });

        for (std::size_t i = 1; i < name_by_entity.size(); ++i)
        {
            if (loaded_names[name_by_entity[i]].entity.index ==
                loaded_names[name_by_entity[i - 1]].entity.index)
            {
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }
        }

        for (const SavedNameRec& record : loaded_names)
        {
            if (!find_by_name(record.text).is_null())
            {
                note_status(EStatus::AlreadyExists, "AlreadyExists");
                return EStatus::AlreadyExists;
            }
        }

        const bool made_prefabs = impl_->prefabs_ == nullptr && !prefabs.empty();
        const detail::EntityPool::Image pool_image = impl_->pool_.capture();

        if (impl_->arrays_ != nullptr)
        {
            arrays_load_begin();
        }

        std::vector<Entity> placed;
        std::vector<PrefabId> imported_prefabs;
        struct PreviousSingleton
        {
            ComponentTypeId id = 0;
            bool present = false;
            std::vector<std::byte> bytes;
        };
        std::vector<PreviousSingleton> previous_singletons;
        struct Linked
        {
            std::uint16_t relation = 0;
            Entity source{};
            Entity target{};
        };
        std::vector<Linked> linked;
        std::vector<Entity> assigned_names;
        const bool had_names = impl_->names_ != nullptr;
        const std::size_t event_mark = impl_->events_.size();
        const std::size_t event_bytes = impl_->event_data_.size;
        const std::size_t modified_mark = impl_->modified_.size();
        const std::size_t relation_mark = impl_->relation_queue_.size();
        const bool overflow_mark = impl_->relation_overflow_;
        const bool hold_mark = impl_->hold_relation_observers_;
        ++impl_->defer_observer_drain_;
        impl_->hold_relation_observers_ = true;
        const auto discard_observers = [&]()
        {
            if (impl_->events_.size() > event_mark)
            {
                impl_->events_.resize(event_mark);
            }

            impl_->event_data_.size = event_bytes;

            if (impl_->modified_.size() > modified_mark)
            {
                impl_->modified_.resize(modified_mark);
            }

            if (impl_->relation_queue_.size() > relation_mark)
            {
                impl_->relation_queue_.resize(relation_mark);
            }

            impl_->relation_overflow_ = overflow_mark;
            impl_->hold_relation_observers_ = hold_mark;

            if (impl_->defer_observer_drain_ > 0)
            {
                --impl_->defer_observer_drain_;
            }
        };
        const auto rollback = [&]()
        {
            for (Entity named : assigned_names)
            {
                static_cast<void>(clear_name_now(named));
            }

            assigned_names.clear();

            if (!had_names)
            {
                impl_->free_names();
            }

            if (impl_->arrays_ != nullptr)
            {
                arrays_load_rollback();
            }

            for (std::size_t i = linked.size(); i-- > 0;)
            {
                const Linked& item = linked[i];
                static_cast<void>(
                    impl_->relations_->remove(item.relation, item.source, item.target));
                impl_->relations_->erase_payload(item.relation, item.source, item.target);
            }

            for (std::size_t i = previous_singletons.size(); i-- > 0;)
            {
                const PreviousSingleton& previous = previous_singletons[i];

                if (previous.present)
                {
                    static_cast<void>(apply_set_singleton(
                        previous.id,
                        previous.bytes.empty() ? nullptr : previous.bytes.data(),
                        static_cast<std::uint32_t>(previous.bytes.size())));
                }
                else
                {
                    static_cast<void>(apply_remove_singleton(previous.id));
                }
            }

            for (std::size_t i = placed.size(); i-- > 0;)
            {
                const Entity entity = placed[i];

                if (entity.index < impl_->locations_.size())
                {
                    impl_->detach(entity);
                }
            }

            impl_->pool_.restore(pool_image);

            for (std::size_t i = imported_prefabs.size(); i-- > 0;)
            {
                if (made_prefabs)
                {
                    break;
                }

                static_cast<void>(destroy_prefab(imported_prefabs[i]));
            }

            if (made_prefabs)
            {
                impl_->prefabs_.reset();
            }

            discard_observers();
        };

        if (!prefabs.empty() && impl_->prefabs_ == nullptr)
        {
            impl_->prefabs_ = std::make_unique<detail::PrefabStore>();
        }

        std::vector<Entity> remap_of(ids.size());

        if (mode == ELoadMode::RestoreIds && impl_->arrays_ != nullptr)
        {
            arrays_clear_entities();
        }

        if (mode == ELoadMode::RestoreIds)
        {
            if (full_pool)
            {
                for (const SlotRec& slot : slots)
                {
                    const EStatus status =
                        slot.alive ? place_restored_entity(Entity{slot.index, slot.generation})
                                   : note_restored_hole(slot.index, slot.generation);

                    if (status != EStatus::Ok)
                    {
                        rollback();
                        note_status(status, "load");
                        return status;
                    }

                    if (slot.alive)
                    {
                        placed.push_back(Entity{slot.index, slot.generation});
                    }
                }

                impl_->pool_.set_free_list(free_list.empty() ? nullptr : free_list.data(),
                                           static_cast<std::uint32_t>(free_list.size()));
                impl_->pool_.set_next_index(next_index);
            }
            else
            {
                for (const EntRec& record : records)
                {
                    const EStatus status = place_restored_entity(record.entity);

                    if (status != EStatus::Ok)
                    {
                        rollback();
                        note_status(status, "load");
                        return status;
                    }

                    placed.push_back(record.entity);
                }
            }

            for (const EntRec& record : records)
            {
                remap_of[record.entity.index] = record.entity;
            }
        }
        else
        {
            for (const EntRec& record : records)
            {
                const Entity created = create();

                if (created.is_null())
                {
                    rollback();
                    note_status(EStatus::CapacityExceeded, "CapacityExceeded");
                    return EStatus::CapacityExceeded;
                }

                placed.push_back(created);

                remap_of[record.entity.index] = created;
            }
        }

        const bool remap = mode == ELoadMode::Append && !impl_->serializers_.empty();
        std::vector<Entity> saved;

        if (remap)
        {
            saved.resize(ids.size());

            for (const EntRec& record : records)
            {
                saved[record.entity.index] = record.entity;
            }
        }

        for (detail::PrefabStore::SavedGraph& graph : prefabs)
        {
            for (detail::PrefabStore::SavedNode& node : graph.nodes)
            {
                for (detail::PrefabStore::ComponentBlob& blob : node.components)
                {
                    if (remap)
                    {
                        remap_entity_fields(blob.bytes,
                                            impl_->components_.key_at(blob.type),
                                            saved,
                                            remap_of);
                    }
                }
            }

            const EStatus imported = impl_->prefabs_->import_graph(graph);

            if (imported != EStatus::Ok)
            {
                rollback();
                note_status(imported, "load");
                return imported;
            }

            imported_prefabs.push_back(
                PrefabId{graph.nodes.front().index, graph.nodes.front().generation});
        }

        for (std::size_t record_index = 0; record_index < records.size(); ++record_index)
        {
            const Entity real = remap_of[records[record_index].entity.index];

            for (Field& field : records[record_index].fields)
            {
                const auto info = impl_->components_.type_at(directory[field.dir].id);

                if (remap)
                {
                    remap_entity_fields(field.bytes,
                                        impl_->components_.key_at(directory[field.dir].id),
                                        saved,
                                        remap_of);
                }

                const EStatus added = apply_add(real,
                                                directory[field.dir].id,
                                                field.bytes.empty() ? nullptr : field.bytes.data(),
                                                info.size);

                if (added != EStatus::Ok)
                {
                    rollback();
                    note_status(added, "load");
                    return added;
                }
            }

            if (!records[record_index].enabled)
            {
                const EStatus enabled = set_enabled_now(real, false);

                if (enabled != EStatus::Ok)
                {
                    rollback();
                    note_status(enabled, "load");
                    return enabled;
                }
            }
        }

        for (SingRec& record : singletons)
        {
            const auto info = impl_->components_.type_at(directory[record.dir].id);

            if (remap)
            {
                remap_entity_fields(record.bytes,
                                    impl_->components_.key_at(directory[record.dir].id),
                                    saved,
                                    remap_of);
            }

            PreviousSingleton previous;
            previous.id = directory[record.dir].id;

            if (previous.id < impl_->singletons_.size() &&
                impl_->singletons_[previous.id].present && impl_->singletons_[previous.id].data)
            {
                previous.present = true;
                previous.bytes.assign(impl_->singletons_[previous.id].data.get(),
                                      impl_->singletons_[previous.id].data.get() +
                                          impl_->singletons_[previous.id].size);
            }

            const EStatus set =
                apply_set_singleton(directory[record.dir].id,
                                    record.bytes.empty() ? nullptr : record.bytes.data(),
                                    info.size);

            if (set != EStatus::Ok)
            {
                rollback();
                note_status(set, "load");
                return set;
            }

            previous_singletons.push_back(std::move(previous));
        }

        for (RelRec& record : relations)
        {
            const Entity source =
                record.source.index < remap_of.size() ? remap_of[record.source.index] : kNullEntity;
            const Entity target =
                record.target.index < remap_of.size() ? remap_of[record.target.index] : kNullEntity;

            if (source.is_null() || target.is_null())
            {
                rollback();
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            const std::uint32_t expected = impl_->relations_->payload_size_at(record.relation);
            const std::uint32_t stored = static_cast<std::uint32_t>(record.payload.size());

            if (stored != 0 && expected != 0 && stored != expected)
            {
                rollback();
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            if (remap && stored == expected)
            {
                remap_entity_fields(record.payload,
                                    impl_->relations_->key_at(record.relation),
                                    saved,
                                    remap_of);
            }

            const void* payload =
                stored == expected && expected != 0 ? record.payload.data() : nullptr;
            const EStatus linked_status = apply_add_relation(record.relation,
                                                             source,
                                                             target,
                                                             payload,
                                                             expected != 0 ? expected : 0);

            if (linked_status != EStatus::Ok)
            {
                rollback();
                note_status(linked_status, "load");
                return linked_status;
            }

            linked.push_back(Linked{record.relation, source, target});
        }

        auto remap_array =
            [&](std::vector<std::byte>& elements, const char* name, std::uint32_t count)
        {
            if (!remap || elements.empty() || count == 0)
            {
                return;
            }

            const void* key = nullptr;
            std::uint32_t stride = 0;

            if (!array_layout(name, key, stride) || stride == 0)
            {
                return;
            }

            const std::size_t need =
                static_cast<std::size_t>(stride) * static_cast<std::size_t>(count);

            if (elements.size() != need)
            {
                return;
            }

            for (std::uint32_t element = 0; element < count; ++element)
            {
                const std::size_t at = static_cast<std::size_t>(element) * stride;
                std::vector<std::byte> one(elements.begin() + static_cast<std::ptrdiff_t>(at),
                                           elements.begin() +
                                               static_cast<std::ptrdiff_t>(at + stride));
                remap_entity_fields(one, key, saved, remap_of);
                std::memcpy(elements.data() + at, one.data(), stride);
            }
        };

        for (SavedArrayBlob& row : loaded_entity_arrays)
        {
            Entity dest = row.entity;

            if (mode == ELoadMode::Append)
            {
                dest =
                    row.entity.index < remap_of.size() ? remap_of[row.entity.index] : kNullEntity;
            }

            if (dest.is_null())
            {
                rollback();
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            remap_array(row.bytes, row.name.c_str(), row.count);
            const EStatus imported =
                import_entity_array(row.name.c_str(),
                                    dest,
                                    row.count,
                                    row.bytes.empty() ? nullptr : row.bytes.data(),
                                    static_cast<std::uint32_t>(row.bytes.size()));

            if (imported != EStatus::Ok)
            {
                rollback();
                note_status(imported, "load");
                return imported;
            }
        }

        if (impl_->arrays_ != nullptr)
        {
            const EStatus committed = arrays_load_commit();

            if (committed != EStatus::Ok)
            {
                note_status(committed, "load");
                return committed;
            }
        }

        for (const SavedNameRec& record : loaded_names)
        {
            Entity dest = record.entity;

            if (mode == ELoadMode::Append)
            {
                dest = record.entity.index < remap_of.size() ? remap_of[record.entity.index]
                                                             : kNullEntity;
            }

            if (dest.is_null())
            {
                rollback();
                note_status(EStatus::CorruptData, "CorruptData");
                return EStatus::CorruptData;
            }

            const EStatus named = set_name_now(dest, record.text);

            if (named != EStatus::Ok)
            {
                rollback();
                note_status(named, "load");
                return named;
            }

            assigned_names.push_back(dest);
        }

        if (impl_->defer_observer_drain_ > 0)
        {
            --impl_->defer_observer_drain_;
        }

        EStatus observers = drain_observers();
        impl_->hold_relation_observers_ = false;
        impl_->drain_relation_events();

        if (impl_->relation_overflow_)
        {
            impl_->relation_overflow_ = false;

            if (observers == EStatus::Ok)
            {
                observers = EStatus::Internal;
            }
        }

        const EStatus after = drain_observers();

        if (observers == EStatus::Ok)
        {
            observers = after;
        }

        note_status(observers, observers == EStatus::Ok ? "" : "load");
        return observers;
    }
} // namespace ecs
