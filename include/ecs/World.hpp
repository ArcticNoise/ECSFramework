#pragma once

#include <ecs/ArrayTraits.hpp>
#include <ecs/ColumnSpan.hpp>
#include <ecs/ComponentSerializer.hpp>
#include <ecs/ComponentTraits.hpp>
#include <ecs/ComponentTypeId.hpp>
#include <ecs/EComponentFlags.hpp>
#include <ecs/ELoadMode.hpp>
#include <ecs/EPhase.hpp>
#include <ecs/ERelationCleanup.hpp>
#include <ecs/ERelationFlags.hpp>
#include <ecs/EStatus.hpp>
#include <ecs/Entity.hpp>
#include <ecs/EntityIndex.hpp>
#include <ecs/EntityObserverId.hpp>
#include <ecs/FrameIndex.hpp>
#include <ecs/MessageTraits.hpp>
#include <ecs/ObserverId.hpp>
#include <ecs/OnAdded.hpp>
#include <ecs/OnArrayAdded.hpp>
#include <ecs/OnArrayModified.hpp>
#include <ecs/OnArrayRemoved.hpp>
#include <ecs/OnModified.hpp>
#include <ecs/OnRelationAdded.hpp>
#include <ecs/OnRelationModified.hpp>
#include <ecs/OnRelationRemoved.hpp>
#include <ecs/OnRemoved.hpp>
#include <ecs/PrefabId.hpp>
#include <ecs/PrefabOverride.hpp>
#include <ecs/Query.hpp>
#include <ecs/QueryTerm.hpp>
#include <ecs/RelationQuery.hpp>
#include <ecs/RelationTraits.hpp>
#include <ecs/Result.hpp>
#include <ecs/SaveSelection.hpp>
#include <ecs/SystemContext.hpp>
#include <ecs/SystemDependsOn.hpp>
#include <ecs/SystemExcludes.hpp>
#include <ecs/SystemForEachType.hpp>
#include <ecs/SystemId.hpp>
#include <ecs/SystemReads.hpp>
#include <ecs/SystemTraits.hpp>
#include <ecs/SystemWrites.hpp>
#include <ecs/WorldConfig.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace ecs
{
    inline constexpr std::uint32_t kMaxEntityName = 64;

    class World
    {
    public:
        explicit World(WorldConfig config = {});
        World(const World&) = delete;
        World& operator=(const World&) = delete;
        World(World&&) noexcept;
        World& operator=(World&&) noexcept;
        ~World();

        class TestAccess;
        class CommandSink;

        // A PrefabOverride with its type erased, as instantiate_n passes it on. The World fills
        // `ordinal` and `type`; command playback carries only those, the size, and the bytes.
        struct PrefabPatch
        {
            PrefabId node{};
            std::uint32_t ordinal = 0;
            ComponentTypeId type = 0;
            std::uint32_t size = 0;
            const void* key = nullptr;
            const void* bytes = nullptr;
        };

        template <typename T>
        EStatus register_component()
        {
            static_assert(std::is_trivially_copyable_v<T>);
            static_assert(std::is_trivially_destructible_v<T>);
            const void* presence = nullptr;

            if constexpr (std::is_empty_v<T>)
            {
                presence = &shared_empty<T>();
            }

            return register_component_impl(component_type_key<T>(),
                                           ComponentTraits<T>::name(),
                                           ComponentTraits<T>::flags(),
                                           component_stored_size<T>(),
                                           static_cast<std::uint32_t>(alignof(T)),
                                           presence);
        }

        template <typename T>
        EStatus register_system()
        {
            static_assert(std::is_default_constructible_v<T>);
            static_assert(requires(T& sys, SystemContext& ctx) { sys.update(ctx); });

            using WritesT = typename SystemWrites<T>::type;
            using ReadsT = typename SystemReads<T>::type;
            using ExcludesT = typename SystemExcludes<T>::type;
            using DependsT = typename SystemDependsOn<T>::type;

            const void* write_keys[system_pack_count_v<WritesT> + 1]{};
            const void* read_keys[system_pack_count_v<ReadsT> + 1]{};
            const void* exclude_keys[system_pack_count_v<ExcludesT> + 1]{};
            const void* depend_keys[system_pack_count_v<DependsT> + 1]{};
            std::size_t nw = 0;
            std::size_t nr = 0;
            std::size_t ne = 0;
            std::size_t nd = 0;

            SystemForEachType<WritesT>::apply(
                [&](auto tag)
                {
                    using C = typename decltype(tag)::type;
                    write_keys[nw++] = component_type_key<C>();
                });
            SystemForEachType<ReadsT>::apply(
                [&](auto tag)
                {
                    using C = typename decltype(tag)::type;
                    read_keys[nr++] = component_type_key<C>();
                });
            SystemForEachType<ExcludesT>::apply(
                [&](auto tag)
                {
                    using C = typename decltype(tag)::type;
                    exclude_keys[ne++] = component_type_key<C>();
                });
            SystemForEachType<DependsT>::apply(
                [&](auto tag)
                {
                    using S = typename decltype(tag)::type;
                    depend_keys[nd++] = system_type_key<S>();
                });

            SystemRegDesc desc{};
            desc.type_key = system_type_key<T>();
            desc.name = SystemTraits<T>::name();
            desc.phase = SystemTraits<T>::phase();
            desc.size = static_cast<std::uint32_t>(sizeof(T));
            desc.align = static_cast<std::uint32_t>(alignof(T));
            desc.construct = &system_construct<T>;
            desc.destruct = &system_destruct<T>;
            desc.update = &system_call_update<T>;
            desc.writes = write_keys;
            desc.write_count = nw;
            desc.reads = read_keys;
            desc.read_count = nr;
            desc.excludes = exclude_keys;
            desc.exclude_count = ne;
            desc.depends_on = depend_keys;
            desc.depends_on_count = nd;
            return register_system_impl(desc);
        }

        EStatus build();
        EStatus update(float dt);
        [[nodiscard]] const char* last_error() const;
        [[nodiscard]] EStatus last_status() const;
        [[nodiscard]] FrameIndex frame() const;

        template <typename T>
        [[nodiscard]] Result<ComponentTypeId> component_id() const
        {
            return component_id_impl(component_type_key<T>());
        }

        template <typename T>
        [[nodiscard]] Result<SystemId> system_id() const
        {
            return system_id_impl(system_type_key<T>());
        }

        [[nodiscard]] Entity create();
        EStatus create_n(std::uint32_t count, Entity* out);

        template <typename T, typename... Rest>
        EStatus create_n(std::uint32_t count, Entity* out, const T& first, const Rest&... rest)
        {
            constexpr std::uint32_t n = 1 + static_cast<std::uint32_t>(sizeof...(Rest));
            const void* keys[] = {component_type_key<T>(), component_type_key<Rest>()...};
            const void* bytes[] = {&first, &rest...};
            const std::uint32_t sizes[] = {component_stored_size<T>(),
                                           component_stored_size<Rest>()...};
            return create_n_impl(count, out, keys, bytes, sizes, n);
        }

        [[nodiscard]] Entity clone(Entity source);
        EStatus set_enabled(Entity entity, bool enabled);
        [[nodiscard]] bool is_enabled(Entity entity) const;
        EStatus set_name(Entity entity, std::string_view name);
        EStatus clear_name(Entity entity);
        [[nodiscard]] std::string_view name(Entity entity) const;
        [[nodiscard]] Entity find_by_name(std::string_view name) const;
        EStatus reset();
        EStatus destroy(Entity entity);
        [[nodiscard]] bool alive(Entity entity) const;
        [[nodiscard]] const WorldConfig& config() const;
        [[nodiscard]] EntityIndex living_count() const;
        [[nodiscard]] std::uint64_t state_hash() const;

        template <typename T>
        EStatus set_serializer(const ComponentSerializer& serializer)
        {
            return set_serializer_impl(component_type_key<T>(), serializer);
        }

        template <typename T, typename... Members>
        EStatus set_entity_offsets(Members T::*... fields)
        {
            static_assert(sizeof...(Members) > 0);
            static_assert((std::is_same_v<Members, Entity> && ...));
            static_assert(std::is_standard_layout_v<T>);
            const std::uint32_t offsets[] = {entity_member_offset(fields)...};
            return set_entity_offsets_impl(component_type_key<T>(),
                                           component_stored_size<T>(),
                                           offsets,
                                           static_cast<std::uint32_t>(sizeof...(Members)));
        }

        template <typename T>
        EStatus set_entity_offsets(const std::uint32_t* offsets, std::uint32_t count)
        {
            return set_entity_offsets_impl(component_type_key<T>(),
                                           component_stored_size<T>(),
                                           offsets,
                                           count);
        }

        [[nodiscard]] Result<std::vector<std::byte>> save(
            const SaveSelection& selection = {}) const;
        EStatus load(std::span<const std::byte> bytes, ELoadMode mode = ELoadMode::RestoreIds);

        [[nodiscard]] PrefabId create_prefab();
        [[nodiscard]] Result<PrefabId> derive_prefab(PrefabId base);
        [[nodiscard]] Result<PrefabId> prefab_node(PrefabId member, std::uint32_t ordinal) const;
        [[nodiscard]] Result<PrefabId> prefab_add_node(PrefabId member);
        EStatus destroy_prefab(PrefabId id);

        template <typename T>
        EStatus prefab_set(PrefabId id, const T& value)
        {
            return prefab_set_impl(id, component_type_key<T>(), &value, component_stored_size<T>());
        }

        template <typename T>
        EStatus prefab_remove(PrefabId id)
        {
            return prefab_remove_impl(id, component_type_key<T>());
        }

        template <typename R>
        EStatus prefab_relate(PrefabId source, PrefabId target)
        {
            return prefab_relate_impl(source, target, component_type_key<R>());
        }

        [[nodiscard]] Entity instantiate(PrefabId id);
        EStatus instantiate_n(PrefabId id, std::uint32_t count, Entity* out);

        template <typename T, typename... Rest>
        [[nodiscard]] Entity instantiate(PrefabId id,
                                         const PrefabOverride<T>& first,
                                         const PrefabOverride<Rest>&... rest)
        {
            Entity entity = kNullEntity;
            return instantiate_n(id, 1, &entity, first, rest...) == EStatus::Ok ? entity
                                                                                : kNullEntity;
        }

        template <typename T, typename... Rest>
        EStatus instantiate_n(PrefabId id,
                              std::uint32_t count,
                              Entity* out,
                              const PrefabOverride<T>& first,
                              const PrefabOverride<Rest>&... rest)
        {
            static_assert(std::is_trivially_copyable_v<T> &&
                          (std::is_trivially_copyable_v<Rest> && ...));
            PrefabPatch patches[] = {{first.node,
                                      0,
                                      0,
                                      component_stored_size<T>(),
                                      component_type_key<T>(),
                                      &first.value},
                                     {rest.node,
                                      0,
                                      0,
                                      component_stored_size<Rest>(),
                                      component_type_key<Rest>(),
                                      &rest.value}...};
            return instantiate_patched(id,
                                       count,
                                       out,
                                       patches,
                                       static_cast<std::uint32_t>(1 + sizeof...(Rest)));
        }

        template <typename T>
        EStatus add(Entity entity, const T& value = {})
        {
            const void* key = component_type_key<T>();
            const void* bytes = &value;
            const std::uint32_t size = component_stored_size<T>();
            return add_impl(entity, &key, &bytes, &size, 1);
        }

        template <typename T, typename U, typename... Rest>
        EStatus add(Entity entity, const T& first, const U& second, const Rest&... rest)
        {
            constexpr std::uint32_t count = 2 + static_cast<std::uint32_t>(sizeof...(Rest));
            const void* keys[] = {component_type_key<T>(),
                                  component_type_key<U>(),
                                  component_type_key<Rest>()...};
            const void* bytes[] = {&first, &second, &rest...};
            const std::uint32_t sizes[] = {component_stored_size<T>(),
                                           component_stored_size<U>(),
                                           component_stored_size<Rest>()...};
            return add_impl(entity, keys, bytes, sizes, count);
        }

        template <typename T>
        EStatus set(Entity entity, const T& value)
        {
            return set_impl(entity, component_type_key<T>(), &value, component_stored_size<T>());
        }

        template <typename... Ts>
        EStatus remove(Entity entity)
        {
            static_assert(sizeof...(Ts) > 0, "remove needs at least one component type");
            const void* keys[] = {component_type_key<Ts>()...};
            return remove_impl(entity, keys, static_cast<std::uint32_t>(sizeof...(Ts)));
        }

        template <typename T>
        [[nodiscard]] bool has(Entity entity) const
        {
            return has_impl(entity, component_type_key<T>());
        }

        template <typename T>
        [[nodiscard]] const T* get(Entity entity) const
        {
            const void* ptr = get_impl(entity, component_type_key<T>());

            if (ptr == nullptr)
            {
                return nullptr;
            }

            if constexpr (std::is_empty_v<T>)
            {
                return &shared_empty<T>();
            }

            return static_cast<const T*>(ptr);
        }

        template <typename T>
        [[nodiscard]] T* get_mut(Entity entity)
        {
            void* ptr = get_mut_impl(entity, component_type_key<T>());

            if (ptr == nullptr)
            {
                return nullptr;
            }

            if constexpr (std::is_empty_v<T>)
            {
                return &shared_empty<T>();
            }

            return static_cast<T*>(ptr);
        }

        template <typename T>
        EStatus set_singleton(const T& value)
        {
            return set_singleton_impl(component_type_key<T>(), &value, component_stored_size<T>());
        }

        template <typename T>
        EStatus remove_singleton()
        {
            return remove_singleton_impl(component_type_key<T>());
        }

        template <typename T>
        [[nodiscard]] bool has_singleton() const
        {
            return has_singleton_impl(component_type_key<T>());
        }

        template <typename T>
        [[nodiscard]] const T* singleton() const
        {
            const void* ptr = singleton_impl(component_type_key<T>());

            if (ptr == nullptr)
            {
                return nullptr;
            }

            if constexpr (std::is_empty_v<T>)
            {
                return &shared_empty<T>();
            }

            return static_cast<const T*>(ptr);
        }

        template <typename T>
        [[nodiscard]] T* singleton_mut()
        {
            void* ptr = singleton_mut_impl(component_type_key<T>());

            if (ptr == nullptr)
            {
                return nullptr;
            }

            if constexpr (std::is_empty_v<T>)
            {
                return &shared_empty<T>();
            }

            return static_cast<T*>(ptr);
        }

        template <typename... Cs>
            requires((!is_relation_term_v<Cs> && ...))
        Query<Cs...> query()
        {
            return Query<Cs...>(this);
        }

        template <typename... Cs>
            requires((is_relation_any_v<Cs> || ... || false) && (!is_relation_to_v<Cs> && ...))
        RelationQuery<Cs...> query()
        {
            return RelationQuery<Cs...>(this, kNullEntity);
        }

        template <typename... Cs>
            requires(((is_relation_to_v<Cs> ? 1 : 0) + ... + 0) == 1)
        RelationQuery<Cs...> query(Entity target)
        {
            return RelationQuery<Cs...>(this, target);
        }

        template <typename... Cs>
        [[nodiscard]] std::size_t query_count() const;

        template <typename... Cs, typename Fn>
        void query_each(Fn&& fn);

        template <typename... Cs, typename Fn>
        void query_each_chunk(Fn&& fn);

        template <typename... Cs, typename Fn>
        void relation_query_each(Entity target, Fn&& fn);

        template <typename... Cs>
        [[nodiscard]] std::size_t relation_query_count(Entity target) const;

        template <typename... Cs, typename Fn>
        void query_parallel_each(Fn&& fn);

        template <typename... Cs, typename Fn>
        void query_parallel_each_chunk(Fn&& fn);

        template <typename Event, typename Fn>
        Result<ObserverId> observer(Fn&& fn)
        {
            using Traits = observer_event_traits<Event>;
            using C = typename Traits::component;
            using D = std::decay_t<Fn>;
            static_assert(std::is_trivially_copyable_v<C>);
            static_assert(std::is_trivially_destructible_v<C>);
            const std::size_t align = alignof(D) == 0 ? 1 : alignof(D);
            const std::size_t bytes = sizeof(D) == 0 ? 1 : sizeof(D);
            void* storage = ::operator new(bytes, std::align_val_t{align});
            ::new (storage) D(std::forward<Fn>(fn));
            ObserverId id = kNullObserver;
            void (*invoke)(void*, Entity, const void*) = nullptr;

            const void* event_key = component_type_key<C>();

            if constexpr (Traits::is_array)
            {
                invoke = &array_observer_invoke<D>;
                event_key = array_event_key<C>();
            }
            else if constexpr (Traits::is_relation)
            {
                invoke = &relation_observer_invoke<D>;
            }
            else
            {
                invoke = &observer_invoke<D, C>;
            }

            const EStatus status = observer_impl(Traits::kind,
                                                 event_key,
                                                 storage,
                                                 invoke,
                                                 &observer_destroy<D>,
                                                 Traits::is_array,
                                                 &id);

            if (status != EStatus::Ok)
            {
                return Result<ObserverId>::err(status);
            }

            return Result<ObserverId>::ok(id);
        }

        // OnAdded<T> / OnModified<T> / OnRemoved<T> for one entity. Relation and array
        // events are not accepted.
        template <typename Event, typename Fn>
        Result<EntityObserverId> observe(Entity entity, Fn&& fn)
        {
            using Traits = observer_event_traits<Event>;
            using C = typename Traits::component;
            using D = std::decay_t<Fn>;
            static_assert(!Traits::is_relation && !Traits::is_array);
            static_assert(std::is_trivially_copyable_v<C>);
            static_assert(std::is_trivially_destructible_v<C>);
            const std::size_t align = alignof(D) == 0 ? 1 : alignof(D);
            const std::size_t bytes = sizeof(D) == 0 ? 1 : sizeof(D);
            void* storage = ::operator new(bytes, std::align_val_t{align});
            ::new (storage) D(std::forward<Fn>(fn));
            EntityObserverId id = kNullEntityObserver;
            const EStatus status = observe_impl(entity,
                                                Traits::kind,
                                                component_type_key<C>(),
                                                storage,
                                                &observer_invoke<D, C>,
                                                &observer_destroy<D>,
                                                &id);

            if (status != EStatus::Ok)
            {
                return Result<EntityObserverId>::err(status);
            }

            return Result<EntityObserverId>::ok(id);
        }

        EStatus unobserve(EntityObserverId id);

        EStatus remove_observer(ObserverId id);

        template <typename R>
        EStatus register_relation()
        {
            static_assert(std::is_trivially_copyable_v<R>);
            static_assert(std::is_trivially_destructible_v<R>);
            return register_relation_impl(
                component_type_key<R>(),
                RelationTraits<R>::name(),
                RelationTraits<R>::cleanup(),
                RelationTraits<R>::flags(),
                component_stored_size<R>(),
                std::is_empty_v<R> ? 0u : static_cast<std::uint32_t>(alignof(R)));
        }

        template <typename R>
        EStatus add_relation(Entity source, Entity target, const R& payload = {})
        {
            return add_relation_impl(component_type_key<R>(),
                                     source,
                                     target,
                                     &payload,
                                     component_stored_size<R>());
        }

        template <typename R>
        EStatus set_relation(Entity source, Entity target, const R& payload)
        {
            return set_relation_impl(component_type_key<R>(),
                                     source,
                                     target,
                                     &payload,
                                     component_stored_size<R>());
        }

        template <typename R>
        [[nodiscard]] const R* get_relation(Entity source, Entity target) const
        {
            const void* ptr = get_relation_impl(component_type_key<R>(), source, target);

            if (ptr == nullptr)
            {
                return nullptr;
            }

            if constexpr (std::is_empty_v<R>)
            {
                return &shared_empty<R>();
            }

            return static_cast<const R*>(ptr);
        }

        template <typename R>
        EStatus remove_relation(Entity source, Entity target)
        {
            return remove_relation_impl(component_type_key<R>(), source, target);
        }

        template <typename R>
        [[nodiscard]] bool has_relation(Entity source, Entity target) const
        {
            return has_relation_impl(component_type_key<R>(), source, target);
        }

        template <typename R>
        [[nodiscard]] Entity relation_target(Entity source) const
        {
            return relation_target_impl(component_type_key<R>(), source);
        }

        template <typename R, typename Fn>
        void each_relation(Fn&& fn) const
        {
            each_relation_impl(component_type_key<R>(),
                               &fn,
                               [](void* user, Entity source, Entity target)
                               {
                                   (*static_cast<std::remove_reference_t<Fn>*>(user))(source,
                                                                                      target);
                               });
        }

        template <typename R, typename Fn>
        void each_relation_to(Entity target, Fn&& fn) const
        {
            each_relation_to_impl(component_type_key<R>(),
                                  target,
                                  &fn,
                                  [](void* user, Entity source)
                                  {
                                      (*static_cast<std::remove_reference_t<Fn>*>(user))(source);
                                  });
        }

        template <typename R, typename Fn>
        void each_relation_from(Entity source, Fn&& fn) const
        {
            each_relation_from_impl(component_type_key<R>(),
                                    source,
                                    &fn,
                                    [](void* user, Entity target)
                                    {
                                        (*static_cast<std::remove_reference_t<Fn>*>(user))(target);
                                    });
        }

        template <typename R, typename Fn>
        void each_descendants(Entity root, Fn&& fn) const
        {
            each_descendants_impl(component_type_key<R>(),
                                  root,
                                  &fn,
                                  [](void* user, Entity child)
                                  {
                                      (*static_cast<std::remove_reference_t<Fn>*>(user))(child);
                                  });
        }

        template <typename R, typename Fn>
        void each_ancestors(Entity child, Fn&& fn) const
        {
            each_ancestors_impl(component_type_key<R>(),
                                child,
                                &fn,
                                [](void* user, Entity parent)
                                {
                                    (*static_cast<std::remove_reference_t<Fn>*>(user))(parent);
                                });
        }

        template <typename R, typename Fn>
        void each_relation_added(Fn&& fn)
        {
            static_cast<void>(kInterestAdded<R>);
            each_relation_added_impl(component_type_key<R>(),
                                     &fn,
                                     [](void* user, Entity source, Entity target)
                                     {
                                         (*static_cast<std::remove_reference_t<Fn>*>(user))(source,
                                                                                            target);
                                     });
        }

        template <typename R, typename Fn>
        void each_relation_changed(Fn&& fn)
        {
            static_cast<void>(kInterestChanged<R>);
            each_relation_changed_impl(
                component_type_key<R>(),
                &fn,
                [](void* user, Entity source, Entity target)
                {
                    (*static_cast<std::remove_reference_t<Fn>*>(user))(source, target);
                });
        }

        template <typename T>
        EStatus register_message()
        {
            static_assert(std::is_trivially_copyable_v<T>);
            static_assert(std::is_trivially_destructible_v<T>);
            return register_message_impl(component_type_key<T>(),
                                         MessageTraits<T>::name(),
                                         static_cast<std::uint32_t>(sizeof(T)));
        }

        template <typename T>
        EStatus emit(const T& value = {})
        {
            return emit_impl(component_type_key<T>(),
                             &value,
                             static_cast<std::uint32_t>(sizeof(T)));
        }

        template <typename T>
        [[nodiscard]] std::uint32_t message_count() const
        {
            return message_count_impl(component_type_key<T>());
        }

        template <typename T, typename Fn>
        void each_message(Fn&& fn) const
        {
            each_message_impl(component_type_key<T>(),
                              &fn,
                              [](void* user, const void* bytes)
                              {
                                  T value{};

                                  if (bytes != nullptr)
                                  {
                                      std::memcpy(&value, bytes, sizeof(T));
                                  }

                                  (*static_cast<std::remove_reference_t<Fn>*>(user))(
                                      static_cast<const T&>(value));
                              });
        }

        template <typename T>
        EStatus register_array()
        {
            static_assert(std::is_trivially_copyable_v<T>);
            static_assert(std::is_trivially_destructible_v<T>);
            static_assert(!std::is_empty_v<T>);
            return register_array_impl(component_type_key<T>(),
                                       array_event_key<T>(),
                                       ArrayTraits<T>::name(),
                                       static_cast<std::uint32_t>(sizeof(T)),
                                       static_cast<std::uint32_t>(alignof(T)));
        }

        template <typename T>
        EStatus array_resize(Entity entity, std::uint32_t count)
        {
            return array_resize_impl(component_type_key<T>(), entity, count);
        }

        template <typename T>
        [[nodiscard]] std::uint32_t array_count(Entity entity) const
        {
            return array_count_impl(component_type_key<T>(), entity);
        }

        template <typename T>
        [[nodiscard]] std::span<const T> array(Entity entity) const
        {
            const void* bytes = nullptr;
            std::uint32_t count = 0;
            array_read_impl(component_type_key<T>(), entity, bytes, count);

            if (bytes == nullptr || count == 0)
            {
                return {};
            }

            return {static_cast<const T*>(bytes), count};
        }

        template <typename T>
        [[nodiscard]] std::span<T> array_mut(Entity entity)
        {
            void* bytes = nullptr;
            std::uint32_t count = 0;

            if (array_write_impl(component_type_key<T>(), entity, bytes, count) != EStatus::Ok ||
                bytes == nullptr || count == 0)
            {
                return {};
            }

            return {static_cast<T*>(bytes), count};
        }

        template <typename T>
        EStatus set_system_enabled(bool enabled)
        {
            return set_system_enabled_impl(system_type_key<T>(), enabled);
        }

        template <typename T>
        [[nodiscard]] bool system_enabled() const
        {
            return system_enabled_impl(system_type_key<T>());
        }

    private:
        class Commands;

        enum class EObserverKind : std::uint8_t
        {
            Added = 0,
            Modified = 1,
            Removed = 2,
        };

        template <typename E>
        struct observer_event_traits;

        template <typename T>
        struct observer_event_traits<OnAdded<T>>
        {
            using component = T;
            static constexpr EObserverKind kind = EObserverKind::Added;
            static constexpr bool is_relation = false;
            static constexpr bool is_array = false;
        };

        template <typename T>
        struct observer_event_traits<OnModified<T>>
        {
            using component = T;
            static constexpr EObserverKind kind = EObserverKind::Modified;
            static constexpr bool is_relation = false;
            static constexpr bool is_array = false;
        };

        template <typename T>
        struct observer_event_traits<OnRemoved<T>>
        {
            using component = T;
            static constexpr EObserverKind kind = EObserverKind::Removed;
            static constexpr bool is_relation = false;
            static constexpr bool is_array = false;
        };

        template <typename T>
        struct observer_event_traits<OnRelationAdded<T>>
        {
            using component = T;
            static constexpr EObserverKind kind = EObserverKind::Added;
            static constexpr bool is_relation = true;
            static constexpr bool is_array = false;
        };

        template <typename T>
        struct observer_event_traits<OnRelationModified<T>>
        {
            using component = T;
            static constexpr EObserverKind kind = EObserverKind::Modified;
            static constexpr bool is_relation = true;
            static constexpr bool is_array = false;
        };

        template <typename T>
        struct observer_event_traits<OnRelationRemoved<T>>
        {
            using component = T;
            static constexpr EObserverKind kind = EObserverKind::Removed;
            static constexpr bool is_relation = true;
            static constexpr bool is_array = false;
        };

        template <typename T>
        struct observer_event_traits<OnArrayAdded<T>>
        {
            using component = T;
            static constexpr EObserverKind kind = EObserverKind::Added;
            static constexpr bool is_relation = false;
            static constexpr bool is_array = true;
        };

        template <typename T>
        struct observer_event_traits<OnArrayModified<T>>
        {
            using component = T;
            static constexpr EObserverKind kind = EObserverKind::Modified;
            static constexpr bool is_relation = false;
            static constexpr bool is_array = true;
        };

        template <typename T>
        struct observer_event_traits<OnArrayRemoved<T>>
        {
            using component = T;
            static constexpr EObserverKind kind = EObserverKind::Removed;
            static constexpr bool is_relation = false;
            static constexpr bool is_array = true;
        };

        struct SystemRegDesc
        {
            const void* type_key = nullptr;
            const char* name = "";
            EPhase phase = EPhase::Update;
            std::uint32_t size = 0;
            std::uint32_t align = 0;
            void (*construct)(void*) = nullptr;
            void (*destruct)(void*) = nullptr;
            void (*update)(void*, SystemContext&) = nullptr;
            const void* const* writes = nullptr;
            std::size_t write_count = 0;
            const void* const* reads = nullptr;
            std::size_t read_count = 0;
            const void* const* excludes = nullptr;
            std::size_t exclude_count = 0;
            const void* const* depends_on = nullptr;
            std::size_t depends_on_count = 0;
        };

        struct QueryIds
        {
            const ComponentTypeId* writes = nullptr;
            std::size_t write_count = 0;
            const ComponentTypeId* reads = nullptr;
            std::size_t read_count = 0;
            const ComponentTypeId* excludes = nullptr;
            std::size_t exclude_count = 0;
            const ComponentTypeId* changed = nullptr;
            std::size_t changed_count = 0;
            const ComponentTypeId* added = nullptr;
            std::size_t added_count = 0;
            const ComponentTypeId* or_ids = nullptr;
            std::size_t or_id_count = 0;
            const std::uint32_t* or_groups = nullptr;
            std::size_t or_group_count = 0;
        };

        [[nodiscard]] EStatus query_resolve_type(const void* type_key, ComponentTypeId& id) const;
        void note_status(EStatus status, const char* message) const;
        void note_query_success() const;
        [[nodiscard]] EStatus check_declared_access(const void* type_key, bool write) const;
        [[nodiscard]] bool begin_query_iteration();
        void end_query_iteration(bool began);
        // Out of line so a query compiled into a shared library does not reference
        // t_running_world. A dlopened library that touches an executable thread-local
        // asks glibc for a static TLS block it may not have.
        [[nodiscard]] bool foreign_running() const noexcept;

        void note_foreign_system() const;
        static thread_local const World* t_running_world;
        [[nodiscard]] std::size_t query_copy_matches(const QueryIds& ids,
                                                     std::uint32_t* out,
                                                     std::size_t cap) const;
        void query_bind_columns(std::uint32_t archetype,
                                const ComponentTypeId* types,
                                const std::uint8_t* skip,
                                std::size_t count,
                                std::uint32_t* columns) const;
        template <bool Optional, typename... Opt>
        [[nodiscard]] bool query_bind_chunk(std::uint32_t archetype,
                                            std::uint32_t chunk,
                                            const std::uint32_t* columns,
                                            const std::uint8_t* skip,
                                            std::size_t count,
                                            void** bases,
                                            const Entity** entities,
                                            std::uint32_t* nrows,
                                            Opt... optional) const;
        [[nodiscard]] std::uint32_t query_chunk_count(std::uint32_t archetype) const;
        [[nodiscard]] std::uint32_t query_entity_count(std::uint32_t archetype) const;
        [[nodiscard]] bool query_tracks_modified() const;
        void query_fill_changed(std::uint32_t archetype, std::uint32_t column);
        [[nodiscard]] bool query_row_marked(std::uint32_t archetype,
                                            std::uint32_t chunk,
                                            std::uint32_t column,
                                            std::uint32_t local,
                                            bool added) const;
        [[nodiscard]] bool query_chunk_has_marks(std::uint32_t archetype,
                                                 std::uint32_t chunk,
                                                 const std::uint32_t* columns,
                                                 std::size_t count,
                                                 bool added) const;
        [[nodiscard]] bool query_any_disabled() const;
        [[nodiscard]] std::uint32_t query_archetype_disabled(std::uint32_t archetype) const;
        [[nodiscard]] const std::uint64_t* query_disabled_words(std::uint32_t archetype,
                                                                std::uint32_t chunk) const;
        void query_fill_changed_rows(std::uint32_t archetype, std::uint32_t column, bool disabled);

        [[nodiscard]] static bool row_disabled(const std::uint64_t* words, std::uint32_t local)
        {
            return words != nullptr && ((words[local >> 6u] >> (local & 63u)) & 1u) != 0;
        }

        // First row in [from, end) whose disabled bit equals `disabled`, or end.
        [[nodiscard]] static std::uint32_t next_row_with(const std::uint64_t* words,
                                                         std::uint32_t from,
                                                         std::uint32_t end,
                                                         bool disabled)
        {
            while (from < end)
            {
                const std::uint64_t word = disabled ? words[from >> 6u] : ~words[from >> 6u];
                const std::uint64_t ahead = word >> (from & 63u);

                if (ahead != 0)
                {
                    return std::min(end,
                                    from + static_cast<std::uint32_t>(std::countr_zero(ahead)));
                }

                from = (from | 63u) + 1u;
            }

            return end;
        }
        EStatus set_enabled_now(Entity entity, bool enabled);

        // Not a component id: the registry stops at 65535 types, ids 0..65534.
        static constexpr ComponentTypeId kNoTermType = 0xffffu;

        [[nodiscard]] bool find_relation_id(const void* key, ComponentTypeId& id) const;
        [[nodiscard]] std::size_t query_archetype_total() const;
        [[nodiscard]] bool relation_source_in(Entity source,
                                              const std::uint32_t* matches,
                                              std::size_t count) const;
        void relation_sources(ComponentTypeId relation,
                              Entity target,
                              bool to,
                              void* user,
                              void (*fn)(void*, Entity)) const;
        [[nodiscard]] bool relation_has_target(ComponentTypeId relation, Entity source) const;
        [[nodiscard]] const void* relation_component(Entity source, ComponentTypeId type) const;
        [[nodiscard]] void* relation_payload(ComponentTypeId relation,
                                             Entity source,
                                             Entity target) const;
        void relation_payload_written(ComponentTypeId relation, Entity source, Entity target);
        [[nodiscard]] bool entity_column_marked(Entity entity,
                                                ComponentTypeId type,
                                                bool added) const;

        template <typename... Cs, typename Fn>
        void relation_walk(Entity target, bool iterate, Fn&& fn);

        template <typename Term, typename... Rest, typename Fn, typename... Acc>
        void relation_apply_row(Fn&& fn,
                                Entity source,
                                Entity relation_target,
                                ComponentTypeId relation,
                                const ComponentTypeId* types,
                                Acc&&... acc);

        template <typename... Cs>
        [[nodiscard]] bool collect_query_ids(ComponentTypeId* writes,
                                             std::size_t& write_count,
                                             ComponentTypeId* reads,
                                             std::size_t& read_count,
                                             ComponentTypeId* excludes,
                                             std::size_t& exclude_count,
                                             ComponentTypeId* changed,
                                             std::size_t& changed_count,
                                             ComponentTypeId* added,
                                             std::size_t& added_count,
                                             ComponentTypeId* or_ids,
                                             std::size_t& or_id_count,
                                             std::uint32_t* or_groups,
                                             std::size_t& or_group_count) const;

        template <typename... Ts>
        void collect_or_pack(std::type_identity<Or<Ts...>>,
                             bool& resolved,
                             ComponentTypeId* or_ids,
                             std::size_t& or_id_count,
                             std::uint32_t* or_groups,
                             std::size_t& or_group_count) const;

        template <typename T>
        static const void* component_type_key()
        {
            static const char key{};
            return &key;
        }

        template <typename T>
        static const void* array_event_key()
        {
            static const char key{};
            return &key;
        }

        template <typename T>
        static const void* system_type_key()
        {
            static const char key{};
            return &key;
        }

        // Instantiating Changed<T> / Added<T> ODR-uses these flags. Their dynamic
        // initializers run before main and record the type key for build().
        static void note_mark_interest(const void* key, bool changed, bool added);
        void apply_mark_interest();
        void note_resolved_changed(ComponentTypeId id) const;
        void note_resolved_added(ComponentTypeId id) const;

        template <typename T>
        static bool interest_changed_init()
        {
            note_mark_interest(component_type_key<T>(), true, false);
            return true;
        }

        template <typename T>
        static bool interest_added_init()
        {
            note_mark_interest(component_type_key<T>(), false, true);
            return true;
        }

        template <typename T>
        static inline const bool kInterestChanged = interest_changed_init<T>();

        template <typename T>
        static inline const bool kInterestAdded = interest_added_init<T>();

        template <typename Term>
        static void touch_mark_interest()
        {
            using Traits = QueryTerm<Term>;

            if constexpr (Traits::is_changed || Traits::is_added)
            {
                using C = typename Traits::component;

                if constexpr (Traits::is_changed)
                {
                    static_cast<void>(kInterestChanged<C>);
                }

                if constexpr (Traits::is_added)
                {
                    static_cast<void>(kInterestAdded<C>);
                }
            }
        }

        template <typename T>
        static void system_construct(void* p)
        {
            ::new (p) T();
        }

        template <typename T>
        static void system_destruct(void* p)
        {
            static_cast<T*>(p)->~T();
        }

        template <typename T>
        static void system_call_update(void* p, SystemContext& ctx)
        {
            static_cast<T*>(p)->update(ctx);
        }

        template <typename D, typename C>
        static void observer_invoke(void* fn, Entity e, const void* bytes)
        {
            if constexpr (std::is_empty_v<C>)
            {
                (*static_cast<D*>(fn))(e, shared_empty<C>());
            }
            else
            {
                (*static_cast<D*>(fn))(e, *static_cast<const C*>(bytes));
            }
        }

        template <typename D>
        static void relation_observer_invoke(void* fn, Entity source, const void* bytes)
        {
            const Entity target = *static_cast<const Entity*>(bytes);
            (*static_cast<D*>(fn))(source, target);
        }

        template <typename D>
        static void array_observer_invoke(void* fn, Entity entity, const void*)
        {
            (*static_cast<D*>(fn))(entity);
        }

        template <typename D>
        static void observer_destroy(void* fn)
        {
            static_cast<D*>(fn)->~D();
            const std::size_t align = alignof(D) == 0 ? 1 : alignof(D);
            ::operator delete(fn, std::align_val_t{align});
        }

        template <typename Fn>
        void for_query_archetypes(const QueryIds& ids, Fn&& fn) const;

        template <typename Fn, typename... Acc>
        void invoke_each(Fn&& fn, Entity entity, Acc&&... acc);

        template <typename Fn, typename... Spans>
        static void invoke_chunk(Fn&& fn,
                                 std::uint32_t count,
                                 const Entity* entities,
                                 Spans&&... spans);

        template <typename Term, typename... Rest, typename Fn, typename... Acc>
        void query_apply_row(Fn&& fn,
                             Entity entity,
                             void* const* bases,
                             const ComponentTypeId* types,
                             std::uint32_t local,
                             std::size_t index,
                             bool track,
                             Acc&&... acc);

        template <typename Term, typename... Rest, typename Fn, typename... Acc>
        void query_apply_spans(Fn&& fn,
                               void* const* bases,
                               const ComponentTypeId* types,
                               const Entity* entities,
                               std::uint32_t begin,
                               std::uint32_t count,
                               std::size_t index,
                               bool track,
                               Acc&&... acc);

        struct ParallelChunk
        {
            std::uint32_t archetype = 0;
            std::uint32_t chunk = 0;
        };

        void parallel_run(const ParallelChunk* chunks,
                          std::uint32_t count,
                          bool may_split,
                          void* user,
                          void (*run_range)(void* user,
                                            const ParallelChunk* items,
                                            std::uint32_t count));

        template <typename... Cs>
        [[nodiscard]] static constexpr int query_enable_mode()
        {
            if constexpr (sizeof...(Cs) == 0)
            {
                return 0;
            }
            else if constexpr ((std::is_same_v<Cs, OnlyDisabled> || ...))
            {
                return 2;
            }
            else if constexpr ((std::is_same_v<Cs, IncludeDisabled> || ...))
            {
                return 1;
            }
            else
            {
                return 0;
            }
        }

        template <int Mode, typename Fn>
        void query_emit_runs(Fn&& on_run,
                             std::uint32_t archetype,
                             std::uint32_t chunk,
                             void* const* bases,
                             const ComponentTypeId* types,
                             const Entity* entities,
                             std::uint32_t nrows,
                             bool track,
                             bool filter);

        template <int Mode, typename Fn>
        void query_emit_marked(Fn&& on_run,
                               std::uint32_t archetype,
                               std::uint32_t chunk,
                               void* const* bases,
                               const ComponentTypeId* types,
                               const Entity* entities,
                               std::uint32_t nrows,
                               const std::uint32_t* changed_cols,
                               std::size_t nchanged,
                               const std::uint32_t* added_cols,
                               std::size_t nadded);

        template <typename... Cs, typename Fn>
        void query_visit_runs(Fn&& on_run);

        template <typename... Cs, typename Fn>
        void query_parallel_visit(Fn&& on_run);

        EStatus observer_impl(EObserverKind kind,
                              const void* type_key,
                              void* fn,
                              void (*invoke)(void*, Entity, const void*),
                              void (*destroy)(void*),
                              bool array,
                              ObserverId* out);
        EStatus observe_impl(Entity entity,
                             EObserverKind kind,
                             const void* type_key,
                             void* fn,
                             void (*invoke)(void*, Entity, const void*),
                             void (*destroy)(void*),
                             EntityObserverId* out);
        EStatus remove_observer_now(ObserverId id);
        EStatus watch_activate(Entity entity, EntityObserverId id);
        EStatus watch_release(EntityObserverId id);
        void watch_free(std::uint32_t index);
        EStatus watches_prepare();
        void watches_drop(Entity entity);
        void watches_arm();
        void watches_free() noexcept;
        void extras_free() noexcept;
        EStatus set_system_enabled_impl(const void* key, bool enabled);
        [[nodiscard]] bool system_enabled_impl(const void* key) const;
        void apply_system_deferred(std::size_t system_index);
        void mark_modified(Entity entity, ComponentTypeId type);
        void mark_modified_at(std::uint32_t archetype, std::uint32_t row, ComponentTypeId type);
        void after_query_each();
        EStatus drain_observers();

        EStatus register_component_desc(const char* name,
                                        std::uint32_t size,
                                        std::uint32_t align,
                                        EComponentFlags flags);
        EStatus register_component_impl(const void* type_key,
                                        const char* name,
                                        EComponentFlags flags,
                                        std::uint32_t size,
                                        std::uint32_t align,
                                        const void* presence);
        Result<ComponentTypeId> component_id_impl(const void* type_key) const;
        EStatus register_system_impl(const SystemRegDesc& desc);
        Result<SystemId> system_id_impl(const void* type_key) const;
        Entity reserve_entity();
        EStatus commit_reserved(Entity entity);
        void note_pending(Entity pending, Entity real);
        void forget_pending_for(Entity real);
        [[nodiscard]] Entity resolve_pending(Entity entity) const;
        EStatus context_add(Commands* commands,
                            Entity entity,
                            const void* type_key,
                            const void* bytes,
                            std::uint32_t size);
        EStatus context_add_span(Commands* commands,
                                 Entity entity,
                                 const void* const* type_keys,
                                 const void* const* bytes,
                                 const std::uint32_t* sizes,
                                 std::uint32_t count);
        EStatus context_remove(Commands* commands, Entity entity, const void* type_key);
        EStatus context_remove_span(Commands* commands,
                                    Entity entity,
                                    const void* const* type_keys,
                                    std::uint32_t count);
        EStatus add_impl(Entity entity,
                         const void* const* type_keys,
                         const void* const* bytes,
                         const std::uint32_t* sizes,
                         std::uint32_t count);
        EStatus set_impl(Entity entity,
                         const void* type_key,
                         const void* bytes,
                         std::uint32_t size);
        EStatus remove_impl(Entity entity, const void* const* type_keys, std::uint32_t count);
        bool has_impl(Entity entity, const void* type_key) const;
        const void* get_impl(Entity entity, const void* type_key) const;
        void* get_mut_impl(Entity entity, const void* type_key);
        EStatus set_singleton_impl(const void* type_key, const void* bytes, std::uint32_t size);
        EStatus remove_singleton_impl(const void* type_key);
        bool has_singleton_impl(const void* type_key) const;
        EStatus register_relation_impl(const void* type_key,
                                       const char* name,
                                       ERelationCleanup cleanup,
                                       ERelationFlags flags,
                                       std::uint32_t payload_size,
                                       std::uint32_t payload_align);
        EStatus register_message_impl(const void* type_key, const char* name, std::uint32_t size);
        EStatus emit_impl(const void* type_key, const void* bytes, std::uint32_t size);
        [[nodiscard]] std::uint32_t message_count_impl(const void* type_key) const;
        void each_message_impl(const void* type_key,
                               void* user,
                               void (*fn)(void*, const void*)) const;
        EStatus add_relation_impl(const void* type_key,
                                  Entity source,
                                  Entity target,
                                  const void* payload,
                                  std::uint32_t payload_size);
        EStatus set_relation_impl(const void* type_key,
                                  Entity source,
                                  Entity target,
                                  const void* payload,
                                  std::uint32_t payload_size);
        [[nodiscard]] const void* get_relation_impl(const void* type_key,
                                                    Entity source,
                                                    Entity target) const;
        EStatus remove_relation_impl(const void* type_key, Entity source, Entity target);
        [[nodiscard]] bool has_relation_impl(const void* type_key,
                                             Entity source,
                                             Entity target) const;
        [[nodiscard]] std::size_t relation_slot_capacity(const void* type_key, Entity source) const;
        [[nodiscard]] std::size_t relation_link_capacity(const void* type_key, Entity source) const;
        [[nodiscard]] std::size_t relation_retained_bytes() const;
        [[nodiscard]] std::uint32_t testing_chunk_capacity(Entity entity) const;
        [[nodiscard]] std::uint32_t testing_row_bytes(Entity entity) const;
        [[nodiscard]] bool testing_names_allocated() const;

        template <typename T>
        static T& shared_empty()
        {
            static T value{};
            return value;
        }

        template <typename T>
        static constexpr std::uint32_t component_stored_size()
        {
            return std::is_empty_v<T> ? 0u : static_cast<std::uint32_t>(sizeof(T));
        }

        template <typename T>
        static std::uint32_t entity_member_offset(Entity T::* member)
        {
            static_assert(std::is_standard_layout_v<T>);
            alignas(T) unsigned char storage[sizeof(T)]{};
            const T* object = reinterpret_cast<const T*>(storage);
            const Entity* field = &(object->*member);
            return static_cast<std::uint32_t>(reinterpret_cast<const unsigned char*>(field) -
                                              storage);
        }
        [[nodiscard]] Entity relation_target_impl(const void* type_key, Entity source) const;
        void each_relation_impl(const void* type_key,
                                void* user,
                                void (*fn)(void*, Entity, Entity)) const;
        void each_relation_to_impl(const void* type_key,
                                   Entity target,
                                   void* user,
                                   void (*fn)(void*, Entity)) const;
        void each_relation_from_impl(const void* type_key,
                                     Entity source,
                                     void* user,
                                     void (*fn)(void*, Entity)) const;
        void each_descendants_impl(const void* type_key,
                                   Entity root,
                                   void* user,
                                   void (*fn)(void*, Entity)) const;
        void each_ancestors_impl(const void* type_key,
                                 Entity child,
                                 void* user,
                                 void (*fn)(void*, Entity)) const;
        void each_relation_added_impl(const void* type_key,
                                      void* user,
                                      void (*fn)(void*, Entity, Entity));
        void each_relation_changed_impl(const void* type_key,
                                        void* user,
                                        void (*fn)(void*, Entity, Entity));
        EStatus cleanup_relations(Entity entity);
        void plan_relation_cascade(Entity root, std::vector<Entity>& order);
        EStatus destroy_components(Entity entity);
        EStatus apply_add_relation(ComponentTypeId relation,
                                   Entity source,
                                   Entity target,
                                   const void* payload = nullptr,
                                   std::uint32_t payload_size = 0);
        EStatus apply_remove_relation(ComponentTypeId relation, Entity source, Entity target);
        EStatus clone_outgoing_relation(ComponentTypeId relation,
                                        Entity source,
                                        Entity original_target,
                                        Entity created,
                                        Entity target);
        void read_relation_payload(std::uint16_t id,
                                   Entity source,
                                   Entity target,
                                   const void*& bytes,
                                   std::uint32_t& size) const;
        void reset_relation_pairs();
        [[nodiscard]] bool relation_mark_interested(const void* key,
                                                    bool changed,
                                                    bool added) const;

        struct SavedArray
        {
            const char* name = nullptr;
            const void* key = nullptr;
            Entity entity{};
            std::uint32_t count = 0;
            std::uint32_t stride = 0;
            std::vector<std::byte> bytes;
        };

        EStatus register_array_impl(const void* key,
                                    const void* event_key,
                                    const char* name,
                                    std::uint32_t stride,
                                    std::uint32_t align);
        void assign_array_ids();
        [[nodiscard]] bool array_id_of(const void* key, std::uint16_t& id) const;
        [[nodiscard]] const char* array_name_for(const void* key) const;
        [[nodiscard]] EStatus check_array_access(const void* key, bool write) const;
        void arrays_release_world() noexcept;
        void array_observer_added(EObserverKind kind, std::uint32_t slot);
        [[nodiscard]] bool array_observer_removed(std::uint32_t slot);
        void array_emit(void* store, std::uint8_t kind, const void* event_key, Entity entity);
        void array_invoke(std::uint8_t kind, const void* event_key, Entity entity);
        void array_drain(void* store, void* list);
        EStatus array_touch(void* store,
                            void* type,
                            Entity entity,
                            std::uint32_t count,
                            const void* bytes,
                            bool zero_tail);
        EStatus array_resize_impl(const void* key, Entity entity, std::uint32_t count);
        EStatus apply_array_resize(Entity entity, std::uint16_t array_id, std::uint32_t count);
        [[nodiscard]] std::uint32_t array_count_impl(const void* key, Entity entity) const;
        void array_read_impl(const void* key,
                             Entity entity,
                             const void*& bytes,
                             std::uint32_t& count) const;
        EStatus array_write_impl(const void* key,
                                 Entity entity,
                                 void*& bytes,
                                 std::uint32_t& count);
        EStatus arrays_release_entity(Entity entity);
        void arrays_reset();
        EStatus arrays_check_clone(Entity source);
        EStatus arrays_copy_entity(Entity from, Entity to);
        void arrays_feed_hash(std::uint64_t& hash,
                              void (*feed)(std::uint64_t&, const void*, std::size_t)) const;
        void arrays_prepare_frame();
        void arrays_stash_system(std::size_t index);
        void arrays_drain_system(std::size_t index);
        void export_saved_arrays(const Entity* filter,
                                 std::uint32_t filter_count,
                                 std::vector<SavedArray>& entities) const;
        EStatus import_entity_array(const char* name,
                                    Entity entity,
                                    std::uint32_t count,
                                    const void* bytes,
                                    std::uint32_t size);
        void arrays_load_begin();
        void arrays_load_rollback();
        EStatus arrays_load_commit();
        void arrays_clear_entities();
        EStatus set_name_now(Entity entity, std::string_view name);
        EStatus clear_name_now(Entity entity);
        void names_release(Entity entity);
        void names_free() noexcept;
        void names_feed_hash(std::uint64_t& hash,
                             void (*feed)(std::uint64_t&, const void*, std::size_t)) const;
        void copy_array_names(std::vector<const char*>& out) const;
        [[nodiscard]] bool array_layout(const char* name,
                                        const void*& key,
                                        std::uint32_t& stride) const;
        EStatus set_serializer_impl(const void* key, const ComponentSerializer& serializer);
        [[nodiscard]] const ComponentSerializer* serializer_for(ComponentTypeId id) const;
        EStatus set_entity_offsets_impl(const void* key,
                                        std::uint32_t stored_size,
                                        const std::uint32_t* offsets,
                                        std::uint32_t count);
        [[nodiscard]] std::span<const std::uint32_t> entity_offsets_for(const void* key) const;
        void remap_entity_fields(std::vector<std::byte>& bytes,
                                 const void* key,
                                 std::span<const Entity> saved,
                                 std::span<const Entity> remap_of) const;
        EStatus place_restored_entity(Entity entity);
        EStatus note_restored_hole(EntityIndex index, EntityGeneration generation);
        EStatus prefab_set_impl(PrefabId id,
                                const void* type_key,
                                const void* bytes,
                                std::uint32_t size);
        EStatus prefab_remove_impl(PrefabId id, const void* type_key);
        EStatus prefab_relate_impl(PrefabId source, PrefabId target, const void* type_key);
        Entity instantiate_now(PrefabId id,
                               EStatus& status,
                               const PrefabPatch* patches = nullptr,
                               std::uint32_t patch_count = 0);
        EStatus instantiate_patched(PrefabId id,
                                    std::uint32_t copies,
                                    Entity* out,
                                    PrefabPatch* patches,
                                    std::uint32_t patch_count);
        Entity clone_now(Entity source, EStatus& status);
        EStatus create_n_impl(std::uint32_t count,
                              Entity* out,
                              const void* const* type_keys,
                              const void* const* bytes,
                              const std::uint32_t* sizes,
                              std::uint32_t type_count);
        EStatus create_n_now(std::uint32_t count,
                             Entity* out,
                             const ComponentTypeId* types,
                             const void* const* bytes,
                             const std::uint32_t* sizes,
                             std::uint32_t type_count);
        EStatus reset_now();
        const void* singleton_impl(const void* type_key) const;
        void* singleton_mut_impl(const void* type_key);

        static void run_system_job(void* user);
        void begin_frame();
        void end_frame();
        EStatus play_commands(Commands* commands);
        EStatus apply_add(Entity entity,
                          ComponentTypeId type,
                          const void* bytes,
                          std::uint32_t size);
        EStatus apply_add_tracked(Entity entity,
                                  ComponentTypeId type,
                                  const void* bytes,
                                  std::uint32_t size);
        EStatus apply_add_untracked(Entity entity,
                                    ComponentTypeId type,
                                    const void* bytes,
                                    std::uint32_t size);
        EStatus apply_add_span(Entity entity,
                               const ComponentTypeId* types,
                               const void* const* bytes,
                               const std::uint32_t* sizes,
                               std::uint32_t count);
        EStatus apply_remove(Entity entity, ComponentTypeId type);
        EStatus apply_remove_tracked(Entity entity, ComponentTypeId type);
        EStatus apply_remove_untracked(Entity entity, ComponentTypeId type);
        EStatus apply_remove_span(Entity entity, const ComponentTypeId* types, std::uint32_t count);
        EStatus apply_set_singleton(ComponentTypeId type, const void* bytes, std::uint32_t size);
        EStatus apply_remove_singleton(ComponentTypeId type);
        EStatus bulk_remove_type(ComponentTypeId type);

        class Impl;
        std::unique_ptr<Impl> impl_;
    };

    template <typename Fn>
    void World::for_query_archetypes(const QueryIds& ids, Fn&& fn) const
    {
        constexpr std::size_t kInlineMatches = 64;
        std::uint32_t stack[kInlineMatches];
        std::size_t count = query_copy_matches(ids, stack, kInlineMatches);
        std::vector<std::uint32_t> spill;
        const std::uint32_t* matches = stack;

        if (count > kInlineMatches)
        {
            spill.resize(count);
            count = query_copy_matches(ids, spill.data(), spill.size());
            matches = spill.data();
        }

        for (std::size_t i = 0; i < count; ++i)
        {
            fn(matches[i]);
        }
    }

    template <typename Fn, typename... Acc>
    void World::invoke_each(Fn&& fn, Entity entity, Acc&&... acc)
    {
        using FnObj = std::remove_reference_t<Fn>;

        if constexpr (std::is_invocable_v<FnObj&, Entity, Acc...>)
        {
            fn(entity, std::forward<Acc>(acc)...);
        }
        else
        {
            static_cast<void>(entity);
            fn(std::forward<Acc>(acc)...);
        }
    }

    template <typename Fn, typename... Spans>
    void World::invoke_chunk(Fn&& fn, std::uint32_t count, const Entity* entities, Spans&&... spans)
    {
        using FnObj = std::remove_reference_t<Fn>;

        // The plain shape wins, so `(count, auto&&... spans)` keeps receiving only spans.
        if constexpr (std::is_invocable_v<FnObj&, std::uint32_t, Spans...>)
        {
            static_cast<void>(entities);
            fn(count, std::forward<Spans>(spans)...);
        }
        else
        {
            fn(count, entities, std::forward<Spans>(spans)...);
        }
    }

    template <typename Term, typename... Rest, typename Fn, typename... Acc>
    void World::query_apply_row(Fn&& fn,
                                Entity entity,
                                void* const* bases,
                                const ComponentTypeId* types,
                                std::uint32_t local,
                                std::size_t index,
                                bool track,
                                Acc&&... acc)
    {
        using Traits = QueryTerm<Term>;

        if constexpr (Traits::is_exclude || Traits::is_or || is_enable_term_v<Term>)
        {
            if constexpr (sizeof...(Rest) == 0)
            {
                invoke_each(std::forward<Fn>(fn), entity, std::forward<Acc>(acc)...);
            }
            else
            {
                query_apply_row<Rest...>(std::forward<Fn>(fn),
                                         entity,
                                         bases,
                                         types,
                                         local,
                                         index + 1,
                                         track,
                                         std::forward<Acc>(acc)...);
            }
        }
        else if constexpr (Traits::is_optional)
        {
            using C = typename Traits::component;
            C* ptr = nullptr;

            if constexpr (std::is_empty_v<C>)
            {
                if (bases[index] != nullptr)
                {
                    ptr = &shared_empty<C>();
                }
            }
            else
            {
                auto* column = static_cast<C*>(bases[index]);
                ptr = column == nullptr ? nullptr : column + local;
            }

            if (track && ptr != nullptr && !Traits::is_const)
            {
                mark_modified(entity, types[index]);
            }

            if constexpr (Traits::is_const)
            {
                const C* view = ptr;

                if constexpr (sizeof...(Rest) == 0)
                {
                    invoke_each(std::forward<Fn>(fn), entity, std::forward<Acc>(acc)..., view);
                }
                else
                {
                    query_apply_row<Rest...>(std::forward<Fn>(fn),
                                             entity,
                                             bases,
                                             types,
                                             local,
                                             index + 1,
                                             track,
                                             std::forward<Acc>(acc)...,
                                             view);
                }
            }
            else if constexpr (sizeof...(Rest) == 0)
            {
                invoke_each(std::forward<Fn>(fn), entity, std::forward<Acc>(acc)..., ptr);
            }
            else
            {
                query_apply_row<Rest...>(std::forward<Fn>(fn),
                                         entity,
                                         bases,
                                         types,
                                         local,
                                         index + 1,
                                         track,
                                         std::forward<Acc>(acc)...,
                                         ptr);
            }
        }
        else
        {
            using C = typename Traits::component;
            C* row_ptr = nullptr;

            if constexpr (std::is_empty_v<C>)
            {
                row_ptr = &shared_empty<C>();
            }
            else
            {
                row_ptr = static_cast<C*>(bases[index]) + local;
            }

            if constexpr (Traits::is_const)
            {
                const C& ref = *row_ptr;

                if constexpr (sizeof...(Rest) == 0)
                {
                    invoke_each(std::forward<Fn>(fn), entity, std::forward<Acc>(acc)..., ref);
                }
                else
                {
                    query_apply_row<Rest...>(std::forward<Fn>(fn),
                                             entity,
                                             bases,
                                             types,
                                             local,
                                             index + 1,
                                             track,
                                             std::forward<Acc>(acc)...,
                                             ref);
                }
            }
            else
            {
                if (track)
                {
                    mark_modified(entity, types[index]);
                }

                C& ref = *row_ptr;

                if constexpr (sizeof...(Rest) == 0)
                {
                    invoke_each(std::forward<Fn>(fn), entity, std::forward<Acc>(acc)..., ref);
                }
                else
                {
                    query_apply_row<Rest...>(std::forward<Fn>(fn),
                                             entity,
                                             bases,
                                             types,
                                             local,
                                             index + 1,
                                             track,
                                             std::forward<Acc>(acc)...,
                                             ref);
                }
            }
        }
    }

    template <typename... Ts>
    void World::collect_or_pack(std::type_identity<Or<Ts...>>,
                                bool& resolved,
                                ComponentTypeId* or_ids,
                                std::size_t& or_id_count,
                                std::uint32_t* or_groups,
                                std::size_t& or_group_count) const
    {
        constexpr std::size_t kPack = sizeof...(Ts);
        ComponentTypeId raw[kPack == 0 ? 1 : kPack]{};
        std::size_t raw_count = 0;
        bool group_ok = true;
        auto one = [&](auto tag)
        {
            using C = std::remove_cv_t<typename decltype(tag)::type>;
            ComponentTypeId id = 0;
            const EStatus status = query_resolve_type(component_type_key<C>(), id);

            if (status == EStatus::IsSingleton)
            {
                note_status(EStatus::IsSingleton, "IsSingleton");
                resolved = false;
                group_ok = false;
                return;
            }

            if (status != EStatus::Ok)
            {
                resolved = false;
                group_ok = false;
                return;
            }

            if (check_declared_access(component_type_key<C>(), false) != EStatus::Ok)
            {
                resolved = false;
                group_ok = false;
                return;
            }

            raw[raw_count++] = id;
        };
        (one(std::type_identity<Ts>{}), ...);

        if (!group_ok || raw_count == 0)
        {
            return;
        }

        std::sort(raw, raw + raw_count);
        raw_count = static_cast<std::size_t>(std::unique(raw, raw + raw_count) - raw);
        or_groups[or_group_count++] = static_cast<std::uint32_t>(raw_count);

        for (std::size_t i = 0; i < raw_count; ++i)
        {
            or_ids[or_id_count++] = raw[i];
        }
    }

    template <typename... Cs>
    bool World::collect_query_ids(ComponentTypeId* writes,
                                  std::size_t& write_count,
                                  ComponentTypeId* reads,
                                  std::size_t& read_count,
                                  ComponentTypeId* excludes,
                                  std::size_t& exclude_count,
                                  ComponentTypeId* changed,
                                  std::size_t& changed_count,
                                  ComponentTypeId* added,
                                  std::size_t& added_count,
                                  ComponentTypeId* or_ids,
                                  std::size_t& or_id_count,
                                  std::uint32_t* or_groups,
                                  std::size_t& or_group_count) const
    {
        (touch_mark_interest<Cs>(), ...);
        bool resolved = true;
        auto collect = [&](auto tag)
        {
            using Term = typename decltype(tag)::type;
            using Traits = QueryTerm<Term>;

            if constexpr (is_relation_term_v<Term> || is_enable_term_v<Term>)
            {
                return;
            }
            else if constexpr (Traits::is_or)
            {
                collect_or_pack(std::type_identity<Term>{},
                                resolved,
                                or_ids,
                                or_id_count,
                                or_groups,
                                or_group_count);
            }
            else
            {
                using C = typename Traits::component;
                ComponentTypeId id = 0;

                const EStatus resolved_status = query_resolve_type(component_type_key<C>(), id);

                if (resolved_status == EStatus::IsSingleton)
                {
                    note_status(EStatus::IsSingleton, "IsSingleton");
                    resolved = false;
                    return;
                }

                if constexpr (Traits::is_optional)
                {
                    if (check_declared_access(component_type_key<C>(), !Traits::is_const) !=
                        EStatus::Ok)
                    {
                        resolved = false;
                    }

                    return;
                }

                if (resolved_status != EStatus::Ok)
                {
                    resolved = false;
                    return;
                }

                if constexpr (!Traits::is_exclude)
                {
                    if (check_declared_access(component_type_key<C>(), !Traits::is_const) !=
                        EStatus::Ok)
                    {
                        resolved = false;
                        return;
                    }
                }

                if constexpr (Traits::is_exclude)
                {
                    excludes[exclude_count++] = id;
                }
                else if constexpr (Traits::is_const)
                {
                    reads[read_count++] = id;
                }
                else
                {
                    writes[write_count++] = id;
                }

                if constexpr (Traits::is_changed)
                {
                    changed[changed_count++] = id;
                    note_resolved_changed(id);
                }

                if constexpr (Traits::is_added)
                {
                    added[added_count++] = id;
                    note_resolved_added(id);
                }
            }
        };
        (collect(std::type_identity<Cs>{}), ...);
        return resolved;
    }

    template <typename... Cs>
    std::size_t World::query_count() const
    {
        constexpr std::size_t kOrIds = (or_term_count_v<Cs> + ... + 0);
        constexpr std::size_t kOrGroups = (or_group_count_v<Cs> + ... + 0);
        ComponentTypeId writes[sizeof...(Cs) + 1]{};
        ComponentTypeId reads[sizeof...(Cs) + 1]{};
        ComponentTypeId excludes[sizeof...(Cs) + 1]{};
        ComponentTypeId changed[sizeof...(Cs) + 1]{};
        ComponentTypeId added[sizeof...(Cs) + 1]{};
        ComponentTypeId or_ids[kOrIds + 1]{};
        std::uint32_t or_groups[kOrGroups + 1]{};
        std::size_t nw = 0;
        std::size_t nr = 0;
        std::size_t ne = 0;
        std::size_t nchanged = 0;
        std::size_t nadded = 0;
        std::size_t nor = 0;
        std::size_t ngroups = 0;

        if (!collect_query_ids<Cs...>(writes,
                                      nw,
                                      reads,
                                      nr,
                                      excludes,
                                      ne,
                                      changed,
                                      nchanged,
                                      added,
                                      nadded,
                                      or_ids,
                                      nor,
                                      or_groups,
                                      ngroups))
        {
            return 0;
        }

        note_query_success();

        QueryIds ids{};
        ids.writes = writes;
        ids.write_count = nw;
        ids.reads = reads;
        ids.read_count = nr;
        ids.excludes = excludes;
        ids.exclude_count = ne;
        ids.changed = changed;
        ids.changed_count = nchanged;
        ids.added = added;
        ids.added_count = nadded;
        ids.or_ids = or_ids;
        ids.or_id_count = nor;
        ids.or_groups = or_groups;
        ids.or_group_count = ngroups;
        constexpr int kEnableMode = query_enable_mode<Cs...>();
        const bool filter_enable = kEnableMode == 2 || (kEnableMode == 0 && query_any_disabled());

        std::size_t total = 0;
        for_query_archetypes(
            ids,
            [&](std::uint32_t archetype)
            {
                if (nchanged == 0 && nadded == 0)
                {
                    const std::uint32_t disabled =
                        filter_enable ? query_archetype_disabled(archetype) : 0u;
                    total += kEnableMode == 2 ? disabled : query_entity_count(archetype) - disabled;
                    return;
                }

                std::uint32_t changed_cols[sizeof...(Cs) + 1]{};
                std::uint32_t added_cols[sizeof...(Cs) + 1]{};
                query_bind_columns(archetype, changed, nullptr, nchanged, changed_cols);
                query_bind_columns(archetype, added, nullptr, nadded, added_cols);
                const std::uint32_t nchunks = query_chunk_count(archetype);

                for (std::uint32_t chunk = 0; chunk < nchunks; ++chunk)
                {
                    if (!query_chunk_has_marks(archetype, chunk, changed_cols, nchanged, false) ||
                        !query_chunk_has_marks(archetype, chunk, added_cols, nadded, true))
                    {
                        continue;
                    }

                    const Entity* entities = nullptr;
                    std::uint32_t nrows = 0;

                    if (!query_bind_chunk<false>(archetype,
                                                 chunk,
                                                 nullptr,
                                                 nullptr,
                                                 0,
                                                 nullptr,
                                                 &entities,
                                                 &nrows))
                    {
                        continue;
                    }

                    const std::uint64_t* disabled =
                        filter_enable ? query_disabled_words(archetype, chunk) : nullptr;

                    for (std::uint32_t local = 0; local < nrows; ++local)
                    {
                        if (filter_enable && row_disabled(disabled, local) != (kEnableMode == 2))
                        {
                            continue;
                        }

                        bool keep = true;

                        for (std::size_t i = 0; i < nchanged; ++i)
                        {
                            if (!query_row_marked(archetype, chunk, changed_cols[i], local, false))
                            {
                                keep = false;
                                break;
                            }
                        }

                        if (!keep)
                        {
                            continue;
                        }

                        for (std::size_t i = 0; i < nadded; ++i)
                        {
                            if (!query_row_marked(archetype, chunk, added_cols[i], local, true))
                            {
                                keep = false;
                                break;
                            }
                        }

                        if (keep)
                        {
                            ++total;
                        }
                    }
                }
            });
        return total;
    }

    template <int Mode, typename Fn>
    void World::query_emit_runs(Fn&& on_run,
                                std::uint32_t archetype,
                                std::uint32_t chunk,
                                void* const* bases,
                                const ComponentTypeId* types,
                                const Entity* entities,
                                std::uint32_t nrows,
                                bool track,
                                bool filter)
    {
        const std::uint64_t* disabled = nullptr;
        std::uint32_t begin = 0;

        if (filter) [[unlikely]]
        {
            disabled = query_disabled_words(archetype, chunk);

            if (disabled != nullptr)
            {
                begin = next_row_with(disabled, 0, nrows, Mode == 2);
            }
            else if constexpr (Mode == 2)
            {
                return;
            }
        }

        // One call site, so the callback is inlined once.
        while (begin < nrows)
        {
            const std::uint32_t end =
                disabled == nullptr ? nrows : next_row_with(disabled, begin, nrows, Mode != 2);
            on_run(bases, types, entities, begin, end - begin, track);
            begin = disabled == nullptr ? nrows : next_row_with(disabled, end, nrows, Mode == 2);
        }
    }

    template <int Mode, typename Fn>
    void World::query_emit_marked(Fn&& on_run,
                                  std::uint32_t archetype,
                                  std::uint32_t chunk,
                                  void* const* bases,
                                  const ComponentTypeId* types,
                                  const Entity* entities,
                                  std::uint32_t nrows,
                                  const std::uint32_t* changed_cols,
                                  std::size_t nchanged,
                                  const std::uint32_t* added_cols,
                                  std::size_t nadded)
    {
        const std::uint64_t* disabled =
            Mode == 1 ? nullptr : query_disabled_words(archetype, chunk);

        if (Mode == 2 && disabled == nullptr)
        {
            return;
        }

        std::uint32_t run_begin = 0;
        std::uint32_t run_count = 0;

        for (std::uint32_t local = 0; local < nrows; ++local)
        {
            bool keep = row_disabled(disabled, local) == (Mode == 2);

            for (std::size_t i = 0; keep && i < nchanged; ++i)
            {
                keep = query_row_marked(archetype, chunk, changed_cols[i], local, false);
            }

            for (std::size_t i = 0; keep && i < nadded; ++i)
            {
                keep = query_row_marked(archetype, chunk, added_cols[i], local, true);
            }

            if (!keep)
            {
                if (run_count != 0)
                {
                    on_run(bases, types, entities, run_begin, run_count, true);
                    run_count = 0;
                }

                continue;
            }

            if (run_count == 0)
            {
                run_begin = local;
            }

            ++run_count;
        }

        if (run_count != 0)
        {
            on_run(bases, types, entities, run_begin, run_count, true);
        }
    }

    template <typename... Cs, typename Fn>
    void World::query_visit_runs(Fn&& on_run)
    {
        constexpr std::size_t kPack = sizeof...(Cs);
        constexpr std::size_t kOrIds = (or_term_count_v<Cs> + ... + 0);
        constexpr std::size_t kOrGroups = (or_group_count_v<Cs> + ... + 0);
        ComponentTypeId writes[kPack + 1]{};
        ComponentTypeId reads[kPack + 1]{};
        ComponentTypeId excludes[kPack + 1]{};
        ComponentTypeId changed[kPack + 1]{};
        ComponentTypeId added[kPack + 1]{};
        ComponentTypeId or_ids[kOrIds + 1]{};
        std::uint32_t or_groups[kOrGroups + 1]{};
        std::size_t nw = 0;
        std::size_t nr = 0;
        std::size_t ne = 0;
        std::size_t nchanged = 0;
        std::size_t nadded = 0;
        std::size_t nor = 0;
        std::size_t ngroups = 0;

        if (!collect_query_ids<Cs...>(writes,
                                      nw,
                                      reads,
                                      nr,
                                      excludes,
                                      ne,
                                      changed,
                                      nchanged,
                                      added,
                                      nadded,
                                      or_ids,
                                      nor,
                                      or_groups,
                                      ngroups))
        {
            return;
        }

        note_query_success();

        if (foreign_running())
        {
            note_foreign_system();
            return;
        }

        QueryIds ids{};
        ids.writes = writes;
        ids.write_count = nw;
        ids.reads = reads;
        ids.read_count = nr;
        ids.excludes = excludes;
        ids.exclude_count = ne;
        ids.changed = changed;
        ids.changed_count = nchanged;
        ids.added = added;
        ids.added_count = nadded;
        ids.or_ids = or_ids;
        ids.or_id_count = nor;
        ids.or_groups = or_groups;
        ids.or_group_count = ngroups;
        ComponentTypeId term_types[kPack + 1]{};
        std::uint8_t term_skip[kPack + 1]{};
        std::uint8_t term_optional[kPack + 1]{};
        std::uint8_t term_mutable[kPack + 1]{};
        std::size_t term_i = 0;
        auto note_term = [&](auto tag)
        {
            using Term = typename decltype(tag)::type;
            using Traits = QueryTerm<Term>;
            term_skip[term_i] = (Traits::is_exclude || Traits::is_or || is_enable_term_v<Term>)
                                    ? static_cast<std::uint8_t>(1)
                                    : 0;
            term_optional[term_i] = Traits::is_optional ? static_cast<std::uint8_t>(1) : 0;
            term_mutable[term_i] = (!Traits::is_const && !Traits::is_exclude && !Traits::is_or &&
                                    !is_enable_term_v<Term>)
                                       ? static_cast<std::uint8_t>(1)
                                       : 0;

            if constexpr (!Traits::is_exclude && !Traits::is_or && !is_enable_term_v<Term>)
            {
                using C = typename Traits::component;
                ComponentTypeId id = 0;
                const EStatus resolved = query_resolve_type(component_type_key<C>(), id);

                if (resolved == EStatus::Ok)
                {
                    term_types[term_i] = id;
                }
                else if constexpr (Traits::is_optional)
                {
                    term_skip[term_i] = 1;
                }
            }

            ++term_i;
        };

        if constexpr (kPack > 0)
        {
            (note_term(std::type_identity<Cs>{}), ...);
        }

        const bool track = query_tracks_modified();
        constexpr bool kHasOptional = []()
        {
            if constexpr (sizeof...(Cs) == 0)
            {
                return false;
            }
            else
            {
                return (QueryTerm<Cs>::is_optional || ...);
            }
        }();
        constexpr bool kRowFilter = []()
        {
            if constexpr (sizeof...(Cs) == 0)
            {
                return false;
            }
            else
            {
                return ((QueryTerm<Cs>::is_changed || QueryTerm<Cs>::is_added) || ...);
            }
        }();
        constexpr int kEnableMode = query_enable_mode<Cs...>();
        const bool filter_enable = kEnableMode == 2 || (kEnableMode == 0 && query_any_disabled());

        const bool began = begin_query_iteration();
        for_query_archetypes(
            ids,
            [&](std::uint32_t archetype)
            {
                std::uint32_t columns[kPack + 1]{};
                query_bind_columns(archetype, term_types, term_skip, kPack, columns);

                if constexpr (!kRowFilter)
                {
                    for (std::size_t term = 0; term < kPack; ++term)
                    {
                        if (term_mutable[term] == 0 || term_skip[term] != 0)
                        {
                            continue;
                        }

                        if (filter_enable) [[unlikely]]
                        {
                            query_fill_changed_rows(archetype, columns[term], kEnableMode == 2);
                        }
                        else
                        {
                            query_fill_changed(archetype, columns[term]);
                        }
                    }

                    const std::uint32_t nchunks = query_chunk_count(archetype);

                    for (std::uint32_t chunk = 0; chunk < nchunks; ++chunk)
                    {
                        void* bases[kPack + 1]{};
                        const Entity* entities = nullptr;
                        std::uint32_t nrows = 0;

                        bool bound = false;

                        if constexpr (kHasOptional)
                        {
                            bound = query_bind_chunk<true>(archetype,
                                                           chunk,
                                                           columns,
                                                           term_skip,
                                                           kPack,
                                                           bases,
                                                           &entities,
                                                           &nrows,
                                                           term_optional);
                        }
                        else
                        {
                            bound = query_bind_chunk<false>(archetype,
                                                            chunk,
                                                            columns,
                                                            term_skip,
                                                            kPack,
                                                            bases,
                                                            &entities,
                                                            &nrows);
                        }

                        if (!bound)
                        {
                            continue;
                        }

                        query_emit_runs<kEnableMode>(on_run,
                                                     archetype,
                                                     chunk,
                                                     bases,
                                                     term_types,
                                                     entities,
                                                     nrows,
                                                     track,
                                                     filter_enable);
                    }
                }
                else
                {
                    std::uint32_t changed_cols[kPack + 1]{};
                    std::uint32_t added_cols[kPack + 1]{};
                    query_bind_columns(archetype, changed, nullptr, nchanged, changed_cols);
                    query_bind_columns(archetype, added, nullptr, nadded, added_cols);
                    const std::uint32_t nchunks = query_chunk_count(archetype);

                    for (std::uint32_t chunk = 0; chunk < nchunks; ++chunk)
                    {
                        if (!query_chunk_has_marks(archetype,
                                                   chunk,
                                                   changed_cols,
                                                   nchanged,
                                                   false) ||
                            !query_chunk_has_marks(archetype, chunk, added_cols, nadded, true))
                        {
                            continue;
                        }

                        void* bases[kPack + 1]{};
                        const Entity* entities = nullptr;
                        std::uint32_t nrows = 0;

                        bool bound = false;

                        if constexpr (kHasOptional)
                        {
                            bound = query_bind_chunk<true>(archetype,
                                                           chunk,
                                                           columns,
                                                           term_skip,
                                                           kPack,
                                                           bases,
                                                           &entities,
                                                           &nrows,
                                                           term_optional);
                        }
                        else
                        {
                            bound = query_bind_chunk<false>(archetype,
                                                            chunk,
                                                            columns,
                                                            term_skip,
                                                            kPack,
                                                            bases,
                                                            &entities,
                                                            &nrows);
                        }

                        if (!bound)
                        {
                            continue;
                        }

                        query_emit_marked<kEnableMode>(on_run,
                                                       archetype,
                                                       chunk,
                                                       bases,
                                                       term_types,
                                                       entities,
                                                       nrows,
                                                       changed_cols,
                                                       nchanged,
                                                       added_cols,
                                                       nadded);
                    }
                }
            });
        end_query_iteration(began);
    }

    template <typename Term, typename... Rest, typename Fn, typename... Acc>
    void World::query_apply_spans(Fn&& fn,
                                  void* const* bases,
                                  const ComponentTypeId* types,
                                  const Entity* entities,
                                  std::uint32_t begin,
                                  std::uint32_t count,
                                  std::size_t index,
                                  bool track,
                                  Acc&&... acc)
    {
        using Traits = QueryTerm<Term>;

        if constexpr (Traits::is_exclude || Traits::is_or || is_enable_term_v<Term>)
        {
            if constexpr (sizeof...(Rest) == 0)
            {
                invoke_chunk(fn, count, entities + begin, std::forward<Acc>(acc)...);
            }
            else
            {
                query_apply_spans<Rest...>(std::forward<Fn>(fn),
                                           bases,
                                           types,
                                           entities,
                                           begin,
                                           count,
                                           index + 1,
                                           track,
                                           std::forward<Acc>(acc)...);
            }
        }
        else
        {
            using C = typename Traits::component;
            using View = std::conditional_t<Traits::is_const, const C, C>;

            if constexpr (!Traits::is_const)
            {
                if (track && bases[index] != nullptr)
                {
                    for (std::uint32_t row = 0; row < count; ++row)
                    {
                        mark_modified(entities[begin + row], types[index]);
                    }
                }
            }

            ColumnSpan<View> span{};

            if constexpr (std::is_empty_v<C>)
            {
                if (bases[index] != nullptr)
                {
                    span = ColumnSpan<View>{&shared_empty<C>(), count, 0u};
                }
            }
            else if (bases[index] == nullptr)
            {
                span = ColumnSpan<View>{nullptr, 0u, component_stored_size<C>()};
            }
            else
            {
                span = ColumnSpan<View>{static_cast<C*>(bases[index]) + begin,
                                        count,
                                        component_stored_size<C>()};
            }

            if constexpr (sizeof...(Rest) == 0)
            {
                invoke_chunk(fn, count, entities + begin, std::forward<Acc>(acc)..., span);
            }
            else
            {
                query_apply_spans<Rest...>(std::forward<Fn>(fn),
                                           bases,
                                           types,
                                           entities,
                                           begin,
                                           count,
                                           index + 1,
                                           track,
                                           std::forward<Acc>(acc)...,
                                           span);
            }
        }
    }

    template <typename... Cs, typename Fn>
    void World::query_parallel_visit(Fn&& on_run)
    {
        constexpr std::size_t kPack = sizeof...(Cs);
        constexpr std::size_t kOrIds = (or_term_count_v<Cs> + ... + 0);
        constexpr std::size_t kOrGroups = (or_group_count_v<Cs> + ... + 0);
        ComponentTypeId writes[kPack + 1]{};
        ComponentTypeId reads[kPack + 1]{};
        ComponentTypeId excludes[kPack + 1]{};
        ComponentTypeId changed[kPack + 1]{};
        ComponentTypeId added[kPack + 1]{};
        ComponentTypeId or_ids[kOrIds + 1]{};
        std::uint32_t or_groups[kOrGroups + 1]{};
        std::size_t nw = 0;
        std::size_t nr = 0;
        std::size_t ne = 0;
        std::size_t nchanged = 0;
        std::size_t nadded = 0;
        std::size_t nor = 0;
        std::size_t ngroups = 0;

        if (!collect_query_ids<Cs...>(writes,
                                      nw,
                                      reads,
                                      nr,
                                      excludes,
                                      ne,
                                      changed,
                                      nchanged,
                                      added,
                                      nadded,
                                      or_ids,
                                      nor,
                                      or_groups,
                                      ngroups))
        {
            return;
        }

        note_query_success();

        if (foreign_running())
        {
            note_foreign_system();
            return;
        }

        QueryIds ids{};
        ids.writes = writes;
        ids.write_count = nw;
        ids.reads = reads;
        ids.read_count = nr;
        ids.excludes = excludes;
        ids.exclude_count = ne;
        ids.changed = changed;
        ids.changed_count = nchanged;
        ids.added = added;
        ids.added_count = nadded;
        ids.or_ids = or_ids;
        ids.or_id_count = nor;
        ids.or_groups = or_groups;
        ids.or_group_count = ngroups;
        ComponentTypeId term_types[kPack + 1]{};
        std::uint8_t term_skip[kPack + 1]{};
        std::uint8_t term_optional[kPack + 1]{};
        std::uint8_t term_mutable[kPack + 1]{};
        std::size_t term_i = 0;
        auto note_term = [&](auto tag)
        {
            using Term = typename decltype(tag)::type;
            using Traits = QueryTerm<Term>;
            term_skip[term_i] = (Traits::is_exclude || Traits::is_or || is_enable_term_v<Term>)
                                    ? static_cast<std::uint8_t>(1)
                                    : 0;
            term_optional[term_i] = Traits::is_optional ? static_cast<std::uint8_t>(1) : 0;
            term_mutable[term_i] = (!Traits::is_const && !Traits::is_exclude && !Traits::is_or &&
                                    !is_enable_term_v<Term>)
                                       ? static_cast<std::uint8_t>(1)
                                       : 0;

            if constexpr (!Traits::is_exclude && !Traits::is_or && !is_enable_term_v<Term>)
            {
                using C = typename Traits::component;
                ComponentTypeId id = 0;
                const EStatus resolved = query_resolve_type(component_type_key<C>(), id);

                if (resolved == EStatus::Ok)
                {
                    term_types[term_i] = id;
                }
                else if constexpr (Traits::is_optional)
                {
                    term_skip[term_i] = 1;
                }
            }

            ++term_i;
        };

        if constexpr (kPack > 0)
        {
            (note_term(std::type_identity<Cs>{}), ...);
        }

        const bool track = query_tracks_modified();
        constexpr bool kHasOptional = []()
        {
            if constexpr (sizeof...(Cs) == 0)
            {
                return false;
            }
            else
            {
                return (QueryTerm<Cs>::is_optional || ...);
            }
        }();
        constexpr bool kRowFilter = []()
        {
            if constexpr (sizeof...(Cs) == 0)
            {
                return false;
            }
            else
            {
                return ((QueryTerm<Cs>::is_changed || QueryTerm<Cs>::is_added) || ...);
            }
        }();
        constexpr bool kSharedWrite = []()
        {
            if constexpr (sizeof...(Cs) == 0)
            {
                return false;
            }
            else
            {
                return ((!QueryTerm<Cs>::is_const && !QueryTerm<Cs>::is_exclude &&
                         !QueryTerm<Cs>::is_or &&
                         std::is_empty_v<typename QueryTerm<Cs>::component>) ||
                        ...);
            }
        }();
        constexpr int kEnableMode = query_enable_mode<Cs...>();
        const bool filter_enable = kEnableMode == 2 || (kEnableMode == 0 && query_any_disabled());

        const bool began = begin_query_iteration();
        std::vector<ParallelChunk> work;
        auto bind_chunk = [&](std::uint32_t archetype,
                              std::uint32_t chunk,
                              const std::uint32_t* columns,
                              void** bases,
                              const Entity** entities,
                              std::uint32_t* nrows) -> bool
        {
            if constexpr (kHasOptional)
            {
                return query_bind_chunk<true>(archetype,
                                              chunk,
                                              columns,
                                              term_skip,
                                              kPack,
                                              bases,
                                              entities,
                                              nrows,
                                              term_optional);
            }
            else
            {
                return query_bind_chunk<false>(archetype,
                                               chunk,
                                               columns,
                                               term_skip,
                                               kPack,
                                               bases,
                                               entities,
                                               nrows);
            }
        };
        for_query_archetypes(
            ids,
            [&](std::uint32_t archetype)
            {
                std::uint32_t columns[kPack + 1]{};
                query_bind_columns(archetype, term_types, term_skip, kPack, columns);
                const std::uint32_t nchunks = query_chunk_count(archetype);

                if constexpr (!kRowFilter)
                {
                    // Filled before any part starts, so no part writes another part's mark page.
                    for (std::size_t term = 0; term < kPack; ++term)
                    {
                        if (term_mutable[term] == 0 || term_skip[term] != 0)
                        {
                            continue;
                        }

                        if (filter_enable) [[unlikely]]
                        {
                            query_fill_changed_rows(archetype, columns[term], kEnableMode == 2);
                        }
                        else
                        {
                            query_fill_changed(archetype, columns[term]);
                        }
                    }

                    for (std::uint32_t chunk = 0; chunk < nchunks; ++chunk)
                    {
                        if (!bind_chunk(archetype, chunk, columns, nullptr, nullptr, nullptr))
                        {
                            continue;
                        }

                        work.push_back(ParallelChunk{archetype, chunk});
                    }
                }
                else
                {
                    std::uint32_t changed_cols[kPack + 1]{};
                    std::uint32_t added_cols[kPack + 1]{};
                    query_bind_columns(archetype, changed, nullptr, nchanged, changed_cols);
                    query_bind_columns(archetype, added, nullptr, nadded, added_cols);

                    for (std::uint32_t chunk = 0; chunk < nchunks; ++chunk)
                    {
                        if (!query_chunk_has_marks(archetype,
                                                   chunk,
                                                   changed_cols,
                                                   nchanged,
                                                   false) ||
                            !query_chunk_has_marks(archetype, chunk, added_cols, nadded, true) ||
                            !bind_chunk(archetype, chunk, columns, nullptr, nullptr, nullptr))
                        {
                            continue;
                        }

                        work.push_back(ParallelChunk{archetype, chunk});
                    }
                }
            });
        auto run_one = [&](std::uint32_t archetype, std::uint32_t chunk)
        {
            std::uint32_t columns[kPack + 1]{};
            query_bind_columns(archetype, term_types, term_skip, kPack, columns);

            if constexpr (!kRowFilter)
            {
                void* bases[kPack + 1]{};
                const Entity* entities = nullptr;
                std::uint32_t nrows = 0;

                if (!bind_chunk(archetype, chunk, columns, bases, &entities, &nrows))
                {
                    return;
                }

                query_emit_runs<kEnableMode>(on_run,
                                             archetype,
                                             chunk,
                                             bases,
                                             term_types,
                                             entities,
                                             nrows,
                                             track,
                                             filter_enable);
                return;
            }

            std::uint32_t changed_cols[kPack + 1]{};
            std::uint32_t added_cols[kPack + 1]{};
            query_bind_columns(archetype, changed, nullptr, nchanged, changed_cols);
            query_bind_columns(archetype, added, nullptr, nadded, added_cols);

            if (!query_chunk_has_marks(archetype, chunk, changed_cols, nchanged, false) ||
                !query_chunk_has_marks(archetype, chunk, added_cols, nadded, true))
            {
                return;
            }

            void* bases[kPack + 1]{};
            const Entity* entities = nullptr;
            std::uint32_t nrows = 0;

            if (!bind_chunk(archetype, chunk, columns, bases, &entities, &nrows))
            {
                return;
            }

            query_emit_marked<kEnableMode>(on_run,
                                           archetype,
                                           chunk,
                                           bases,
                                           term_types,
                                           entities,
                                           nrows,
                                           changed_cols,
                                           nchanged,
                                           added_cols,
                                           nadded);
        };
        parallel_run(work.data(),
                     static_cast<std::uint32_t>(work.size()),
                     !kSharedWrite,
                     &run_one,
                     [](void* user, const ParallelChunk* items, std::uint32_t n)
                     {
                         auto& run = *static_cast<decltype(run_one)*>(user);

                         for (std::uint32_t i = 0; i < n; ++i)
                         {
                             run(items[i].archetype, items[i].chunk);
                         }
                     });
        end_query_iteration(began);
    }

    template <typename... Cs, typename Fn>
    void World::query_each(Fn&& fn)
    {
        query_visit_runs<Cs...>(
            [&](void* const* bases,
                const ComponentTypeId* types,
                const Entity* entities,
                std::uint32_t begin,
                std::uint32_t count,
                bool track)
            {
                for (std::uint32_t local = begin; local < begin + count; ++local)
                {
                    if constexpr (sizeof...(Cs) == 0)
                    {
                        invoke_each(std::forward<Fn>(fn), entities[local]);
                    }
                    else
                    {
                        query_apply_row<Cs...>(std::forward<Fn>(fn),
                                               entities[local],
                                               bases,
                                               types,
                                               local,
                                               0,
                                               track);
                    }
                }
            });
    }

    template <typename... Cs, typename Fn>
    void World::query_each_chunk(Fn&& fn)
    {
        query_visit_runs<Cs...>(
            [&](void* const* bases,
                const ComponentTypeId* types,
                const Entity* entities,
                std::uint32_t begin,
                std::uint32_t count,
                bool track)
            {
                if constexpr (sizeof...(Cs) == 0)
                {
                    invoke_chunk(fn, count, entities + begin);
                }
                else
                {
                    query_apply_spans<Cs...>(std::forward<Fn>(fn),
                                             bases,
                                             types,
                                             entities,
                                             begin,
                                             count,
                                             0,
                                             track);
                }
            });
    }

    template <typename... Cs, typename Fn>
    void World::query_parallel_each(Fn&& fn)
    {
        query_parallel_visit<Cs...>(
            [&](void* const* bases,
                const ComponentTypeId* types,
                const Entity* entities,
                std::uint32_t begin,
                std::uint32_t count,
                bool track)
            {
                for (std::uint32_t local = begin; local < begin + count; ++local)
                {
                    if constexpr (sizeof...(Cs) == 0)
                    {
                        invoke_each(std::forward<Fn>(fn), entities[local]);
                    }
                    else
                    {
                        query_apply_row<Cs...>(std::forward<Fn>(fn),
                                               entities[local],
                                               bases,
                                               types,
                                               local,
                                               0,
                                               track);
                    }
                }
            });
    }

    template <typename... Cs, typename Fn>
    void World::query_parallel_each_chunk(Fn&& fn)
    {
        query_parallel_visit<Cs...>(
            [&](void* const* bases,
                const ComponentTypeId* types,
                const Entity* entities,
                std::uint32_t begin,
                std::uint32_t count,
                bool track)
            {
                if constexpr (sizeof...(Cs) == 0)
                {
                    invoke_chunk(fn, count, entities + begin);
                }
                else
                {
                    query_apply_spans<Cs...>(std::forward<Fn>(fn),
                                             bases,
                                             types,
                                             entities,
                                             begin,
                                             count,
                                             0,
                                             track);
                }
            });
    }

    template <typename Term, typename... Rest, typename Fn, typename... Acc>
    void World::relation_apply_row(Fn&& fn,
                                   Entity source,
                                   Entity relation_target,
                                   ComponentTypeId relation,
                                   const ComponentTypeId* types,
                                   Acc&&... acc)
    {
        using Traits = QueryTerm<Term>;
        auto next = [&](auto&&... extra)
        {
            if constexpr (sizeof...(Rest) == 0)
            {
                invoke_each(fn, source, acc..., extra...);
            }
            else
            {
                relation_apply_row<Rest...>(fn,
                                            source,
                                            relation_target,
                                            relation,
                                            types + 1,
                                            acc...,
                                            extra...);
            }
        };

        if constexpr (is_relation_term_v<Term>)
        {
            if constexpr (!relation_passes_payload_v<Term>)
            {
                next();
            }
            else
            {
                using View = std::conditional_t<relation_payload_const_v<Term>,
                                                const typename Traits::relation,
                                                typename Traits::relation>;
                next(*static_cast<View*>(relation_payload(relation, source, relation_target)));

                if constexpr (!relation_payload_const_v<Term>)
                {
                    relation_payload_written(relation, source, relation_target);
                }
            }
        }
        else if constexpr (Traits::is_exclude || Traits::is_or || is_enable_term_v<Term>)
        {
            next();
        }
        else
        {
            // The walk already rejected sources outside the matched archetypes, so only an
            // Optional column can be missing here.
            using C = typename Traits::component;
            using View = std::conditional_t<Traits::is_const, const C, C>;
            View* ptr = nullptr;

            if (const void* raw = relation_component(source, *types); raw != nullptr)
            {
                if constexpr (std::is_empty_v<C>)
                {
                    ptr = &shared_empty<C>();
                }
                else
                {
                    ptr = static_cast<View*>(const_cast<void*>(raw));
                }

                if constexpr (!Traits::is_const)
                {
                    mark_modified(source, *types);
                }
            }

            if constexpr (Traits::is_optional)
            {
                next(ptr);
            }
            else
            {
                next(*ptr);
            }
        }
    }

    template <typename... Cs, typename Fn>
    void World::relation_walk(Entity target, bool iterate, Fn&& fn)
    {
        static_assert(((is_relation_term_v<Cs> ? 1 : 0) + ... + 0) > 0);
        constexpr std::size_t kPack = sizeof...(Cs);
        constexpr std::size_t kOrIds = (or_term_count_v<Cs> + ... + 0);
        constexpr std::size_t kOrGroups = (or_group_count_v<Cs> + ... + 0);
        constexpr std::size_t kRel = ((is_relation_term_v<Cs> ? 1 : 0) + ... + 0);
        constexpr std::size_t kMarks =
            (((QueryTerm<Cs>::is_changed || QueryTerm<Cs>::is_added) ? 1 : 0) + ... + 0);
        ComponentTypeId writes[kPack + 1]{};
        ComponentTypeId reads[kPack + 1]{};
        ComponentTypeId excludes[kPack + 1]{};
        ComponentTypeId changed[kPack + 1]{};
        ComponentTypeId added[kPack + 1]{};
        ComponentTypeId or_ids[kOrIds + 1]{};
        std::uint32_t or_groups[kOrGroups + 1]{};
        std::size_t nw = 0;
        std::size_t nr = 0;
        std::size_t ne = 0;
        std::size_t nchanged = 0;
        std::size_t nadded = 0;
        std::size_t nor = 0;
        std::size_t ngroups = 0;
        bool resolved = collect_query_ids<Cs...>(writes,
                                                 nw,
                                                 reads,
                                                 nr,
                                                 excludes,
                                                 ne,
                                                 changed,
                                                 nchanged,
                                                 added,
                                                 nadded,
                                                 or_ids,
                                                 nor,
                                                 or_groups,
                                                 ngroups);

        struct RelInfo
        {
            ComponentTypeId id = 0;
            bool to = false;
        };
        RelInfo rels[kRel == 0 ? 1 : kRel]{};
        std::size_t nrel = 0;
        auto collect_relations = [&](auto tag)
        {
            using Term = typename decltype(tag)::type;

            if constexpr (is_relation_term_v<Term>)
            {
                using R = typename QueryTerm<Term>::relation;
                const void* key = component_type_key<R>();
                constexpr bool write = is_relation_to_v<Term> && !relation_payload_const_v<Term>;

                if (check_declared_access(key, write) != EStatus::Ok)
                {
                    resolved = false;
                    return;
                }

                ComponentTypeId relation = 0;

                if (!find_relation_id(key, relation))
                {
                    resolved = false;
                    return;
                }

                rels[nrel++] = RelInfo{relation, is_relation_to_v<Term>};
            }
        };
        (collect_relations(std::type_identity<Cs>{}), ...);

        if (!resolved || nrel == 0)
        {
            return;
        }

        note_query_success();

        if (iterate && foreign_running())
        {
            note_foreign_system();
            return;
        }

        ComponentTypeId term_types[kPack + 1]{};
        std::size_t term_i = 0;
        auto note_term = [&](auto tag)
        {
            using Term = typename decltype(tag)::type;
            term_types[term_i] = kNoTermType;

            if constexpr (!is_relation_term_v<Term>)
            {
                using Traits = QueryTerm<Term>;

                if constexpr (!Traits::is_exclude && !Traits::is_or && !is_enable_term_v<Term>)
                {
                    ComponentTypeId id = 0;

                    if (query_resolve_type(component_type_key<typename Traits::component>(), id) ==
                        EStatus::Ok)
                    {
                        term_types[term_i] = id;
                    }
                }
            }

            ++term_i;
        };
        (note_term(std::type_identity<Cs>{}), ...);
        ComponentTypeId primary = rels[0].id;
        bool primary_to = false;

        for (std::size_t i = 0; i < nrel; ++i)
        {
            if (rels[i].to)
            {
                primary = rels[i].id;
                primary_to = true;
                break;
            }
        }

        ComponentTypeId filters[kRel == 0 ? 1 : kRel]{};
        std::size_t nfilters = 0;
        bool skipped_primary = false;

        for (std::size_t i = 0; i < nrel; ++i)
        {
            if (rels[i].to)
            {
                continue;
            }

            if (!primary_to && !skipped_primary && rels[i].id == primary)
            {
                skipped_primary = true;
                continue;
            }

            filters[nfilters++] = rels[i].id;
        }

        QueryIds ids{};
        ids.writes = writes;
        ids.write_count = nw;
        ids.reads = reads;
        ids.read_count = nr;
        ids.excludes = excludes;
        ids.exclude_count = ne;
        ids.changed = changed;
        ids.changed_count = nchanged;
        ids.added = added;
        ids.added_count = nadded;
        ids.or_ids = or_ids;
        ids.or_id_count = nor;
        ids.or_groups = or_groups;
        ids.or_group_count = ngroups;
        constexpr std::size_t kInlineMatches = 64;
        std::uint32_t stack[kInlineMatches];
        std::size_t nmatches = query_copy_matches(ids, stack, kInlineMatches);
        std::vector<std::uint32_t> spill;
        const std::uint32_t* matches = stack;

        if (nmatches > kInlineMatches)
        {
            spill.resize(nmatches);
            nmatches = query_copy_matches(ids, spill.data(), spill.size());
            matches = spill.data();
        }

        // Most relation queries name no component, so every archetype matches and the
        // per-source location lookup can be skipped.
        const bool filter_archetypes = nmatches != query_archetype_total();

        if (primary_to && !alive(target))
        {
            return;
        }

        constexpr int kEnableMode = query_enable_mode<Cs...>();
        const bool filter_enable = kEnableMode == 2 || (kEnableMode == 0 && query_any_disabled());
        auto accept = [&](Entity source) -> bool
        {
            if (filter_archetypes && !relation_source_in(source, matches, nmatches))
            {
                return false;
            }

            if constexpr (kMarks > 0)
            {
                for (std::size_t i = 0; i < nchanged; ++i)
                {
                    if (!entity_column_marked(source, changed[i], false))
                    {
                        return false;
                    }
                }

                for (std::size_t i = 0; i < nadded; ++i)
                {
                    if (!entity_column_marked(source, added[i], true))
                    {
                        return false;
                    }
                }
            }

            if constexpr (kRel > 1)
            {
                for (std::size_t i = 0; i < nfilters; ++i)
                {
                    if (!relation_has_target(filters[i], source))
                    {
                        return false;
                    }
                }
            }

            return true;
        };
        const bool began = iterate && begin_query_iteration();
        auto walk = [&](auto&& keep)
        {
            auto emit = [&](Entity source)
            {
                if (accept(source) && keep(source))
                {
                    fn(source, primary, term_types);
                }
            };
            relation_sources(primary,
                             target,
                             primary_to,
                             &emit,
                             [](void* user, Entity source)
                             {
                                 (*static_cast<decltype(emit)*>(user))(source);
                             });
        };

        // Chosen once per walk, so a world with no disabled row pays nothing per source.
        if (filter_enable)
        {
            walk(
                [&](Entity source)
                {
                    return is_enabled(source) != (kEnableMode == 2);
                });
        }
        else
        {
            walk(
                [](Entity)
                {
                    return true;
                });
        }

        if (iterate)
        {
            end_query_iteration(began);
        }
    }

    template <typename... Cs, typename Fn>
    void World::relation_query_each(Entity target, Fn&& fn)
    {
        relation_walk<Cs...>(
            target,
            true,
            [&](Entity source, ComponentTypeId relation, const ComponentTypeId* types)
            {
                relation_apply_row<Cs...>(fn, source, target, relation, types);
            });
    }

    template <typename... Cs>
    std::size_t World::relation_query_count(Entity target) const
    {
        std::size_t total = 0;
        // each opens the iteration buffer; count only fills the mutable query cache.
        const_cast<World*>(this)->relation_walk<Cs...>(
            target,
            false,
            [&](Entity, ComponentTypeId, const ComponentTypeId*)
            {
                ++total;
            });
        return total;
    }

    template <typename... Cs>
    std::size_t Query<Cs...>::count() const
    {
        return world_ == nullptr ? 0 : world_->template query_count<Cs...>();
    }

    template <typename... Cs>
    template <typename Fn>
    void Query<Cs...>::each(Fn&& fn) const
    {
        if (world_ != nullptr)
        {
            world_->template query_each<Cs...>(std::forward<Fn>(fn));
        }
    }

    template <typename... Cs>
    template <typename Fn>
    void Query<Cs...>::each_chunk(Fn&& fn) const
    {
        if (world_ != nullptr)
        {
            world_->template query_each_chunk<Cs...>(std::forward<Fn>(fn));
        }
    }

    template <typename... Cs>
    template <typename Fn>
    void Query<Cs...>::parallel_each(Fn&& fn) const
    {
        if (world_ != nullptr)
        {
            world_->template query_parallel_each<Cs...>(std::forward<Fn>(fn));
        }
    }

    template <typename... Cs>
    template <typename Fn>
    void Query<Cs...>::parallel_each_chunk(Fn&& fn) const
    {
        if (world_ != nullptr)
        {
            world_->template query_parallel_each_chunk<Cs...>(std::forward<Fn>(fn));
        }
    }

    template <typename... Cs>
    std::size_t RelationQuery<Cs...>::count() const
    {
        return world_ == nullptr ? 0 : world_->template relation_query_count<Cs...>(target_);
    }

    template <typename... Cs>
    template <typename Fn>
    void RelationQuery<Cs...>::each(Fn&& fn) const
    {
        if (world_ != nullptr)
        {
            world_->template relation_query_each<Cs...>(target_, std::forward<Fn>(fn));
        }
    }

    inline FrameIndex SystemContext::frame() const
    {
        return world_ != nullptr ? world_->frame() : 0;
    }

    template <typename Event, typename Fn>
    Result<EntityObserverId> SystemContext::observe(Entity entity, Fn&& fn)
    {
        if (world_ == nullptr)
        {
            return Result<EntityObserverId>::err(EStatus::Internal);
        }

        return world_->template observe<Event>(entity, std::forward<Fn>(fn));
    }

    inline EStatus SystemContext::unobserve(EntityObserverId id)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->unobserve(id);
    }

    inline Entity SystemContext::create()
    {
        return world_ != nullptr ? world_->create() : kNullEntity;
    }

    inline EStatus SystemContext::destroy(Entity entity)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->destroy(entity);
    }

    template <typename T>
    EStatus SystemContext::add(Entity entity, const T& value)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->add<T>(entity, value);
    }

    template <typename T, typename U, typename... Rest>
    EStatus SystemContext::add(Entity entity, const T& first, const U& second, const Rest&... rest)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->add<T, U, Rest...>(entity, first, second, rest...);
    }

    template <typename... Ts>
    EStatus SystemContext::remove(Entity entity)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->remove<Ts...>(entity);
    }

    template <typename R>
    EStatus SystemContext::add_relation(Entity source, Entity target, const R& payload)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->add_relation<R>(source, target, payload);
    }

    template <typename R>
    EStatus SystemContext::set_relation(Entity source, Entity target, const R& payload)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->set_relation<R>(source, target, payload);
    }

    template <typename R>
    EStatus SystemContext::remove_relation(Entity source, Entity target)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->remove_relation<R>(source, target);
    }

    inline Entity SystemContext::instantiate(PrefabId id)
    {
        return world_ != nullptr ? world_->instantiate(id) : kNullEntity;
    }

    inline EStatus SystemContext::instantiate_n(PrefabId id, std::uint32_t count, Entity* out)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->instantiate_n(id, count, out);
    }

    template <typename T, typename... Rest>
    Entity SystemContext::instantiate(PrefabId id,
                                      const PrefabOverride<T>& first,
                                      const PrefabOverride<Rest>&... rest)
    {
        return world_ != nullptr ? world_->instantiate(id, first, rest...) : kNullEntity;
    }

    template <typename T, typename... Rest>
    EStatus SystemContext::instantiate_n(PrefabId id,
                                         std::uint32_t count,
                                         Entity* out,
                                         const PrefabOverride<T>& first,
                                         const PrefabOverride<Rest>&... rest)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->instantiate_n(id, count, out, first, rest...);
    }

    inline Entity SystemContext::clone(Entity source)
    {
        return world_ != nullptr ? world_->clone(source) : kNullEntity;
    }

    inline EStatus SystemContext::set_enabled(Entity entity, bool enabled)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->set_enabled(entity, enabled);
    }

    inline bool SystemContext::is_enabled(Entity entity) const
    {
        return world_ != nullptr && world_->is_enabled(entity);
    }

    inline EStatus SystemContext::set_name(Entity entity, std::string_view name)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->set_name(entity, name);
    }

    inline EStatus SystemContext::clear_name(Entity entity)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->clear_name(entity);
    }

    inline std::string_view SystemContext::name(Entity entity) const
    {
        if (world_ == nullptr)
        {
            return {};
        }

        return world_->name(entity);
    }

    inline Entity SystemContext::find_by_name(std::string_view name) const
    {
        return world_ != nullptr ? world_->find_by_name(name) : kNullEntity;
    }

    inline EStatus SystemContext::create_n(std::uint32_t count, Entity* out)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->create_n(count, out);
    }

    template <typename T, typename... Rest>
    EStatus SystemContext::create_n(std::uint32_t count,
                                    Entity* out,
                                    const T& first,
                                    const Rest&... rest)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->create_n<T, Rest...>(count, out, first, rest...);
    }

    template <typename T>
    EStatus SystemContext::emit(const T& value)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->emit<T>(value);
    }

    template <typename T>
    EStatus SystemContext::array_resize(Entity entity, std::uint32_t count)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->array_resize<T>(entity, count);
    }

    template <typename T>
    std::uint32_t SystemContext::array_count(Entity entity) const
    {
        if (world_ == nullptr)
        {
            return 0;
        }

        return world_->array_count<T>(entity);
    }

    template <typename T>
    std::span<const T> SystemContext::array(Entity entity) const
    {
        if (world_ == nullptr)
        {
            return {};
        }

        return world_->array<T>(entity);
    }

    template <typename T>
    std::span<T> SystemContext::array_mut(Entity entity)
    {
        if (world_ == nullptr)
        {
            return {};
        }

        return world_->array_mut<T>(entity);
    }

    template <typename T>
    std::uint32_t SystemContext::message_count() const
    {
        if (world_ == nullptr)
        {
            return 0;
        }

        return world_->message_count<T>();
    }

    template <typename T, typename Fn>
    void SystemContext::each_message(Fn&& fn) const
    {
        if (world_ == nullptr)
        {
            return;
        }

        world_->each_message<T>(std::forward<Fn>(fn));
    }
} // namespace ecs
