#pragma once

#include <ecs/EStatus.hpp>
#include <ecs/Entity.hpp>
#include <ecs/FrameIndex.hpp>

#include <type_traits>
#include <utility>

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

        template <typename T>
        EStatus remove(Entity entity);

        template <typename Fn>
        void each(Fn&& fn)
        {
            if (world_ == nullptr)
            {
                return;
            }
            each_traits<std::remove_reference_t<Fn>>::run(world_, std::forward<Fn>(fn));
        }

    private:
        template <typename F>
        struct each_traits : each_traits<decltype(&std::remove_reference_t<F>::operator())>
        {
        };

        template <typename R, typename C, typename EntityT, typename... Cs>
        struct each_traits<R (C::*)(EntityT, Cs...) const>
        {
            template <typename WorldT, typename Fn>
            static void run(WorldT* world, Fn&& fn)
            {
                world->template query<std::remove_reference_t<Cs>...>().each(std::forward<Fn>(fn));
            }
        };

        template <typename R, typename C, typename EntityT, typename... Cs>
        struct each_traits<R (C::*)(EntityT, Cs...)>
        {
            template <typename WorldT, typename Fn>
            static void run(WorldT* world, Fn&& fn)
            {
                world->template query<std::remove_reference_t<Cs>...>().each(std::forward<Fn>(fn));
            }
        };

        template <typename R, typename C, typename EntityT, typename... Cs>
        struct each_traits<R (C::*)(EntityT, Cs...) const noexcept>
        {
            template <typename WorldT, typename Fn>
            static void run(WorldT* world, Fn&& fn)
            {
                world->template query<std::remove_reference_t<Cs>...>().each(std::forward<Fn>(fn));
            }
        };

        template <typename R, typename C, typename EntityT, typename... Cs>
        struct each_traits<R (C::*)(EntityT, Cs...) noexcept>
        {
            template <typename WorldT, typename Fn>
            static void run(WorldT* world, Fn&& fn)
            {
                world->template query<std::remove_reference_t<Cs>...>().each(std::forward<Fn>(fn));
            }
        };

        World* world_ = nullptr;
        float dt_ = 0.f;
    };

} // namespace ecs
