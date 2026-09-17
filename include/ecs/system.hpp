#pragma once

#include <ecs/config.hpp>
#include <ecs/entity.hpp>
#include <ecs/status.hpp>

#include <cstddef>
#include <type_traits>
#include <utility>

namespace ecs {

class World;

template <typename... Ts>
struct Reads {};

template <typename... Ts>
struct Writes {};

template <typename... Ts>
struct Excludes {};

template <typename... Ts>
struct DependsOn {};

template <typename T, typename = void>
struct system_writes {
    using type = Writes<>;
};

template <typename T>
struct system_writes<T, std::void_t<typename T::Writes>> {
    using type = typename T::Writes;
};

template <typename T, typename = void>
struct system_reads {
    using type = Reads<>;
};

template <typename T>
struct system_reads<T, std::void_t<typename T::Reads>> {
    using type = typename T::Reads;
};

template <typename T, typename = void>
struct system_excludes {
    using type = Excludes<>;
};

template <typename T>
struct system_excludes<T, std::void_t<typename T::Excludes>> {
    using type = typename T::Excludes;
};

template <typename T, typename = void>
struct system_depends_on {
    using type = DependsOn<>;
};

template <typename T>
struct system_depends_on<T, std::void_t<typename T::DependsOn>> {
    using type = typename T::DependsOn;
};

template <typename Pack>
inline constexpr std::size_t system_pack_count_v = 0;

template <template <typename...> class Pack, typename... Ts>
inline constexpr std::size_t system_pack_count_v<Pack<Ts...>> = sizeof...(Ts);

template <typename Pack>
struct system_for_each_type;

template <template <typename...> class Pack, typename... Ts>
struct system_for_each_type<Pack<Ts...>> {
    template <typename F>
    static void apply(F&& f) {
        (f(std::type_identity<Ts>{}), ...);
    }
};

template <typename T>
struct SystemTraits {
    static constexpr const char* name() { return T::ecs_name; }
    static constexpr Phase phase() {
        if constexpr (requires { T::phase; }) {
            return T::phase;
        } else {
            return Phase::Update;
        }
    }
};

class SystemContext {
public:
    SystemContext(World& world, float dt) noexcept
        : world_(&world),
          dt_(dt) {}

    [[nodiscard]] float dt() const { return dt_; }
    [[nodiscard]] FrameIndex frame() const;
    [[nodiscard]] World& world() { return *world_; }
    Entity create();
    Status destroy(Entity entity);

    template <typename T>
    Status add(Entity entity, const T& value = {});

    template <typename T>
    Status remove(Entity entity);

    template <typename Fn>
    void each(Fn&& fn) {
        if (world_ == nullptr) {
            return;
        }
        each_traits<std::remove_reference_t<Fn>>::run(world_, std::forward<Fn>(fn));
    }

private:
    template <typename F>
    struct each_traits : each_traits<decltype(&std::remove_reference_t<F>::operator())> {};

    template <typename R, typename C, typename EntityT, typename... Cs>
    struct each_traits<R (C::*)(EntityT, Cs...) const> {
        template <typename WorldT, typename Fn>
        static void run(WorldT* world, Fn&& fn) {
            world->template query<std::remove_reference_t<Cs>...>().each(std::forward<Fn>(fn));
        }
    };

    template <typename R, typename C, typename EntityT, typename... Cs>
    struct each_traits<R (C::*)(EntityT, Cs...)> {
        template <typename WorldT, typename Fn>
        static void run(WorldT* world, Fn&& fn) {
            world->template query<std::remove_reference_t<Cs>...>().each(std::forward<Fn>(fn));
        }
    };

    template <typename R, typename C, typename EntityT, typename... Cs>
    struct each_traits<R (C::*)(EntityT, Cs...) const noexcept> {
        template <typename WorldT, typename Fn>
        static void run(WorldT* world, Fn&& fn) {
            world->template query<std::remove_reference_t<Cs>...>().each(std::forward<Fn>(fn));
        }
    };

    template <typename R, typename C, typename EntityT, typename... Cs>
    struct each_traits<R (C::*)(EntityT, Cs...) noexcept> {
        template <typename WorldT, typename Fn>
        static void run(WorldT* world, Fn&& fn) {
            world->template query<std::remove_reference_t<Cs>...>().each(std::forward<Fn>(fn));
        }
    };

    World* world_ = nullptr;
    float dt_ = 0.f;
};

} // namespace ecs
