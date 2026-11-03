#include <ecs/Added.hpp>
#include <ecs/Changed.hpp>
#include <ecs/World.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <thread>
#include <vector>

struct ThreadMarkA
{
    int v;
};
ECS_COMPONENT(ThreadMarkA);

struct ThreadMarkB
{
    int v;
};
ECS_COMPONENT(ThreadMarkB);

namespace
{
    void run_world(int rounds, std::atomic<long>& bad)
    {
        for (int round = 0; round < rounds; ++round)
        {
            ecs::World world;
            static_cast<void>(world.register_component<ThreadMarkA>());
            static_cast<void>(world.register_component<ThreadMarkB>());
            static_cast<void>(world.build());
            std::vector<ecs::Entity> entities;
            entities.reserve(120);

            for (int i = 0; i < 120; ++i)
            {
                const ecs::Entity entity = world.create();
                static_cast<void>(world.add<ThreadMarkA>(entity, {i}));

                if ((i % 2) != 0)
                {
                    static_cast<void>(world.add<ThreadMarkB>(entity, {i}));
                }

                entities.push_back(entity);
            }

            for (int i = 0; i < 120; i += 3)
            {
                static_cast<void>(
                    world.get_mut<ThreadMarkA>(entities[static_cast<std::size_t>(i)]));
            }

            std::size_t changed = 0;
            world.query<ecs::Changed<const ThreadMarkA>>().each(
                [&](ecs::Entity, const ThreadMarkA&)
                {
                    ++changed;
                });
            std::size_t added = 0;
            world.query<ecs::Added<const ThreadMarkB>>().each(
                [&](ecs::Entity, const ThreadMarkB&)
                {
                    ++added;
                });

            if (changed != 40 || added != 60)
            {
                bad.fetch_add(1);
            }

            for (int i = 0; i < 120; i += 2)
            {
                static_cast<void>(world.destroy(entities[static_cast<std::size_t>(i)]));
            }
        }
    }
} // namespace

TEST(MarkThreads, SeveralWorldsDoNotShareMarks)
{
    constexpr int kThreads = 4;
    constexpr int kRounds = 30;
    std::atomic<long> bad{0};
    std::vector<std::thread> threads;
    threads.reserve(kThreads);

    for (int index = 0; index < kThreads; ++index)
    {
        threads.emplace_back(run_world, kRounds, std::ref(bad));
    }

    for (std::thread& thread : threads)
    {
        thread.join();
    }

    EXPECT_EQ(bad.load(), 0);
}
