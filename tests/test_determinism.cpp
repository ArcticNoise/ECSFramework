#include <ecs/DependsOn.hpp>
#include <ecs/OnRemoved.hpp>
#include <ecs/SystemContext.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

struct DetPos
{
    float x, y, z;
};
ECS_COMPONENT(DetPos);

struct DetVel
{
    float x, y, z;
};
ECS_COMPONENT(DetVel);

struct DetHit
{
    int dmg;
};
ECS_COMPONENT_ONEFRAME(DetHit);

struct DetAlpha
{
    int v;
};
ECS_COMPONENT(DetAlpha);

struct DetZulu
{
    int v;
};
ECS_COMPONENT(DetZulu);

namespace
{
    struct CycleY;

    struct CycleX
    {
        static constexpr const char* ecs_name = "A";
        using DependsOn = ecs::DependsOn<CycleY>;
        void update(ecs::SystemContext& ctx)
        {
            (void)ctx;
        }
    };

    struct CycleY
    {
        static constexpr const char* ecs_name = "B";
        using DependsOn = ecs::DependsOn<CycleX>;
        void update(ecs::SystemContext& ctx)
        {
            (void)ctx;
        }
    };

    struct DetPosWriter
    {
        static constexpr const char* ecs_name = "DetPosWriter";
        using Writes = ecs::Writes<DetPos>;
        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity, DetPos& p)
                {
                    p.x += 1.f;
                });
        }
    };

    struct DetVelWriter
    {
        static constexpr const char* ecs_name = "DetVelWriter";
        using Writes = ecs::Writes<DetVel>;
        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity, DetVel& v)
                {
                    v.x += 2.f;
                });
        }
    };

    struct DetPosConflictA
    {
        static constexpr const char* ecs_name = "DetPosConflictA";
        using Writes = ecs::Writes<DetPos>;
        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity, DetPos& p)
                {
                    p.y += 1.f;
                });
        }
    };

    struct DetPosConflictB
    {
        static constexpr const char* ecs_name = "DetPosConflictB";
        using Writes = ecs::Writes<DetPos>;
        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity, DetPos& p)
                {
                    p.y *= 2.f;
                });
        }
    };

    std::uint64_t run_hash_world(std::uint32_t thread_count)
    {
        ecs::WorldConfig cfg{};
        cfg.thread_count = thread_count;
        ecs::World w{cfg};
        static_cast<void>(w.register_component<DetPos>());
        static_cast<void>(w.register_component<DetVel>());
        static_cast<void>(w.register_system<DetPosWriter>());
        static_cast<void>(w.register_system<DetVelWriter>());
        static_cast<void>(w.register_system<DetPosConflictA>());
        static_cast<void>(w.register_system<DetPosConflictB>());
        static_cast<void>(w.build());

        for (int i = 0; i < 64; ++i)
        {
            const ecs::Entity e = w.create();
            static_cast<void>(w.add<DetPos>(e, {static_cast<float>(i), 1.f, 0.f}));
            static_cast<void>(w.add<DetVel>(e, {static_cast<float>(i), 0.f, 1.f}));
        }

        static_cast<void>(w.update(0.016f));
        static_cast<void>(w.update(0.016f));
        return w.state_hash();
    }

    struct DetKillSys
    {
        static constexpr const char* ecs_name = "DetKillSys";
        using Writes = ecs::Writes<DetAlpha>;
        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity e, DetAlpha&)
                {
                    static_cast<void>(ctx.destroy(e));
                });
        }
    };
} // namespace

TEST(Deps, CycleMessageStableAcrossRebuilds)
{
    ecs::World w;
    ASSERT_EQ(w.register_system<CycleX>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<CycleY>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::CycleDetected);
    ASSERT_NE(w.last_error(), nullptr);
    const std::string first{w.last_error()};
    EXPECT_STREQ(first.c_str(), "A -> B -> A");

    for (int i = 0; i < 3; ++i)
    {
        EXPECT_EQ(w.build(), ecs::EStatus::CycleDetected);
        ASSERT_NE(w.last_error(), nullptr);
        EXPECT_EQ(std::string(w.last_error()), first);
        EXPECT_STREQ(w.last_error(), "A -> B -> A");
    }
}

TEST(Parallel, HashIndependentOfThreadCount)
{
    const std::uint64_t h1 = run_hash_world(1);
    const std::uint64_t h2 = run_hash_world(2);
    const std::uint64_t h8 = run_hash_world(8);
    EXPECT_EQ(h1, h2);
    EXPECT_EQ(h1, h8);
    EXPECT_EQ(run_hash_world(1), h1);
}

TEST(OneFrame, ManyEntitiesStrippedDeterministic)
{
    auto run = [](std::uint32_t threads)
    {
        ecs::WorldConfig cfg{};
        cfg.thread_count = threads;
        ecs::World w{cfg};
        static_cast<void>(w.register_component<DetHit>());
        static_cast<void>(w.register_component<DetPos>());
        static_cast<void>(w.build());
        std::vector<ecs::Entity> ents;
        ents.reserve(256);

        for (int i = 0; i < 256; ++i)
        {
            const ecs::Entity e = w.create();
            static_cast<void>(w.add<DetPos>(e, {static_cast<float>(i), 0.f, 0.f}));
            static_cast<void>(w.add<DetHit>(e, {i}));
            ents.push_back(e);
        }

        static_cast<void>(w.update(0.016f));

        for (const ecs::Entity e : ents)
        {
            EXPECT_TRUE(w.alive(e));
            EXPECT_TRUE(w.has<DetPos>(e));
            EXPECT_FALSE(w.has<DetHit>(e));
        }

        EXPECT_EQ(w.query<DetHit>().count(), 0u);
        return w.state_hash();
    };

    const std::uint64_t h1 = run(1);
    const std::uint64_t h8 = run(8);
    EXPECT_EQ(h1, h8);
    EXPECT_EQ(run(1), h1);
    EXPECT_EQ(run(2), h1);
}

TEST(Observers, DestroyOrderMatchesTypeIdThenEntityIndex)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<DetAlpha>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<DetZulu>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<DetKillSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);

    const auto id_a = w.component_id<DetAlpha>();
    const auto id_z = w.component_id<DetZulu>();
    ASSERT_TRUE(id_a.has_value());
    ASSERT_TRUE(id_z.has_value());
    ASSERT_LT(id_a.value(), id_z.value());

    std::vector<ecs::Entity> ents;

    for (int i = 0; i < 4; ++i)
    {
        const ecs::Entity e = w.create();
        ASSERT_EQ(w.add<DetZulu>(e, {i + 10}), ecs::EStatus::Ok);
        ASSERT_EQ(w.add<DetAlpha>(e, {i}), ecs::EStatus::Ok);
        ents.push_back(e);
    }

    std::vector<std::pair<ecs::ComponentTypeId, ecs::EntityIndex>> order;
    ASSERT_EQ(w.observer<ecs::OnRemoved<DetAlpha>>(
                   [&](ecs::Entity e, const DetAlpha&)
                   {
                       order.push_back({id_a.value(), e.index});
                   })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(w.observer<ecs::OnRemoved<DetZulu>>(
                   [&](ecs::Entity e, const DetZulu&)
                   {
                       order.push_back({id_z.value(), e.index});
                   })
                  .status(),
              ecs::EStatus::Ok);

    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    ASSERT_EQ(order.size(), 8u);

    std::vector<std::pair<ecs::ComponentTypeId, ecs::EntityIndex>> expected;
    expected.reserve(8);

    for (const ecs::Entity e : ents)
    {
        expected.push_back({id_a.value(), e.index});
    }

    for (const ecs::Entity e : ents)
    {
        expected.push_back({id_z.value(), e.index});
    }

    EXPECT_EQ(order, expected);

    for (const ecs::Entity e : ents)
    {
        EXPECT_FALSE(w.alive(e));
    }
}
