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

struct CrossRejectResult
{
    ecs::EStatus update = ecs::EStatus::Internal;
    std::string error;
    int visits = -1;
    bool get_null = false;
    bool create_null = false;
    ecs::EStatus add_status = ecs::EStatus::Internal;
    ecs::EStatus remove_status = ecs::EStatus::Internal;
    ecs::EStatus destroy_status = ecs::EStatus::Internal;
    ecs::EStatus singleton_status = ecs::EStatus::Internal;
    float foreign_x = 0.f;
    float own_x = 0.f;
    ecs::FrameIndex frame = 1;
    bool foreign_alive = false;
    bool has_velocity = true;
    float clock = 0.f;
    std::uint64_t foreign_hash = 0;
    std::uint64_t hash_before = 0;
    ecs::EntityIndex living = 0;
    ecs::EntityIndex living_before = 0;
    int seen_after = 0;
    float written_x = 0.f;
};

CrossRejectResult run_reject(std::uint32_t threads)
{
    ecs::WorldConfig cfg{};
    cfg.thread_count = threads;
    ecs::World a{cfg};
    ecs::World b{cfg};
    register_components(a);
    register_components(b);
    EXPECT_EQ(a.register_system<CrossTouchA>(), ecs::EStatus::Ok);
    EXPECT_EQ(a.register_system<CrossEchoA>(), ecs::EStatus::Ok);
    EXPECT_EQ(a.build(), ecs::EStatus::Ok);
    EXPECT_EQ(b.build(), ecs::EStatus::Ok);

    const ecs::Entity own = a.create();
    EXPECT_EQ(a.add<CrossPos>(own, {0.f}), ecs::EStatus::Ok);
    EXPECT_EQ(a.add<CrossPad>(own, {1}), ecs::EStatus::Ok);
    const ecs::Entity foreign = b.create();
    EXPECT_EQ(b.add<CrossPos>(foreign, {7.f}), ecs::EStatus::Ok);
    EXPECT_EQ(b.set_singleton<CrossClock>({9.f}), ecs::EStatus::Ok);
    const std::uint64_t hash_before = b.state_hash();
    const ecs::EntityIndex living_before = b.living_count();

    Probe probe;
    probe.other = &b;
    probe.target = foreign;
    probe.write_own = true;
    CrossTouchA::probe = &probe;
    CrossEchoA::probe = &probe;

    CrossRejectResult out;
    out.update = a.update(0.016f);
    out.error = a.last_error() != nullptr ? a.last_error() : "";
    out.visits = probe.visits;
    out.get_null = probe.get_null;
    out.create_null = probe.create_null;
    out.add_status = probe.add_status;
    out.remove_status = probe.remove_status;
    out.destroy_status = probe.destroy_status;
    out.singleton_status = probe.singleton_status;
    out.frame = a.frame();
    out.foreign_alive = b.alive(foreign);
    out.has_velocity = b.has<CrossVel>(foreign);
    const CrossPos* foreign_pos = b.get<CrossPos>(foreign);
    out.foreign_x = foreign_pos != nullptr ? foreign_pos->x : 0.f;
    const CrossPos* own_pos = a.get<CrossPos>(own);
    out.own_x = own_pos != nullptr ? own_pos->x : 0.f;
    const CrossClock* clock = b.singleton<CrossClock>();
    out.clock = clock != nullptr ? clock->dt : 0.f;
    out.foreign_hash = b.state_hash();
    out.hash_before = hash_before;
    out.living = b.living_count();
    out.living_before = living_before;

    int seen = 0;
    b.query<CrossPos>().each(
        [&](ecs::Entity, CrossPos& position)
        {
            ++seen;
            position.x += 1.f;
        });
    out.seen_after = seen;
    const CrossPos* written = b.get<CrossPos>(foreign);
    out.written_x = written != nullptr ? written->x : 0.f;

    CrossTouchA::probe = nullptr;
    CrossEchoA::probe = nullptr;
    return out;
}

TEST(CrossWorld, EachAndMutationsRejectedForOneAndFourThreads)
{
    const CrossRejectResult one = run_reject(1);
    const CrossRejectResult four = run_reject(4);

    EXPECT_EQ(one.update, ecs::EStatus::AccessConflict);
    EXPECT_EQ(one.error, "CrossEchoA cross-world");
    EXPECT_EQ(one.visits, 0);
    EXPECT_TRUE(one.get_null);
    EXPECT_TRUE(one.create_null);
    EXPECT_EQ(one.add_status, ecs::EStatus::AccessConflict);
    EXPECT_EQ(one.remove_status, ecs::EStatus::AccessConflict);
    EXPECT_EQ(one.destroy_status, ecs::EStatus::AccessConflict);
    EXPECT_EQ(one.singleton_status, ecs::EStatus::AccessConflict);
    EXPECT_EQ(one.frame, 0u);
    EXPECT_TRUE(one.foreign_alive);
    EXPECT_FALSE(one.has_velocity);
    EXPECT_FLOAT_EQ(one.foreign_x, 7.f);
    EXPECT_FLOAT_EQ(one.clock, 9.f);
    EXPECT_FLOAT_EQ(one.own_x, 1.f);
    EXPECT_EQ(one.foreign_hash, one.hash_before);
    EXPECT_EQ(one.living, one.living_before);
    EXPECT_EQ(one.seen_after, 1);
    EXPECT_FLOAT_EQ(one.written_x, 8.f);

    EXPECT_EQ(four.update, one.update);
    EXPECT_EQ(four.error, one.error);
    EXPECT_EQ(four.visits, one.visits);
    EXPECT_EQ(four.get_null, one.get_null);
    EXPECT_EQ(four.create_null, one.create_null);
    EXPECT_EQ(four.add_status, one.add_status);
    EXPECT_EQ(four.remove_status, one.remove_status);
    EXPECT_EQ(four.destroy_status, one.destroy_status);
    EXPECT_EQ(four.singleton_status, one.singleton_status);
    EXPECT_EQ(four.frame, one.frame);
    EXPECT_EQ(four.foreign_alive, one.foreign_alive);
    EXPECT_EQ(four.has_velocity, one.has_velocity);
    EXPECT_FLOAT_EQ(four.foreign_x, one.foreign_x);
    EXPECT_FLOAT_EQ(four.clock, one.clock);
    EXPECT_FLOAT_EQ(four.own_x, one.own_x);
    EXPECT_EQ(four.foreign_hash, four.hash_before);
    EXPECT_EQ(four.living, four.living_before);
    EXPECT_EQ(four.seen_after, one.seen_after);
    EXPECT_FLOAT_EQ(four.written_x, one.written_x);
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
