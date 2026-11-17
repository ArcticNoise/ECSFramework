#include "prefab_store.hpp"
#include "world_impl.hpp"

#include <ecs/CommandSink.hpp>

#include <algorithm>
#include <vector>

namespace
{
    using PrefabPatch = ecs::World::PrefabPatch;
    using ecs::detail::PrefabStore;

    // Overrides for node `ordinal` replace or add components; the last one for a type wins.
    void apply_patches(std::vector<PrefabStore::ComponentBlob>& components,
                       std::uint32_t ordinal,
                       const PrefabPatch* patches,
                       std::uint32_t count)
    {
        for (std::uint32_t i = 0; i < count; ++i)
        {
            const PrefabPatch& patch = patches[i];

            if (patch.ordinal != ordinal)
            {
                continue;
            }

            auto slot = std::find_if(components.begin(),
                                     components.end(),
                                     [&](const PrefabStore::ComponentBlob& blob)
                                     {
                                         return blob.type == patch.type;
                                     });

            if (slot == components.end())
            {
                slot = components.insert(components.end(), PrefabStore::ComponentBlob{});
                slot->type = patch.type;
            }

            const auto* bytes = static_cast<const std::byte*>(patch.bytes);
            slot->bytes.assign(bytes, bytes + patch.size);
        }

        std::sort(
            components.begin(),
            components.end(),
            [](const PrefabStore::ComponentBlob& left, const PrefabStore::ComponentBlob& right)
            {
                return left.type < right.type;
            });
    }

    const char* status_name(ecs::EStatus status)
    {
        switch (status)
        {
        case ecs::EStatus::NotFound:
            return "NotFound";
        case ecs::EStatus::InvalidComponent:
            return "InvalidComponent";
        case ecs::EStatus::IsSingleton:
            return "IsSingleton";
        case ecs::EStatus::WorldNotBuilt:
            return "WorldNotBuilt";
        case ecs::EStatus::InvalidEntity:
            return "InvalidEntity";
        default:
            return "CapacityExceeded";
        }
    }
} // namespace

namespace ecs
{
    PrefabId World::create_prefab()
    {
        if (foreign_running())
        {
            note_foreign_system();
            return kNullPrefab;
        }

        if (impl_->prefabs_ == nullptr)
        {
            impl_->prefabs_ = std::make_unique<detail::PrefabStore>();
        }

        PrefabId created{};
        const EStatus status = impl_->prefabs_->create_graph(created);

        if (status != EStatus::Ok)
        {
            note_status(status, "CapacityExceeded");
            return kNullPrefab;
        }

        return created;
    }

    Result<PrefabId> World::derive_prefab(PrefabId base)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return Result<PrefabId>::err(EStatus::AccessConflict, "cross-world");
        }

        if (impl_->prefabs_ == nullptr)
        {
            return Result<PrefabId>::err(EStatus::NotFound, "NotFound");
        }

        PrefabId created{};
        const EStatus status = impl_->prefabs_->copy_graph(base, created);

        if (status != EStatus::Ok)
        {
            const char* message = "NotFound";

            if (status == EStatus::CapacityExceeded)
            {
                message = "CapacityExceeded";
            }
            else if (status == EStatus::Internal)
            {
                message = "Internal";
            }

            return Result<PrefabId>::err(status, message);
        }

        return Result<PrefabId>::ok(created);
    }

    Result<PrefabId> World::prefab_node(PrefabId member, std::uint32_t ordinal) const
    {
        if (foreign_running())
        {
            note_foreign_system();
            return Result<PrefabId>::err(EStatus::AccessConflict, "cross-world");
        }

        if (impl_->prefabs_ == nullptr)
        {
            return Result<PrefabId>::err(EStatus::NotFound, "NotFound");
        }

        const PrefabId node = impl_->prefabs_->node_at(member, ordinal);

        if (!impl_->prefabs_->alive(node))
        {
            return Result<PrefabId>::err(EStatus::NotFound, "NotFound");
        }

        return Result<PrefabId>::ok(node);
    }

    Result<PrefabId> World::prefab_add_node(PrefabId member)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return Result<PrefabId>::err(EStatus::AccessConflict, "cross-world");
        }

        if (impl_->prefabs_ == nullptr)
        {
            return Result<PrefabId>::err(EStatus::NotFound, "NotFound");
        }

        PrefabId created{};
        const EStatus status = impl_->prefabs_->add_node(member, created);

        if (status != EStatus::Ok)
        {
            const char* message =
                status == EStatus::CapacityExceeded ? "CapacityExceeded" : "NotFound";
            return Result<PrefabId>::err(status, message);
        }

        return Result<PrefabId>::ok(created);
    }

    EStatus World::destroy_prefab(PrefabId id)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (impl_->prefabs_ == nullptr)
        {
            return EStatus::NotFound;
        }

        return impl_->prefabs_->destroy_graph(id);
    }

    EStatus World::prefab_set_impl(PrefabId id,
                                   const void* type_key,
                                   const void* bytes,
                                   std::uint32_t size)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (!impl_->built_)
        {
            return EStatus::WorldNotBuilt;
        }

        if (impl_->prefabs_ == nullptr)
        {
            return EStatus::NotFound;
        }

        ComponentTypeId type = 0;
        EStatus status = EStatus::Ok;

        if (!impl_->resolve_regular(type_key, type, status))
        {
            return status;
        }

        return impl_->prefabs_->set_component(id, type, bytes, size);
    }

    EStatus World::prefab_remove_impl(PrefabId id, const void* type_key)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (!impl_->built_ || impl_->prefabs_ == nullptr)
        {
            return impl_->built_ ? EStatus::NotFound : EStatus::WorldNotBuilt;
        }

        ComponentTypeId type = 0;
        EStatus status = EStatus::Ok;

        if (!impl_->resolve_regular(type_key, type, status))
        {
            return status;
        }

        return impl_->prefabs_->remove_component(id, type);
    }

    EStatus World::prefab_relate_impl(PrefabId source, PrefabId target, const void* type_key)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (!impl_->built_ || impl_->prefabs_ == nullptr || impl_->relations_ == nullptr)
        {
            return impl_->built_ ? EStatus::NotFound : EStatus::WorldNotBuilt;
        }

        std::uint16_t relation = 0;

        if (!impl_->relations_->find_id(type_key, relation))
        {
            return EStatus::InvalidComponent;
        }

        return impl_->prefabs_->add_relation(source,
                                             target,
                                             relation,
                                             impl_->relations_->exclusive_at(relation));
    }

    Entity World::instantiate_now(PrefabId id,
                                  EStatus& status,
                                  const PrefabPatch* patches,
                                  std::uint32_t patch_count)
    {
        status = EStatus::Ok;

        if (impl_->prefabs_ == nullptr || !impl_->prefabs_->alive(id))
        {
            status = EStatus::NotFound;
            return kNullEntity;
        }

        const std::uint32_t count = impl_->prefabs_->node_count(id);
        const EntityIndex cap =
            impl_->config_.max_entities < 1 ? 0 : impl_->config_.max_entities - 1;

        if (count == 0 || impl_->pool_.living_count() + count > cap)
        {
            status = EStatus::CapacityExceeded;
            return kNullEntity;
        }

        std::vector<Entity> created;
        created.reserve(count);

        for (std::uint32_t i = 0; i < count; ++i)
        {
            const Entity entity = create();

            if (entity.is_null())
            {
                status = EStatus::CapacityExceeded;
                return kNullEntity;
            }

            created.push_back(entity);
        }

        for (std::uint32_t i = 0; i < count; ++i)
        {
            const PrefabId node = impl_->prefabs_->node_at(id, i);
            std::vector<detail::PrefabStore::ComponentBlob> components;
            impl_->prefabs_->components_of(node, components);

            if (patch_count != 0)
            {
                apply_patches(components, i, patches, patch_count);
            }

            for (const detail::PrefabStore::ComponentBlob& blob : components)
            {
                const EStatus added = apply_add(created[i],
                                                blob.type,
                                                blob.bytes.empty() ? nullptr : blob.bytes.data(),
                                                static_cast<std::uint32_t>(blob.bytes.size()));

                if (added != EStatus::Ok)
                {
                    status = added;
                    return kNullEntity;
                }
            }
        }

        for (std::uint32_t i = 0; i < count; ++i)
        {
            const PrefabId node = impl_->prefabs_->node_at(id, i);
            std::vector<detail::PrefabStore::RelationLink> links;
            impl_->prefabs_->relations_of(node, links);

            for (const detail::PrefabStore::RelationLink& link : links)
            {
                std::uint32_t target_ordinal = 0;
                const std::uint32_t nodes = impl_->prefabs_->node_count(id);

                for (std::uint32_t ordinal = 0; ordinal < nodes; ++ordinal)
                {
                    if (impl_->prefabs_->node_at(id, ordinal).index == link.target)
                    {
                        target_ordinal = ordinal;
                        break;
                    }
                }

                const EStatus linked =
                    apply_add_relation(link.relation, created[i], created[target_ordinal]);

                if (linked != EStatus::Ok)
                {
                    status = linked;
                    return kNullEntity;
                }
            }
        }

        return created[impl_->prefabs_->ordinal_of(id)];
    }

    Entity World::instantiate(PrefabId id)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return kNullEntity;
        }

        if (!impl_->built_)
        {
            note_status(EStatus::WorldNotBuilt, "WorldNotBuilt");
            return kNullEntity;
        }

        if (impl_->prefabs_ == nullptr || !impl_->prefabs_->alive(id))
        {
            note_status(EStatus::NotFound, "NotFound");
            return kNullEntity;
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            Entity pending{};
            const std::uint32_t extra =
                impl_->prefabs_->node_count(id) > 0 ? impl_->prefabs_->node_count(id) - 1 : 0;
            const EStatus status =
                buf->instantiate(*this, id.index, id.generation, 1, extra, &pending);

            if (status != EStatus::Ok)
            {
                note_status(status, "CapacityExceeded");
                return kNullEntity;
            }

            return pending;
        }

        EStatus status = EStatus::Ok;
        const Entity entity = instantiate_now(id, status);

        if (status != EStatus::Ok)
        {
            note_status(status, status == EStatus::NotFound ? "NotFound" : "CapacityExceeded");
        }

        return entity;
    }

    EStatus World::instantiate_n(PrefabId id, std::uint32_t count, Entity* out)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (count == 0)
        {
            return EStatus::Ok;
        }

        if (out == nullptr)
        {
            return EStatus::InvalidEntity;
        }

        if (!impl_->built_)
        {
            return EStatus::WorldNotBuilt;
        }

        if (impl_->prefabs_ == nullptr || !impl_->prefabs_->alive(id))
        {
            return EStatus::NotFound;
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            const std::uint32_t nodes = impl_->prefabs_->node_count(id);
            const std::uint32_t extra = nodes > 1 ? (nodes - 1) * count : 0;
            return buf->instantiate(*this, id.index, id.generation, count, extra, out);
        }

        for (std::uint32_t i = 0; i < count; ++i)
        {
            EStatus status = EStatus::Ok;
            out[i] = instantiate_now(id, status);

            if (status != EStatus::Ok)
            {
                return status;
            }
        }

        return EStatus::Ok;
    }

    EStatus World::instantiate_patched(PrefabId id,
                                       std::uint32_t copies,
                                       Entity* out,
                                       PrefabPatch* patches,
                                       std::uint32_t patch_count)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        EStatus status = EStatus::Ok;

        if (copies == 0)
        {
            return status;
        }

        if (out == nullptr)
        {
            status = EStatus::InvalidEntity;
        }
        else if (!impl_->built_)
        {
            status = EStatus::WorldNotBuilt;
        }
        else if (impl_->prefabs_ == nullptr || !impl_->prefabs_->alive(id))
        {
            status = EStatus::NotFound;
        }

        for (std::uint32_t i = 0; i < patch_count && status == EStatus::Ok; ++i)
        {
            PrefabPatch& patch = patches[i];
            patch.ordinal = impl_->prefabs_->ordinal_of(patch.node);

            if (!impl_->prefabs_->alive(patch.node) ||
                impl_->prefabs_->graph_of(patch.node) != impl_->prefabs_->graph_of(id))
            {
                status = EStatus::NotFound;
            }
            else if (impl_->resolve_regular(patch.key, patch.type, status) &&
                     impl_->components_.type_at(patch.type).size != patch.size)
            {
                status = EStatus::InvalidComponent;
            }
        }

        if (status == EStatus::Ok)
        {
            if (Commands* buf = impl_->active_commands(impl_->current_commands_))
            {
                const std::uint32_t nodes = impl_->prefabs_->node_count(id);
                const std::uint32_t extra = nodes > 1 ? (nodes - 1) * copies : 0;
                status = buf->instantiate(*this, id.index, id.generation, copies, extra, out);

                if (status == EStatus::Ok)
                {
                    buf->patch_instantiate(patches, patch_count);

                    for (std::uint32_t i = 0; i < patch_count; ++i)
                    {
                        const auto offsets = entity_offsets_for(patches[i].key);

                        if (!offsets.empty())
                        {
                            buf->note_last_patch_fields(i,
                                                        offsets.data(),
                                                        static_cast<std::uint32_t>(offsets.size()));
                        }
                    }
                }
            }
            else
            {
                for (std::uint32_t i = 0; i < copies && status == EStatus::Ok; ++i)
                {
                    out[i] = instantiate_now(id, status, patches, patch_count);
                }
            }
        }

        if (status != EStatus::Ok)
        {
            note_status(status, status_name(status));
        }

        return status;
    }

    EStatus World::CommandSink::instantiate_prefab(std::uint32_t index,
                                                   std::uint32_t generation,
                                                   Entity& out,
                                                   const PrefabPatch* patches,
                                                   std::uint32_t patch_count)
    {
        EStatus status = EStatus::Ok;
        out = world_->instantiate_now(PrefabId{index, generation}, status, patches, patch_count);
        return status;
    }
} // namespace ecs
