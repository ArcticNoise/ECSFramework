#include <ecs/SystemContext.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <thread>
#include <vector>

struct CrossPos
{
    float x;
};
ECS_COMPONENT(CrossPos);

struct CrossVel
{
    float x;
};
ECS_COMPONENT(CrossVel);

struct CrossPad
{
    int v;
};
ECS_COMPONENT(CrossPad);

struct CrossClock
{
    float dt;
};
ECS_COMPONENT_SINGLETON(CrossClock);

namespace
{
    struct Probe
    {
        ecs::World* other = nullptr;
        ecs::Entity target{};
        int visits = 0;
        bool get_null = false;
        bool create_null = false;
        ecs::EStatus add_status = ecs::EStatus::Ok;
        ecs::EStatus remove_status = ecs::EStatus::Ok;
        ecs::EStatus destroy_status = ecs::EStatus::Ok;
        ecs::EStatus singleton_status = ecs::EStatus::Ok;
        bool write_own = false;
    };

    void touch_other(ecs::SystemContext& ctx, Probe& probe)
    {
        if (probe.other != nullptr)
        {
            probe.other->query<CrossPos>().each(
                [&](ecs::Entity, CrossPos&)
                {
                    ++probe.visits;
                });
            probe.get_null = probe.other->get_mut<CrossPos>(probe.target) == nullptr;
            probe.add_status = probe.other->add<CrossVel>(probe.target, {1.f});
            probe.remove_status = probe.other->remove<CrossVel>(probe.target);
            probe.destroy_status = probe.other->destroy(probe.target);
            probe.singleton_status = probe.other->set_singleton<CrossClock>({1.f});
            probe.create_null = probe.other->create().is_null();
        }

        if (probe.write_own)
        {
            ctx.each(
                [](ecs::Entity, CrossPos& position)
                {
                    position.x += 1.f;
                });
        }
    }

    struct CrossTouchA
    {
        static constexpr const char* ecs_name = "CrossTouchA";
        using Writes = ecs::Writes<CrossPos>;
        static Probe* probe;
        void update(ecs::SystemContext& ctx)
        {
            if (probe != nullptr)
            {
                touch_other(ctx, *probe);
            }
        }
    };

    struct CrossEchoA
    {
        static constexpr const char* ecs_name = "CrossEchoA";
        using Writes = ecs::Writes<CrossPad>;
        static Probe* probe;
        void update(ecs::SystemContext&)
        {
            if (probe != nullptr && probe->other != nullptr)
            {
                probe->other->query<CrossPos>().each(
                    [](ecs::Entity, CrossPos&)
                    {
                    });
            }
        }
    };

    struct CrossTouchB
    {
        static constexpr const char* ecs_name = "CrossTouchB";
        using Writes = ecs::Writes<CrossPos>;
        static Probe* probe;
        void update(ecs::SystemContext& ctx)
        {
            if (probe != nullptr)
            {
                touch_other(ctx, *probe);
            }
        }
    };

    struct CrossEchoB
    {
        static constexpr const char* ecs_name = "CrossEchoB";
        using Writes = ecs::Writes<CrossPad>;
        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [](ecs::Entity, CrossPad&)
                {
                });
        }
    };

    Probe* CrossTouchA::probe = nullptr;
    Probe* CrossEchoA::probe = nullptr;
    Probe* CrossTouchB::probe = nullptr;

    void register_components(ecs::World& world)
    {
        EXPECT_EQ(world.register_component<CrossPos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<CrossVel>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<CrossPad>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<CrossClock>(), ecs::EStatus::Ok);
    }

    ecs::WorldConfig threaded_config()
    {
        ecs::WorldConfig cfg{};
        cfg.thread_count = 4;
        return cfg;
    }
} // namespace

TEST(CrossWorld, ParallelWorkerRejectsEachAndMutations)
{
    ecs::World a{threaded_config()};
    ecs::World b{threaded_config()};
    register_components(a);
    register_components(b);
    ASSERT_EQ(a.register_system<CrossTouchA>(), ecs::EStatus::Ok);
    ASSERT_EQ(a.register_system<CrossEchoA>(), ecs::EStatus::Ok);
    ASSERT_EQ(a.build(), ecs::EStatus::Ok);
    ASSERT_EQ(b.build(), ecs::EStatus::Ok);

    const ecs::Entity own = a.create();
    ASSERT_EQ(a.add<CrossPos>(own, {0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(a.add<CrossPad>(own, {1}), ecs::EStatus::Ok);
    const ecs::Entity foreign = b.create();
    ASSERT_EQ(b.add<CrossPos>(foreign, {7.f}), ecs::EStatus::Ok);
    ASSERT_EQ(b.set_singleton<CrossClock>({9.f}), ecs::EStatus::Ok);
    const std::uint64_t hash_before = b.state_hash();
    const ecs::EntityIndex living_before = b.living_count();

    Probe probe;
    probe.other = &b;
    probe.target = foreign;
    probe.write_own = true;
    CrossTouchA::probe = &probe;
    CrossEchoA::probe = &probe;

    EXPECT_EQ(a.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_STREQ(a.last_error(), "CrossEchoA cross-world");
    EXPECT_EQ(a.frame(), 0u);
    EXPECT_EQ(probe.visits, 0);
    EXPECT_TRUE(probe.get_null);
    EXPECT_TRUE(probe.create_null);
    EXPECT_EQ(probe.add_status, ecs::EStatus::AccessConflict);
    EXPECT_EQ(probe.remove_status, ecs::EStatus::AccessConflict);
    EXPECT_EQ(probe.destroy_status, ecs::EStatus::AccessConflict);
    EXPECT_EQ(probe.singleton_status, ecs::EStatus::AccessConflict);
    EXPECT_EQ(b.state_hash(), hash_before);
    EXPECT_EQ(b.living_count(), living_before);
    EXPECT_TRUE(b.alive(foreign));
    ASSERT_NE(b.get<CrossPos>(foreign), nullptr);
    EXPECT_FLOAT_EQ(b.get<CrossPos>(foreign)->x, 7.f);
    EXPECT_FALSE(b.has<CrossVel>(foreign));
    ASSERT_NE(b.singleton<CrossClock>(), nullptr);
    EXPECT_FLOAT_EQ(b.singleton<CrossClock>()->dt, 9.f);
    ASSERT_NE(a.get<CrossPos>(own), nullptr);
    EXPECT_FLOAT_EQ(a.get<CrossPos>(own)->x, 1.f);

    int seen = 0;
    b.query<CrossPos>().each(
        [&](ecs::Entity, CrossPos& position)
        {
            ++seen;
            position.x += 1.f;
        });
    EXPECT_EQ(seen, 1);
    EXPECT_FLOAT_EQ(b.get<CrossPos>(foreign)->x, 8.f);

    CrossTouchA::probe = nullptr;
    CrossEchoA::probe = nullptr;
}

TEST(CrossWorld, UpdateThreadAppliesOnTheOtherWorld)
{
    ecs::WorldConfig cfg{};
    cfg.thread_count = 1;
    ecs::World a{cfg};
    ecs::World b{cfg};
    register_components(a);
    register_components(b);
    ASSERT_EQ(a.register_system<CrossTouchA>(), ecs::EStatus::Ok);
    ASSERT_EQ(a.build(), ecs::EStatus::Ok);
    ASSERT_EQ(b.build(), ecs::EStatus::Ok);
    const ecs::Entity foreign = b.create();
    ASSERT_EQ(b.add<CrossPos>(foreign, {3.f}), ecs::EStatus::Ok);
    ASSERT_FALSE(a.create().is_null());

    Probe probe;
    probe.other = &b;
    probe.target = foreign;
    probe.write_own = false;
    CrossTouchA::probe = &probe;
    CrossEchoA::probe = nullptr;

    EXPECT_EQ(a.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(probe.visits, 1);
    EXPECT_FALSE(probe.get_null);
    EXPECT_EQ(probe.remove_status, ecs::EStatus::Ok);
    EXPECT_FALSE(b.has<CrossPos>(foreign));
    CrossTouchA::probe = nullptr;
}

TEST(CrossWorld, ConcurrentUpdatesDoNotShareState)
{
    ecs::World a{threaded_config()};
    ecs::World b{threaded_config()};
    register_components(a);
    register_components(b);
    ASSERT_EQ(a.register_system<CrossTouchA>(), ecs::EStatus::Ok);
    ASSERT_EQ(a.register_system<CrossEchoA>(), ecs::EStatus::Ok);
    ASSERT_EQ(b.register_system<CrossTouchB>(), ecs::EStatus::Ok);
    ASSERT_EQ(b.register_system<CrossEchoB>(), ecs::EStatus::Ok);
    ASSERT_EQ(a.build(), ecs::EStatus::Ok);
    ASSERT_EQ(b.build(), ecs::EStatus::Ok);

    const ecs::Entity ea = a.create();
    const ecs::Entity eb = b.create();
    ASSERT_EQ(a.add<CrossPos>(ea, {1.f}), ecs::EStatus::Ok);
    ASSERT_EQ(a.add<CrossPad>(ea, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(b.add<CrossPos>(eb, {2.f}), ecs::EStatus::Ok);
    ASSERT_EQ(b.add<CrossPad>(eb, {1}), ecs::EStatus::Ok);
    const std::uint64_t hash_a = a.state_hash();
    const std::uint64_t hash_b = b.state_hash();

    Probe probe_a;
    probe_a.other = &b;
    probe_a.target = eb;
    Probe probe_b;
    probe_b.other = &a;
    probe_b.target = ea;
    CrossTouchA::probe = &probe_a;
    CrossEchoA::probe = &probe_a;
    CrossTouchB::probe = &probe_b;

    ecs::EStatus status_a = ecs::EStatus::Ok;
    ecs::EStatus status_b = ecs::EStatus::Ok;
    std::thread thread_a(
        [&]()
        {
            status_a = a.update(0.016f);
        });
    std::thread thread_b(
        [&]()
        {
            status_b = b.update(0.016f);
        });
    thread_a.join();
    thread_b.join();

    EXPECT_EQ(status_a, ecs::EStatus::AccessConflict);
    EXPECT_EQ(status_b, ecs::EStatus::AccessConflict);
    EXPECT_EQ(probe_a.visits, 0);
    EXPECT_EQ(probe_b.visits, 0);
    EXPECT_EQ(a.state_hash(), hash_a);
    EXPECT_EQ(b.state_hash(), hash_b);
    EXPECT_TRUE(a.alive(ea));
    EXPECT_TRUE(b.alive(eb));

    CrossTouchA::probe = nullptr;
    CrossEchoA::probe = nullptr;
    CrossTouchB::probe = nullptr;
}
