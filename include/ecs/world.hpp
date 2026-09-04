#pragma once

#include <ecs/component.hpp>
#include <ecs/config.hpp>
#include <ecs/entity.hpp>
#include <ecs/observer.hpp>
#include <ecs/query.hpp>
#include <ecs/status.hpp>
#include <ecs/system.hpp>

#include <cstddef>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace ecs {

namespace detail {
class CommandBuffer;
}

class World {
public:
    explicit World(WorldConfig config = {});
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    World(World&&) noexcept;
    World& operator=(World&&) noexcept;
    ~World();

    template <typename T>
    Status register_component() {
        static_assert(std::is_trivially_copyable_v<T>);
        static_assert(std::is_trivially_destructible_v<T>);
        return register_component_impl(component_type_key<T>(),
                                       ComponentTraits<T>::name(),
                                       ComponentTraits<T>::flags(),
                                       static_cast<std::uint32_t>(sizeof(T)),
                                       static_cast<std::uint32_t>(alignof(T)));
    }

    template <typename T>
    Status register_system() {
        static_assert(std::is_default_constructible_v<T>);
        static_assert(requires(T& sys, SystemContext& ctx) { sys.update(ctx); });

        using WritesT = typename SystemContext::writes_of<T>::type;
        using ReadsT = typename SystemContext::reads_of<T>::type;
        using ExcludesT = typename SystemContext::excludes_of<T>::type;
        using DependsT = typename SystemContext::depends_on_of<T>::type;

        const void* write_keys[SystemContext::pack_count_v<WritesT> + 1]{};
        const void* read_keys[SystemContext::pack_count_v<ReadsT> + 1]{};
        const void* exclude_keys[SystemContext::pack_count_v<ExcludesT> + 1]{};
        const void* depend_keys[SystemContext::pack_count_v<DependsT> + 1]{};
        std::size_t nw = 0;
        std::size_t nr = 0;
        std::size_t ne = 0;
        std::size_t nd = 0;

        SystemContext::for_each_type<WritesT>::apply([&](auto tag) {
            using C = typename decltype(tag)::type;
            write_keys[nw++] = component_type_key<C>();
        });
        SystemContext::for_each_type<ReadsT>::apply([&](auto tag) {
            using C = typename decltype(tag)::type;
            read_keys[nr++] = component_type_key<C>();
        });
        SystemContext::for_each_type<ExcludesT>::apply([&](auto tag) {
            using C = typename decltype(tag)::type;
            exclude_keys[ne++] = component_type_key<C>();
        });
        SystemContext::for_each_type<DependsT>::apply([&](auto tag) {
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

    Status build();
    Status update(float dt);
    [[nodiscard]] const char* last_error() const;
    [[nodiscard]] FrameIndex frame() const;

    template <typename T>
    [[nodiscard]] Result<ComponentTypeId> component_id() const {
        return component_id_impl(component_type_key<T>());
    }

    template <typename T>
    [[nodiscard]] Result<SystemId> system_id() const {
        return system_id_impl(system_type_key<T>());
    }

    [[nodiscard]] Entity create();
    Status destroy(Entity entity);
    [[nodiscard]] bool alive(Entity entity) const;
    [[nodiscard]] const WorldConfig& config() const;
    [[nodiscard]] EntityIndex living_count() const;
    [[nodiscard]] std::uint64_t state_hash() const;

    template <typename T>
    Status add(Entity entity, const T& value = {}) {
        return add_impl(entity,
                        component_type_key<T>(),
                        &value,
                        static_cast<std::uint32_t>(sizeof(T)));
    }

    template <typename T>
    Status set(Entity entity, const T& value) {
        return set_impl(entity,
                        component_type_key<T>(),
                        &value,
                        static_cast<std::uint32_t>(sizeof(T)));
    }

    template <typename T>
    Status remove(Entity entity) {
        return remove_impl(entity, component_type_key<T>());
    }

    template <typename T>
    [[nodiscard]] bool has(Entity entity) const {
        return has_impl(entity, component_type_key<T>());
    }

    template <typename T>
    [[nodiscard]] const T* get(Entity entity) const {
        return static_cast<const T*>(get_impl(entity, component_type_key<T>()));
    }

    template <typename T>
    [[nodiscard]] T* get_mut(Entity entity) {
        return static_cast<T*>(get_mut_impl(entity, component_type_key<T>()));
    }

    template <typename T>
    Status set_singleton(const T& value) {
        return set_singleton_impl(component_type_key<T>(),
                                  &value,
                                  static_cast<std::uint32_t>(sizeof(T)));
    }

    template <typename T>
    Status remove_singleton() {
        return remove_singleton_impl(component_type_key<T>());
    }

    template <typename T>
    [[nodiscard]] bool has_singleton() const {
        return has_singleton_impl(component_type_key<T>());
    }

    template <typename T>
    [[nodiscard]] const T* singleton() const {
        return static_cast<const T*>(singleton_impl(component_type_key<T>()));
    }

    template <typename T>
    [[nodiscard]] T* singleton_mut() {
        return static_cast<T*>(singleton_mut_impl(component_type_key<T>()));
    }

    template <typename... Cs>
    Query<Cs...> query() {
        return Query<Cs...>(this);
    }

    template <typename Event, typename Fn>
    Status observer(Fn&& fn) {
        using Traits = observer_event_traits<Event>;
        using C = typename Traits::component;
        using D = std::decay_t<Fn>;
        static_assert(std::is_trivially_copyable_v<C>);
        static_assert(std::is_trivially_destructible_v<C>);
        const std::size_t align = alignof(D) == 0 ? 1 : alignof(D);
        const std::size_t bytes = sizeof(D) == 0 ? 1 : sizeof(D);
        void* storage = ::operator new(bytes, std::align_val_t{align});
        ::new (storage) D(std::forward<Fn>(fn));
        return observer_impl(Traits::kind,
                             component_type_key<C>(),
                             storage,
                             &observer_invoke<D, C>,
                             &observer_destroy<D>);
    }

private:
    template <typename... Cs>
    friend class Query;
    friend class SystemContext;
    friend class detail::CommandBuffer;
    friend Status ecs_testing_register_component_desc(World&,
                                                      const char*,
                                                      std::uint32_t,
                                                      std::uint32_t,
                                                      ComponentFlags);
    friend void ecs_testing_fill_component_registry(World&, std::size_t);

    enum class ObserverKind : std::uint8_t {
        Added = 0,
        Modified = 1,
        Removed = 2,
    };

    template <typename E>
    struct observer_event_traits;

    template <typename T>
    struct observer_event_traits<OnAdded<T>> {
        using component = T;
        static constexpr ObserverKind kind = ObserverKind::Added;
    };

    template <typename T>
    struct observer_event_traits<OnModified<T>> {
        using component = T;
        static constexpr ObserverKind kind = ObserverKind::Modified;
    };

    template <typename T>
    struct observer_event_traits<OnRemoved<T>> {
        using component = T;
        static constexpr ObserverKind kind = ObserverKind::Removed;
    };

    struct SystemRegDesc {
        const void* type_key = nullptr;
        const char* name = "";
        Phase phase = Phase::Update;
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

    struct QueryIds {
        const ComponentTypeId* writes = nullptr;
        std::size_t write_count = 0;
        const ComponentTypeId* reads = nullptr;
        std::size_t read_count = 0;
        const ComponentTypeId* excludes = nullptr;
        std::size_t exclude_count = 0;
    };

    [[nodiscard]] bool query_resolve_type(const void* type_key, ComponentTypeId& id) const;
    [[nodiscard]] std::size_t query_count_ids(const QueryIds& ids) const;
    void query_visit_ids(const QueryIds& ids,
                         void (*cb)(Entity, std::uint32_t, std::uint32_t, void*),
                         void* user) const;
    [[nodiscard]] void* query_component_ptr(std::uint32_t archetype,
                                            std::uint32_t row,
                                            ComponentTypeId id) const;

    template <typename T>
    static const void* component_type_key() {
        static const char key{};
        return &key;
    }

    template <typename T>
    static const void* system_type_key() {
        static const char key{};
        return &key;
    }

    template <typename T>
    static void system_construct(void* p) {
        ::new (p) T();
    }

    template <typename T>
    static void system_destruct(void* p) {
        static_cast<T*>(p)->~T();
    }

    template <typename T>
    static void system_call_update(void* p, SystemContext& ctx) {
        static_cast<T*>(p)->update(ctx);
    }

    template <typename D, typename C>
    static void observer_invoke(void* fn, Entity e, const void* bytes) {
        (*static_cast<D*>(fn))(e, *static_cast<const C*>(bytes));
    }

    template <typename D>
    static void observer_destroy(void* fn) {
        static_cast<D*>(fn)->~D();
        const std::size_t align = alignof(D) == 0 ? 1 : alignof(D);
        ::operator delete(fn, std::align_val_t{align});
    }

    Status observer_impl(ObserverKind kind,
                         const void* type_key,
                         void* fn,
                         void (*invoke)(void*, Entity, const void*),
                         void (*destroy)(void*));
    void mark_modified(Entity entity, ComponentTypeId type);
    void mark_modified_at(std::uint32_t archetype, std::uint32_t row, ComponentTypeId type);
    void after_query_each();
    Status drain_observers();

    Status register_component_impl(const void* type_key,
                                   const char* name,
                                   ComponentFlags flags,
                                   std::uint32_t size,
                                   std::uint32_t align);
    Result<ComponentTypeId> component_id_impl(const void* type_key) const;
    Status register_system_impl(const SystemRegDesc& desc);
    Result<SystemId> system_id_impl(const void* type_key) const;
    Entity reserve_entity();
    Status commit_reserved(Entity entity);
    void note_pending(Entity pending, Entity real);
    void forget_pending_for(Entity real);
    [[nodiscard]] Entity resolve_pending(Entity entity) const;
    Status context_add(detail::CommandBuffer* buf,
                       Entity entity,
                       const void* type_key,
                       const void* bytes,
                       std::uint32_t size);
    Status context_remove(detail::CommandBuffer* buf, Entity entity, const void* type_key);
    Status add_impl(Entity entity, const void* type_key, const void* bytes, std::uint32_t size);
    Status set_impl(Entity entity, const void* type_key, const void* bytes, std::uint32_t size);
    Status remove_impl(Entity entity, const void* type_key);
    bool has_impl(Entity entity, const void* type_key) const;
    const void* get_impl(Entity entity, const void* type_key) const;
    void* get_mut_impl(Entity entity, const void* type_key);
    Status set_singleton_impl(const void* type_key, const void* bytes, std::uint32_t size);
    Status remove_singleton_impl(const void* type_key);
    bool has_singleton_impl(const void* type_key) const;
    const void* singleton_impl(const void* type_key) const;
    void* singleton_mut_impl(const void* type_key);

    static void run_system_job(void* user);
    void begin_frame();
    void end_frame();
    Status apply_add(Entity entity, ComponentTypeId type, const void* bytes, std::uint32_t size);
    Status apply_remove(Entity entity, ComponentTypeId type);
    Status apply_set_singleton(ComponentTypeId type, const void* bytes, std::uint32_t size);
    Status apply_remove_singleton(ComponentTypeId type);

    class Impl;
    std::unique_ptr<Impl> impl_;
};

template <typename... Cs>
template <typename Term>
decltype(auto) Query<Cs...>::fetch_ref(World* world, std::uint32_t arch, std::uint32_t row) {
    using Traits = typename Query<Cs...>::template term_traits<Term>;
    using C = typename Traits::component;
    ComponentTypeId id = 0;
    static_cast<void>(world->query_resolve_type(World::component_type_key<C>(), id));
    void* ptr = world->query_component_ptr(arch, row, id);
    if constexpr (Traits::is_const) {
        return *static_cast<const C*>(ptr);
    } else {
        world->mark_modified_at(arch, row, id);
        return *static_cast<C*>(ptr);
    }
}

template <typename... Cs>
template <typename Fn, typename... Acc>
void Query<Cs...>::invoke(Fn&& fn, World*, Entity e, std::uint32_t, std::uint32_t, Acc&&... acc) {
    fn(e, std::forward<Acc>(acc)...);
}

template <typename... Cs>
template <typename Term, typename... Rest, typename Fn, typename... Acc>
void Query<Cs...>::invoke(Fn&& fn,
                          World* world,
                          Entity e,
                          std::uint32_t arch,
                          std::uint32_t row,
                          Acc&&... acc) {
    if constexpr (Query<Cs...>::template term_traits<Term>::is_exclude) {
        invoke<Rest...>(std::forward<Fn>(fn), world, e, arch, row, std::forward<Acc>(acc)...);
    } else {
        invoke<Rest...>(std::forward<Fn>(fn),
                        world,
                        e,
                        arch,
                        row,
                        std::forward<Acc>(acc)...,
                        fetch_ref<Term>(world, arch, row));
    }
}

template <typename... Cs>
std::size_t Query<Cs...>::count() const {
    if (world_ == nullptr) {
        return 0;
    }

    ComponentTypeId writes[sizeof...(Cs) + 1]{};
    ComponentTypeId reads[sizeof...(Cs) + 1]{};
    ComponentTypeId excludes[sizeof...(Cs) + 1]{};
    std::size_t nw = 0;
    std::size_t nr = 0;
    std::size_t ne = 0;
    bool empty = false;

    auto collect = [&](auto tag) {
        using Term = typename decltype(tag)::type;
        using Traits = typename Query<Cs...>::template term_traits<Term>;
        using C = typename Traits::component;
        ComponentTypeId id = 0;
        if (!world_->query_resolve_type(World::component_type_key<C>(), id)) {
            empty = true;
            return;
        }
        if constexpr (Traits::is_exclude) {
            excludes[ne++] = id;
        } else if constexpr (Traits::is_const) {
            reads[nr++] = id;
        } else {
            writes[nw++] = id;
        }
    };
    (collect(std::type_identity<Cs>{}), ...);

    if (empty) {
        return 0;
    }

    World::QueryIds ids{};
    ids.writes = writes;
    ids.write_count = nw;
    ids.reads = reads;
    ids.read_count = nr;
    ids.excludes = excludes;
    ids.exclude_count = ne;
    return world_->query_count_ids(ids);
}

template <typename... Cs>
template <typename Fn>
void Query<Cs...>::each(Fn&& fn) const {
    if (world_ == nullptr) {
        return;
    }

    ComponentTypeId writes[sizeof...(Cs) + 1]{};
    ComponentTypeId reads[sizeof...(Cs) + 1]{};
    ComponentTypeId excludes[sizeof...(Cs) + 1]{};
    std::size_t nw = 0;
    std::size_t nr = 0;
    std::size_t ne = 0;
    bool empty = false;

    auto collect = [&](auto tag) {
        using Term = typename decltype(tag)::type;
        using Traits = typename Query<Cs...>::template term_traits<Term>;
        using C = typename Traits::component;
        ComponentTypeId id = 0;
        if (!world_->query_resolve_type(World::component_type_key<C>(), id)) {
            empty = true;
            return;
        }
        if constexpr (Traits::is_exclude) {
            excludes[ne++] = id;
        } else if constexpr (Traits::is_const) {
            reads[nr++] = id;
        } else {
            writes[nw++] = id;
        }
    };
    (collect(std::type_identity<Cs>{}), ...);

    if (empty) {
        return;
    }

    World::QueryIds ids{};
    ids.writes = writes;
    ids.write_count = nw;
    ids.reads = reads;
    ids.read_count = nr;
    ids.excludes = excludes;
    ids.exclude_count = ne;

    using FnStore = std::remove_reference_t<Fn>;
    struct Ctx {
        FnStore* fn;
        World* world;
    };
    Ctx ctx{&fn, world_};
    world_->query_visit_ids(
        ids,
        [](Entity e, std::uint32_t arch, std::uint32_t row, void* user) {
            auto* c = static_cast<Ctx*>(user);
            Query::invoke<Cs...>(*c->fn, c->world, e, arch, row);
        },
        &ctx);
    world_->after_query_each();
}

inline FrameIndex SystemContext::frame() const {
    return world_ != nullptr ? world_->frame() : 0;
}

template <typename T>
Status SystemContext::add(Entity entity, const T& value) {
    if (world_ == nullptr) {
        return Status::Internal;
    }
    return world_->context_add(commands_,
                               entity,
                               World::component_type_key<T>(),
                               &value,
                               static_cast<std::uint32_t>(sizeof(T)));
}

template <typename T>
Status SystemContext::remove(Entity entity) {
    if (world_ == nullptr) {
        return Status::Internal;
    }
    return world_->context_remove(commands_, entity, World::component_type_key<T>());
}

} // namespace ecs
