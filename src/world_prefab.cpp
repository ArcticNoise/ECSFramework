#include "prefab_store.hpp"
#include "world_impl.hpp"

#include <ecs/CommandSink.hpp>

#include <algorithm>
#include <cstring>
#include <vector>

namespace ecs::detail
{
    static void merge_prefab_overrides(std::vector<PrefabStore::ComponentBlob>& components,
                                       PrefabId node,
                                       const std::uint32_t* node_indices,
                                       const std::uint32_t* node_generations,
                                       const ComponentTypeId* types,
                                       const void* const* bytes,
                                       const std::uint32_t* sizes,
                                       std::uint32_t override_count)
    {
        for (std::uint32_t index = 0; index < override_count; ++index)
        {
            if (node_indices[index] != node.index || node_generations[index] != node.generation)
            {
                continue;
            }

            PrefabStore::ComponentBlob* slot = nullptr;

            for (PrefabStore::ComponentBlob& blob : components)
            {
                if (blob.type == types[index])
                {
                    slot = &blob;
                    break;
                }
            }

            if (slot == nullptr)
            {
                components.emplace_back();
                components.back().type = types[index];
                slot = &components.back();
            }

            slot->bytes.assign(sizes[index], std::byte{0});

            if (sizes[index] != 0)
            {
                std::memcpy(slot->bytes.data(), bytes[index], sizes[index]);
            }
        }

        std::sort(
            components.begin(),
            components.end(),
            [](const PrefabStore::ComponentBlob& left, const PrefabStore::ComponentBlob& right)
            {
                return left.type < right.type;
            });
    }
} // namespace ecs::detail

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

    const char* World::instantiate_override_message(EStatus status)
    {
        switch (status)
        {
        case EStatus::NotFound:
            return "NotFound";
        case EStatus::InvalidComponent:
            return "InvalidComponent";
        case EStatus::IsSingleton:
            return "IsSingleton";
        case EStatus::CapacityExceeded:
            return "CapacityExceeded";
        case EStatus::WorldNotBuilt:
            return "WorldNotBuilt";
        case EStatus::InvalidEntity:
            return "InvalidEntity";
        default:
            return "InvalidComponent";
        }
    }

    EStatus World::check_instantiate_overrides(PrefabId id,
                                               const std::uint32_t* node_indices,
                                               const std::uint32_t* node_generations,
                                               const ComponentTypeId* types,
                                               const void* const* bytes,
                                               const std::uint32_t* sizes,
                                               std::uint32_t override_count) const
    {
        if (override_count == 0)
        {
            return EStatus::Ok;
        }

        if (node_indices == nullptr || node_generations == nullptr || types == nullptr ||
            sizes == nullptr || bytes == nullptr || impl_->prefabs_ == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        const std::uint32_t graph = impl_->prefabs_->graph_of(id);

        if (graph == 0)
        {
            return EStatus::NotFound;
        }

        for (std::uint32_t index = 0; index < override_count; ++index)
        {
            const PrefabId node{node_indices[index], node_generations[index]};

            if (!impl_->prefabs_->alive(node) || impl_->prefabs_->graph_of(node) != graph)
            {
                return EStatus::NotFound;
            }

            EStatus valid = EStatus::Ok;

            if (!impl_->validate_regular_id(types[index], valid))
            {
                return valid;
            }

            const auto info = impl_->components_.type_at(types[index]);

            if (sizes[index] != info.size)
            {
                return EStatus::InvalidComponent;
            }

            if (sizes[index] != 0 && bytes[index] == nullptr)
            {
                return EStatus::InvalidComponent;
            }
        }

        return EStatus::Ok;
    }

    Entity World::instantiate_now(PrefabId id,
                                  EStatus& status,
                                  const std::uint32_t* node_indices,
                                  const std::uint32_t* node_generations,
                                  const ComponentTypeId* types,
                                  const void* const* bytes,
                                  const std::uint32_t* sizes,
                                  std::uint32_t override_count)
    {
        status = EStatus::Ok;

        if (impl_->prefabs_ == nullptr || !impl_->prefabs_->alive(id))
        {
            status = EStatus::NotFound;
            return kNullEntity;
        }

        if (override_count != 0)
        {
            status = check_instantiate_overrides(id,
                                                 node_indices,
                                                 node_generations,
                                                 types,
                                                 bytes,
                                                 sizes,
                                                 override_count);

            if (status != EStatus::Ok)
            {
                return kNullEntity;
            }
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

            if (override_count != 0)
            {
                detail::merge_prefab_overrides(components,
                                               node,
                                               node_indices,
                                               node_generations,
                                               types,
                                               bytes,
                                               sizes,
                                               override_count);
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

    EStatus World::instantiate_with_overrides(PrefabId id,
                                              std::uint32_t copies,
                                              Entity* out,
                                              const PrefabId* nodes,
                                              const void* const* type_keys,
                                              const void* const* bytes,
                                              const std::uint32_t* sizes,
                                              std::uint32_t override_count)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (copies == 0)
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

        if (override_count == 0 || nodes == nullptr || type_keys == nullptr || sizes == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        std::vector<std::uint32_t> indices(override_count);
        std::vector<std::uint32_t> generations(override_count);
        std::vector<ComponentTypeId> resolved(override_count);
        std::vector<const void*> ptrs(override_count);
        std::vector<std::uint32_t> stored(override_count);

        for (std::uint32_t index = 0; index < override_count; ++index)
        {
            if (!impl_->prefabs_->alive(nodes[index]))
            {
                return EStatus::NotFound;
            }

            ComponentTypeId type = 0;
            EStatus resolved_status = EStatus::Ok;

            if (!impl_->resolve_regular(type_keys[index], type, resolved_status))
            {
                return resolved_status;
            }

            const auto info = impl_->components_.type_at(type);

            if (sizes[index] != info.size)
            {
                return EStatus::InvalidComponent;
            }

            if (info.size != 0 && (bytes == nullptr || bytes[index] == nullptr))
            {
                return EStatus::InvalidComponent;
            }

            indices[index] = nodes[index].index;
            generations[index] = nodes[index].generation;
            resolved[index] = type;
            stored[index] = info.size;
            ptrs[index] = info.size == 0 ? nullptr : bytes[index];
        }

        const EStatus checked = check_instantiate_overrides(id,
                                                            indices.data(),
                                                            generations.data(),
                                                            resolved.data(),
                                                            ptrs.data(),
                                                            stored.data(),
                                                            override_count);

        if (checked != EStatus::Ok)
        {
            return checked;
        }

        if (Commands* buf = impl_->active_commands(impl_->current_commands_))
        {
            const std::uint32_t node_count = impl_->prefabs_->node_count(id);
            const std::uint32_t extra = node_count > 1 ? (node_count - 1) * copies : 0;
            return buf->instantiate(*this,
                                    id.index,
                                    id.generation,
                                    copies,
                                    extra,
                                    out,
                                    indices.data(),
                                    generations.data(),
                                    resolved.data(),
                                    ptrs.data(),
                                    stored.data(),
                                    override_count);
        }

        for (std::uint32_t copy = 0; copy < copies; ++copy)
        {
            EStatus status = EStatus::Ok;
            out[copy] = instantiate_now(id,
                                        status,
                                        indices.data(),
                                        generations.data(),
                                        resolved.data(),
                                        ptrs.data(),
                                        stored.data(),
                                        override_count);

            if (status != EStatus::Ok)
            {
                return status;
            }
        }

        return EStatus::Ok;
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

    EStatus World::CommandSink::instantiate_prefab(std::uint32_t index,
                                                   std::uint32_t generation,
                                                   Entity& out,
                                                   const std::uint32_t* node_indices,
                                                   const std::uint32_t* node_generations,
                                                   const ComponentTypeId* types,
                                                   const void* const* bytes,
                                                   const std::uint32_t* sizes,
                                                   std::uint32_t override_count)
    {
        EStatus status = EStatus::Ok;
        out = world_->instantiate_now(PrefabId{index, generation},
                                      status,
                                      node_indices,
                                      node_generations,
                                      types,
                                      bytes,
                                      sizes,
                                      override_count);
        return status;
    }
} // namespace ecs
