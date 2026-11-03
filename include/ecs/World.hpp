#pragma once

#include <ecs/ComponentTraits.hpp>
#include <ecs/ComponentTypeId.hpp>
#include <ecs/EComponentFlags.hpp>
#include <ecs/EPhase.hpp>
#include <ecs/EStatus.hpp>
#include <ecs/Entity.hpp>
#include <ecs/EntityIndex.hpp>
#include <ecs/FrameIndex.hpp>
#include <ecs/ObserverId.hpp>
#include <ecs/OnAdded.hpp>
#include <ecs/OnModified.hpp>
#include <ecs/OnRemoved.hpp>
#include <ecs/Query.hpp>
#include <ecs/QueryTerm.hpp>
#include <ecs/Result.hpp>
#include <ecs/SystemContext.hpp>
#include <ecs/SystemDependsOn.hpp>
#include <ecs/SystemExcludes.hpp>
#include <ecs/SystemForEachType.hpp>
#include <ecs/SystemId.hpp>
#include <ecs/SystemReads.hpp>
#include <ecs/SystemTraits.hpp>
#include <ecs/SystemWrites.hpp>
#include <ecs/WorldConfig.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace ecs
{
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

        template <typename T>
        EStatus register_component()
        {
            static_assert(std::is_trivially_copyable_v<T>);
            static_assert(std::is_trivially_destructible_v<T>);
            return register_component_impl(component_type_key<T>(),
                                           ComponentTraits<T>::name(),
                                           ComponentTraits<T>::flags(),
                                           static_cast<std::uint32_t>(sizeof(T)),
                                           static_cast<std::uint32_t>(alignof(T)));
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
        EStatus destroy(Entity entity);
        [[nodiscard]] bool alive(Entity entity) const;
        [[nodiscard]] const WorldConfig& config() const;
        [[nodiscard]] EntityIndex living_count() const;
        [[nodiscard]] std::uint64_t state_hash() const;

        template <typename T>
        EStatus add(Entity entity, const T& value = {})
        {
            return add_impl(entity,
                            component_type_key<T>(),
                            &value,
                            static_cast<std::uint32_t>(sizeof(T)));
        }

        template <typename T>
        EStatus set(Entity entity, const T& value)
        {
            return set_impl(entity,
                            component_type_key<T>(),
                            &value,
                            static_cast<std::uint32_t>(sizeof(T)));
        }

        template <typename T>
        EStatus remove(Entity entity)
        {
            return remove_impl(entity, component_type_key<T>());
        }

        template <typename T>
        [[nodiscard]] bool has(Entity entity) const
        {
            return has_impl(entity, component_type_key<T>());
        }

        template <typename T>
        [[nodiscard]] const T* get(Entity entity) const
        {
            return static_cast<const T*>(get_impl(entity, component_type_key<T>()));
        }

        template <typename T>
        [[nodiscard]] T* get_mut(Entity entity)
        {
            return static_cast<T*>(get_mut_impl(entity, component_type_key<T>()));
        }

        template <typename T>
        EStatus set_singleton(const T& value)
        {
            return set_singleton_impl(component_type_key<T>(),
                                      &value,
                                      static_cast<std::uint32_t>(sizeof(T)));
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
            return static_cast<const T*>(singleton_impl(component_type_key<T>()));
        }

        template <typename T>
        [[nodiscard]] T* singleton_mut()
        {
            return static_cast<T*>(singleton_mut_impl(component_type_key<T>()));
        }

        template <typename... Cs>
        Query<Cs...> query()
        {
            return Query<Cs...>(this);
        }

        template <typename... Cs>
        [[nodiscard]] std::size_t query_count() const;

        template <typename... Cs, typename Fn>
        void query_each(Fn&& fn);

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
            const EStatus status = observer_impl(Traits::kind,
                                                 component_type_key<C>(),
                                                 storage,
                                                 &observer_invoke<D, C>,
                                                 &observer_destroy<D>,
                                                 &id);

            if (status != EStatus::Ok)
            {
                return Result<ObserverId>::err(status);
            }

            return Result<ObserverId>::ok(id);
        }

        EStatus remove_observer(ObserverId id);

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
        };

        template <typename T>
        struct observer_event_traits<OnModified<T>>
        {
            using component = T;
            static constexpr EObserverKind kind = EObserverKind::Modified;
        };

        template <typename T>
        struct observer_event_traits<OnRemoved<T>>
        {
            using component = T;
            static constexpr EObserverKind kind = EObserverKind::Removed;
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
        };

        [[nodiscard]] EStatus query_resolve_type(const void* type_key, ComponentTypeId& id) const;
        void note_status(EStatus status, const char* message) const;
        void note_query_success() const;
        [[nodiscard]] EStatus check_declared_access(const void* type_key, bool write) const;
        [[nodiscard]] bool begin_query_iteration();
        void end_query_iteration(bool began);
        [[nodiscard]] std::size_t query_count_ids(const QueryIds& ids) const;
        [[nodiscard]] bool query_row_kept(std::uint32_t archetype,
                                          std::uint32_t row,
                                          const QueryIds& ids) const;
        void query_visit_ids(const QueryIds& ids,
                             void (*cb)(Entity, std::uint32_t, std::uint32_t, void*),
                             void* user) const;
        [[nodiscard]] void* query_component_ptr(std::uint32_t archetype,
                                                std::uint32_t row,
                                                ComponentTypeId id) const;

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
                                             std::size_t& added_count) const;

        template <typename T>
        static const void* component_type_key()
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
            (*static_cast<D*>(fn))(e, *static_cast<const C*>(bytes));
        }

        template <typename D>
        static void observer_destroy(void* fn)
        {
            static_cast<D*>(fn)->~D();
            const std::size_t align = alignof(D) == 0 ? 1 : alignof(D);
            ::operator delete(fn, std::align_val_t{align});
        }

        template <typename Term>
        decltype(auto) query_fetch_ref(std::uint32_t arch, std::uint32_t row);

        template <typename... Cs, typename Fn, typename... Acc>
        void query_invoke(Fn&& fn, Entity e, std::uint32_t arch, std::uint32_t row, Acc&&... acc);

        template <typename Term, typename... Rest, typename Fn, typename... Acc>
        void query_invoke_term(Fn&& fn,
                               Entity e,
                               std::uint32_t arch,
                               std::uint32_t row,
                               Acc&&... acc);

        EStatus observer_impl(EObserverKind kind,
                              const void* type_key,
                              void* fn,
                              void (*invoke)(void*, Entity, const void*),
                              void (*destroy)(void*),
                              ObserverId* out);
        EStatus remove_observer_now(ObserverId id);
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
                                        std::uint32_t align);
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
        EStatus context_remove(Commands* commands, Entity entity, const void* type_key);
        EStatus add_impl(Entity entity,
                         const void* type_key,
                         const void* bytes,
                         std::uint32_t size);
        EStatus set_impl(Entity entity,
                         const void* type_key,
                         const void* bytes,
                         std::uint32_t size);
        EStatus remove_impl(Entity entity, const void* type_key);
        bool has_impl(Entity entity, const void* type_key) const;
        const void* get_impl(Entity entity, const void* type_key) const;
        void* get_mut_impl(Entity entity, const void* type_key);
        EStatus set_singleton_impl(const void* type_key, const void* bytes, std::uint32_t size);
        EStatus remove_singleton_impl(const void* type_key);
        bool has_singleton_impl(const void* type_key) const;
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
        EStatus apply_remove(Entity entity, ComponentTypeId type);
        EStatus apply_set_singleton(ComponentTypeId type, const void* bytes, std::uint32_t size);
        EStatus apply_remove_singleton(ComponentTypeId type);

        class Impl;
        std::unique_ptr<Impl> impl_;
    };

    template <typename Term>
    decltype(auto) World::query_fetch_ref(std::uint32_t arch, std::uint32_t row)
    {
        using Traits = QueryTerm<Term>;
        using C = typename Traits::component;
        ComponentTypeId id = 0;
        const EStatus resolved = query_resolve_type(component_type_key<C>(), id);

        if constexpr (Traits::is_optional)
        {
            if (resolved != EStatus::Ok)
            {
                if constexpr (Traits::is_const)
                {
                    return static_cast<const C*>(nullptr);
                }
                else
                {
                    return static_cast<C*>(nullptr);
                }
            }

            void* ptr = query_component_ptr(arch, row, id);

            if (ptr == nullptr)
            {
                if constexpr (Traits::is_const)
                {
                    return static_cast<const C*>(nullptr);
                }
                else
                {
                    return static_cast<C*>(nullptr);
                }
            }

            if constexpr (Traits::is_const)
            {
                return static_cast<const C*>(ptr);
            }
            else
            {
                mark_modified_at(arch, row, id);
                return static_cast<C*>(ptr);
            }
        }
        else if constexpr (Traits::is_const)
        {
            static_cast<void>(resolved);
            void* ptr = query_component_ptr(arch, row, id);
            return *static_cast<const C*>(ptr);
        }
        else
        {
            static_cast<void>(resolved);
            void* ptr = query_component_ptr(arch, row, id);
            mark_modified_at(arch, row, id);
            return *static_cast<C*>(ptr);
        }
    }

    template <typename... Cs, typename Fn, typename... Acc>
    void World::query_invoke(Fn&& fn, Entity e, std::uint32_t, std::uint32_t, Acc&&... acc)
    {
        using FnObj = std::remove_reference_t<Fn>;

        if constexpr (std::is_invocable_v<FnObj&, Entity, Acc...>)
        {
            fn(e, std::forward<Acc>(acc)...);
        }
        else
        {
            static_cast<void>(e);
            fn(std::forward<Acc>(acc)...);
        }
    }

    template <typename Term, typename... Rest, typename Fn, typename... Acc>
    void World::query_invoke_term(Fn&& fn,
                                  Entity e,
                                  std::uint32_t arch,
                                  std::uint32_t row,
                                  Acc&&... acc)
    {
        if constexpr (QueryTerm<Term>::is_exclude)
        {
            if constexpr (sizeof...(Rest) == 0)
            {
                query_invoke<Rest...>(std::forward<Fn>(fn),
                                      e,
                                      arch,
                                      row,
                                      std::forward<Acc>(acc)...);
            }
            else
            {
                query_invoke_term<Rest...>(std::forward<Fn>(fn),
                                           e,
                                           arch,
                                           row,
                                           std::forward<Acc>(acc)...);
            }
        }
        else if constexpr (sizeof...(Rest) == 0)
        {
            query_invoke<Rest...>(std::forward<Fn>(fn),
                                  e,
                                  arch,
                                  row,
                                  std::forward<Acc>(acc)...,
                                  query_fetch_ref<Term>(arch, row));
        }
        else
        {
            query_invoke_term<Rest...>(std::forward<Fn>(fn),
                                       e,
                                       arch,
                                       row,
                                       std::forward<Acc>(acc)...,
                                       query_fetch_ref<Term>(arch, row));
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
                                  std::size_t& added_count) const
    {
        static_cast<void>(changed);
        static_cast<void>(changed_count);
        static_cast<void>(added);
        static_cast<void>(added_count);
        bool resolved = true;
        auto collect = [&](auto tag)
        {
            using Term = typename decltype(tag)::type;
            using Traits = QueryTerm<Term>;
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
            }

            if constexpr (Traits::is_added)
            {
                added[added_count++] = id;
            }
        };
        (collect(std::type_identity<Cs>{}), ...);
        return resolved;
    }

    template <typename... Cs>
    std::size_t World::query_count() const
    {
        ComponentTypeId writes[sizeof...(Cs) + 1]{};
        ComponentTypeId reads[sizeof...(Cs) + 1]{};
        ComponentTypeId excludes[sizeof...(Cs) + 1]{};
        ComponentTypeId changed[sizeof...(Cs) + 1]{};
        ComponentTypeId added[sizeof...(Cs) + 1]{};
        std::size_t nw = 0;
        std::size_t nr = 0;
        std::size_t ne = 0;
        std::size_t nchanged = 0;
        std::size_t nadded = 0;

        if (!collect_query_ids<
                Cs...>(writes, nw, reads, nr, excludes, ne, changed, nchanged, added, nadded))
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
        return query_count_ids(ids);
    }

    template <typename... Cs, typename Fn>
    void World::query_each(Fn&& fn)
    {
        ComponentTypeId writes[sizeof...(Cs) + 1]{};
        ComponentTypeId reads[sizeof...(Cs) + 1]{};
        ComponentTypeId excludes[sizeof...(Cs) + 1]{};
        ComponentTypeId changed[sizeof...(Cs) + 1]{};
        ComponentTypeId added[sizeof...(Cs) + 1]{};
        std::size_t nw = 0;
        std::size_t nr = 0;
        std::size_t ne = 0;
        std::size_t nchanged = 0;
        std::size_t nadded = 0;

        if (!collect_query_ids<
                Cs...>(writes, nw, reads, nr, excludes, ne, changed, nchanged, added, nadded))
        {
            return;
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

        using FnStore = std::remove_reference_t<Fn>;
        struct Ctx
        {
            FnStore* fn;
            World* world;
        };
        Ctx ctx{&fn, this};
        const bool began = begin_query_iteration();
        query_visit_ids(
            ids,
            [](Entity e, std::uint32_t arch, std::uint32_t row, void* user)
            {
                auto* c = static_cast<Ctx*>(user);

                if constexpr (sizeof...(Cs) == 0)
                {
                    c->world->template query_invoke<Cs...>(*c->fn, e, arch, row);
                }
                else
                {
                    c->world->template query_invoke_term<Cs...>(*c->fn, e, arch, row);
                }
            },
            &ctx);
        end_query_iteration(began);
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

    inline FrameIndex SystemContext::frame() const
    {
        return world_ != nullptr ? world_->frame() : 0;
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

    template <typename T>
    EStatus SystemContext::remove(Entity entity)
    {
        if (world_ == nullptr)
        {
            return EStatus::Internal;
        }

        return world_->remove<T>(entity);
    }
} // namespace ecs
