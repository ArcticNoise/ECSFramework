#include "array_hooks.hpp"
#include "prefab_store.hpp"
#include "world_impl.hpp"

#include <ecs/CommandSink.hpp>

#include <vector>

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

        if (detail::arrays_engaged())
        {
            arrays_drop_prefab(id);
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

    Entity World::instantiate_now(PrefabId id, EStatus& status)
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

            if (detail::arrays_engaged())
            {
                arrays_copy_prefab(node, created[i]);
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

    EStatus World::CommandSink::instantiate_prefab(std::uint32_t index,
                                                   std::uint32_t generation,
                                                   Entity& out)
    {
        EStatus status = EStatus::Ok;
        out = world_->instantiate_now(PrefabId{index, generation}, status);
        return status;
    }
} // namespace ecs
