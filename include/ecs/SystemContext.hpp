#pragma once

#include <ecs/EStatus.hpp>
#include <ecs/Entity.hpp>
#include <ecs/EntityObserverId.hpp>
#include <ecs/FrameIndex.hpp>
#include <ecs/PrefabId.hpp>
#include <ecs/PrefabOverride.hpp>
#include <ecs/Result.hpp>

#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

namespace ecs
{
    template <typename T>
    struct Optional;
}

namespace ecs
{
    class World;

    class SystemContext
    {
    public:
        SystemContext(World& world, float dt) noexcept
            : world_(&world),
              dt_(dt)
        {
        }

        [[nodiscard]] float dt() const
        {
            return dt_;
        }
        [[nodiscard]] FrameIndex frame() const;
        [[nodiscard]] World& world()
        {
            return *world_;
        }
        Entity create();
        EStatus destroy(Entity entity);

        template <typename T>
        EStatus add(Entity entity, const T& value = {});

        template <typename T, typename U, typename... Rest>
        EStatus add(Entity entity, const T& first, const U& second, const Rest&... rest);

        template <typename... Ts>
        EStatus remove(Entity entity);

        template <typename R>
        EStatus add_relation(Entity source, Entity target, const R& payload = {});

        template <typename R>
        EStatus set_relation(Entity source, Entity target, const R& payload);

        template <typename R>
        EStatus remove_relation(Entity source, Entity target);

        [[nodiscard]] Entity instantiate(PrefabId id);
        EStatus instantiate_n(PrefabId id, std::uint32_t count, Entity* out);

        template <typename T, typename... Rest>
        [[nodiscard]] Entity instantiate(PrefabId id,
                                         const PrefabOverride<T>& first,
                                         const PrefabOverride<Rest>&... rest);

        template <typename T, typename... Rest>
        EStatus instantiate_n(PrefabId id,
                              std::uint32_t count,
                              Entity* out,
                              const PrefabOverride<T>& first,
                              const PrefabOverride<Rest>&... rest);
        [[nodiscard]] Entity clone(Entity source);
        EStatus set_enabled(Entity entity, bool enabled);
        [[nodiscard]] bool is_enabled(Entity entity) const;
        EStatus set_name(Entity entity, std::string_view name);
        EStatus clear_name(Entity entity);
        [[nodiscard]] std::string_view name(Entity entity) const;
        [[nodiscard]] Entity find_by_name(std::string_view name) const;
        EStatus create_n(std::uint32_t count, Entity* out);

        template <typename T, typename... Rest>
        EStatus create_n(std::uint32_t count, Entity* out, const T& first, const Rest&... rest);

        template <typename T>
        EStatus array_resize(Entity entity, std::uint32_t count);

        template <typename T>
        [[nodiscard]] std::uint32_t array_count(Entity entity) const;

        template <typename T>
        [[nodiscard]] std::span<const T> array(Entity entity) const;

        template <typename T>
        [[nodiscard]] std::span<T> array_mut(Entity entity);

        template <typename Event, typename Fn>
        Result<EntityObserverId> observe(Entity entity, Fn&& fn);

        EStatus unobserve(EntityObserverId id);

        template <typename T>
        EStatus emit(const T& value = {});

        template <typename T>
        [[nodiscard]] std::uint32_t message_count() const;

        template <typename T, typename Fn>
        void each_message(Fn&& fn) const;

        template <typename Fn>
        void each(Fn&& fn)
        {
            if (world_ == nullptr)
            {
                return;
            }

            each_traits<std::remove_reference_t<Fn>>::run(world_, std::forward<Fn>(fn));
        }

        template <typename Fn>
        void parallel_each(Fn&& fn)
        {
            if (world_ == nullptr)
            {
                return;
            }

            each_traits<std::remove_reference_t<Fn>>::template run<true>(world_,
                                                                         std::forward<Fn>(fn));
        }

    private:
        template <typename T>
        struct EachParam
        {
            using query_type = std::remove_reference_t<T>;
        };

        template <typename T>
        struct EachParam<T*>
        {
            using query_type = Optional<T>;
        };

        template <typename... Terms>
        struct EachDispatch
        {
            template <bool Parallel = false, typename WorldT, typename Fn>
            static void run(WorldT* world, Fn&& fn)
            {
                if constexpr (Parallel)
                {
                    world->template query<Terms...>().parallel_each(std::forward<Fn>(fn));
                }
                else
                {
                    world->template query<Terms...>().each(std::forward<Fn>(fn));
                }
            }
        };

        template <typename... Args>
        struct EachLead
        {
        };

        template <typename First, typename... Rest>
        struct EachLead<First, Rest...>
        {
            template <bool Parallel = false, typename WorldT, typename Fn>
            static void run(WorldT* world, Fn&& fn)
            {
                if constexpr (std::is_same_v<std::remove_cvref_t<First>, Entity>)
                {
                    EachDispatch<typename EachParam<Rest>::query_type...>::template run<Parallel>(
                        world,
                        std::forward<Fn>(fn));
                }
                else
                {
                    EachDispatch<typename EachParam<First>::query_type,
                                 typename EachParam<Rest>::query_type...>::
                        template run<Parallel>(world, std::forward<Fn>(fn));
                }
            }
        };

        template <typename Sig>
        struct EachSig;

        template <typename R, typename C, typename... Args>
        struct EachSig<R (C::*)(Args...) const>
        {
            template <bool Parallel = false, typename WorldT, typename Fn>
            static void run(WorldT* world, Fn&& fn)
            {
                if constexpr (sizeof...(Args) == 0)
                {
                    if constexpr (Parallel)
                    {
                        world->template query<>().parallel_each(std::forward<Fn>(fn));
                    }
                    else
                    {
                        world->template query<>().each(std::forward<Fn>(fn));
                    }
                }
                else
                {
                    EachLead<Args...>::template run<Parallel>(world, std::forward<Fn>(fn));
                }
            }
        };

        template <typename R, typename C, typename... Args>
        struct EachSig<R (C::*)(Args...)>
        {
            template <bool Parallel = false, typename WorldT, typename Fn>
            static void run(WorldT* world, Fn&& fn)
            {
                if constexpr (sizeof...(Args) == 0)
                {
                    if constexpr (Parallel)
                    {
                        world->template query<>().parallel_each(std::forward<Fn>(fn));
                    }
                    else
                    {
                        world->template query<>().each(std::forward<Fn>(fn));
                    }
                }
                else
                {
                    EachLead<Args...>::template run<Parallel>(world, std::forward<Fn>(fn));
                }
            }
        };

        template <typename R, typename C, typename... Args>
        struct EachSig<R (C::*)(Args...) const noexcept>
        {
            template <bool Parallel = false, typename WorldT, typename Fn>
            static void run(WorldT* world, Fn&& fn)
            {
                if constexpr (sizeof...(Args) == 0)
                {
                    if constexpr (Parallel)
                    {
                        world->template query<>().parallel_each(std::forward<Fn>(fn));
                    }
                    else
                    {
                        world->template query<>().each(std::forward<Fn>(fn));
                    }
                }
                else
                {
                    EachLead<Args...>::template run<Parallel>(world, std::forward<Fn>(fn));
                }
            }
        };

        template <typename R, typename C, typename... Args>
        struct EachSig<R (C::*)(Args...) noexcept>
        {
            template <bool Parallel = false, typename WorldT, typename Fn>
            static void run(WorldT* world, Fn&& fn)
            {
                if constexpr (sizeof...(Args) == 0)
                {
                    if constexpr (Parallel)
                    {
                        world->template query<>().parallel_each(std::forward<Fn>(fn));
                    }
                    else
                    {
                        world->template query<>().each(std::forward<Fn>(fn));
                    }
                }
                else
                {
                    EachLead<Args...>::template run<Parallel>(world, std::forward<Fn>(fn));
                }
            }
        };

        template <typename F>
        struct each_traits : EachSig<decltype(&std::remove_reference_t<F>::operator())>
        {
        };

        World* world_ = nullptr;
        float dt_ = 0.f;
    };
} // namespace ecs
