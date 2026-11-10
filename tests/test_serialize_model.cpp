#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

struct FuzzA
{
    int value;
};
ECS_COMPONENT(FuzzA);

struct FuzzB
{
    int value;
};
ECS_COMPONENT(FuzzB);

struct FuzzClock
{
    int tick;
};
ECS_COMPONENT_SINGLETON(FuzzClock);

struct FuzzLikes
{
};
ECS_RELATION(FuzzLikes);

struct FuzzChild
{
};
ECS_RELATION_CHILD(FuzzChild);

namespace
{
    struct Lcg
    {
        std::uint32_t state = 1;

        std::uint32_t next()
        {
            state = state * 1664525u + 1013904223u;
            return state;
        }
    };

    void prepare(ecs::World& world)
    {
        ASSERT_EQ(world.register_component<FuzzA>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<FuzzB>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<FuzzClock>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_relation<FuzzLikes>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_relation<FuzzChild>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    }

    void populate(ecs::World& world, std::uint32_t seed)
    {
        Lcg lcg{seed};
        std::vector<ecs::Entity> entities;
        const int steps = 25;

        for (int step = 0; step < steps; ++step)
        {
            const std::uint32_t op = lcg.next() % 6u;

            if (op == 0 || entities.empty())
            {
                const ecs::Entity entity = world.create();

                if (!entity.is_null())
                {
                    entities.push_back(entity);
                }

                continue;
            }

            const ecs::Entity entity = entities[lcg.next() % entities.size()];

            if (!world.alive(entity))
            {
                continue;
            }

            if (op == 1)
            {
                static_cast<void>(world.add<FuzzA>(entity, {static_cast<int>(lcg.next() & 255u)}));
            }
            else if (op == 2)
            {
                static_cast<void>(world.add<FuzzB>(entity, {static_cast<int>(lcg.next() & 255u)}));
            }
            else if (op == 3)
            {
                static_cast<void>(world.destroy(entity));
            }
            else
            {
                const ecs::Entity other = entities[lcg.next() % entities.size()];

                if (!world.alive(other))
                {
                    continue;
                }

                if ((lcg.next() & 1u) == 0)
                {
                    static_cast<void>(world.add_relation<FuzzLikes>(entity, other));
                }
                else
                {
                    static_cast<void>(world.add_relation<FuzzChild>(entity, other));
                }
            }
        }

        static_cast<void>(world.set_singleton<FuzzClock>({static_cast<int>(seed & 1023u)}));
    }

    struct SaveSplitA
    {
        ECS_SYSTEM_NAME(SaveSplitA);
        using Writes = ecs::Writes<FuzzA, FuzzChild>;

        void update(ecs::SystemContext& ctx)
        {
            const ecs::Entity parent = ctx.create();
            const ecs::Entity child = ctx.create();
            static_cast<void>(ctx.add<FuzzA>(parent, {1}));
            static_cast<void>(ctx.add_relation<FuzzChild>(child, parent));
        }
    };

    struct SaveSplitB
    {
        ECS_SYSTEM_NAME(SaveSplitB);
        using Writes = ecs::Writes<FuzzB, FuzzLikes>;

        void update(ecs::SystemContext& ctx)
        {
            const ecs::Entity left = ctx.create();
            const ecs::Entity right = ctx.create();
            static_cast<void>(ctx.add<FuzzB>(left, {2}));
            static_cast<void>(ctx.add_relation<FuzzLikes>(left, right));
        }
    };
} // namespace

TEST(SerializeModel, RoundTripMatchesHashAcrossSeeds)
{
    const std::uint32_t seeds[] = {1,      2,      3,      5,      8,      13,     21,    34,
                                   55,     89,     144,    233,    377,    610,    987,   1009,
                                   2024,   4099,   8191,   16384,  32771,  65521,  99991, 123456,
                                   222222, 314159, 500000, 700001, 900001, 1000003};

    for (std::uint32_t seed : seeds)
    {
        ecs::WorldConfig config{};
        config.thread_count = 1;
        config.max_entities = 128;
        ecs::World world{config};
        prepare(world);
        populate(world, seed);
        const std::uint64_t hash = world.state_hash();
        const auto saved = world.save();
        ASSERT_TRUE(saved.has_value()) << seed;
        ecs::World loaded{config};
        prepare(loaded);
        ASSERT_EQ(loaded.load(saved.value()), ecs::EStatus::Ok) << seed;
        EXPECT_EQ(loaded.state_hash(), hash) << seed;

        auto truncated = saved.value();

        if (truncated.size() > 8)
        {
            truncated.resize(8 + (seed % (truncated.size() - 8)));
        }

        EXPECT_NE(loaded.load(truncated), ecs::EStatus::Ok) << seed;
        EXPECT_EQ(loaded.state_hash(), hash) << seed;
    }
}

TEST(SerializeModel, ThreadCountDoesNotChangeBlob)
{
    auto run = [](std::uint32_t threads)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        config.max_entities = 128;
        ecs::World world{config};
        EXPECT_EQ(world.register_component<FuzzA>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<FuzzB>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<FuzzLikes>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<FuzzChild>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<SaveSplitA>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<SaveSplitB>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        const ecs::EStatus updated = world.update(0.2f);
        EXPECT_EQ(updated, ecs::EStatus::Ok) << world.last_error();
        const auto saved = world.save();
        EXPECT_TRUE(saved.has_value());
        return std::pair<std::uint64_t, std::vector<std::byte>>{
            world.state_hash(),
            saved.has_value() ? saved.value() : std::vector<std::byte>{}};
    };

    const auto one = run(1);
    const auto many = run(4);
    EXPECT_EQ(one.first, many.first);
    EXPECT_EQ(one.second, many.second);
}
