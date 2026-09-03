#pragma once

#include <ecs/config.hpp>
#include <ecs/entity.hpp>
#include <ecs/status.hpp>

#include <cstddef>
#include <type_traits>
#include <utility>

namespace ecs {

class World;

namespace detail {
class CommandBuffer;
}

template <typename... Ts>
struct Reads {};

template <typename... Ts>
struct Writes {};

template <typename... Ts>
struct Excludes {};

template <typename... Ts>
struct DependsOn {};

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

namespace system_detail {

template <typename T, typename = void>
struct writes_of {
    using type = Writes<>;
};

template <typename T>
struct writes_of<T, std::void_t<typename T::Writes>> {
    using type = typename T::Writes;
};

template <typename T, typename = void>
struct reads_of {
    using type = Reads<>;
};

template <typename T>
struct reads_of<T, std::void_t<typename T::Reads>> {
    using type = typename T::Reads;
};

template <typename T, typename = void>
struct excludes_of {
    using type = Excludes<>;
};

template <typename T>
struct excludes_of<T, std::void_t<typename T::Excludes>> {
    using type = typename T::Excludes;
};

template <typename T, typename = void>
struct depends_on_of {
    using type = DependsOn<>;
};

template <typename T>
struct depends_on_of<T, std::void_t<typename T::DependsOn>> {
    using type = typename T::DependsOn;
};

template <typename Pack>
inline constexpr std::size_t pack_count_v = 0;

template <template <typename...> class Pack, typename... Ts>
inline constexpr std::size_t pack_count_v<Pack<Ts...>> = sizeof...(Ts);

template <typename Pack>
struct for_each_type;

template <template <typename...> class Pack, typename... Ts>
struct for_each_type<Pack<Ts...>> {
    template <typename F>
    static void apply(F&& f) {
        (f(std::type_identity<Ts>{}), ...);
    }
};

template <typename F>
struct each_traits : each_traits<decltype(&std::remove_reference_t<F>::operator())> {};

template <typename R, typename C, typename EntityT, typename... Cs>
struct each_traits<R (C::*)(EntityT, Cs...) const> {
    template <typename WorldT, typename Fn>
    static void run(WorldT* world,
                    const ComponentTypeId* extra_excludes,
                    std::size_t extra_exclude_count,
                    Fn&& fn) {
        world->template query<std::remove_reference_t<Cs>...>().each(std::forward<Fn>(fn),
                                                                     extra_excludes,
                                                                     extra_exclude_count);
    }
};

template <typename R, typename C, typename EntityT, typename... Cs>
struct each_traits<R (C::*)(EntityT, Cs...)> {
    template <typename WorldT, typename Fn>
    static void run(WorldT* world,
                    const ComponentTypeId* extra_excludes,
                    std::size_t extra_exclude_count,
                    Fn&& fn) {
        world->template query<std::remove_reference_t<Cs>...>().each(std::forward<Fn>(fn),
                                                                     extra_excludes,
                                                                     extra_exclude_count);
    }
};

template <typename R, typename C, typename EntityT, typename... Cs>
struct each_traits<R (C::*)(EntityT, Cs...) const noexcept> {
    template <typename WorldT, typename Fn>
    static void run(WorldT* world,
                    const ComponentTypeId* extra_excludes,
                    std::size_t extra_exclude_count,
                    Fn&& fn) {
        world->template query<std::remove_reference_t<Cs>...>().each(std::forward<Fn>(fn),
                                                                     extra_excludes,
                                                                     extra_exclude_count);
    }
};

template <typename R, typename C, typename EntityT, typename... Cs>
struct each_traits<R (C::*)(EntityT, Cs...) noexcept> {
    template <typename WorldT, typename Fn>
    static void run(WorldT* world,
                    const ComponentTypeId* extra_excludes,
                    std::size_t extra_exclude_count,
                    Fn&& fn) {
        world->template query<std::remove_reference_t<Cs>...>().each(std::forward<Fn>(fn),
                                                                     extra_excludes,
                                                                     extra_exclude_count);
    }
};

} // namespace system_detail

class SystemContext {
public:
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
        system_detail::each_traits<std::remove_reference_t<Fn>>::run(world_,
                                                                     excludes_,
                                                                     exclude_count_,
                                                                     std::forward<Fn>(fn));
    }

private:
    friend class World;

    SystemContext(World* world,
                  float dt,
                  detail::CommandBuffer* commands,
                  const ComponentTypeId* excludes = nullptr,
                  std::size_t exclude_count = 0) noexcept
        : world_(world),
          dt_(dt),
          commands_(commands),
          excludes_(excludes),
          exclude_count_(exclude_count) {}

    World* world_ = nullptr;
    float dt_ = 0.f;
    detail::CommandBuffer* commands_ = nullptr;
    const ComponentTypeId* excludes_ = nullptr;
    std::size_t exclude_count_ = 0;
};

} // namespace ecs
