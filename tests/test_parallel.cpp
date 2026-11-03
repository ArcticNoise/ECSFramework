#include <ecs/EPhase.hpp>
#include <ecs/Reads.hpp>
#include <ecs/SystemContext.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

struct ParPosition
{
    float x, y, z;
};
ECS_COMPONENT(ParPosition);

struct ParVelocity
{
    float x, y, z;
};
ECS_COMPONENT(ParVelocity);

namespace
{
    struct PosWriter
    {
        static constexpr const char* ecs_name = "PosWriter";
        using Writes = ecs::Writes<ParPosition>;
        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity, ParPosition& p)
                {
                    p.x += 1.f;
                });
        }
    };

    struct VelWriter
    {
        static constexpr const char* ecs_name = "VelWriter";
        using Writes = ecs::Writes<ParVelocity>;
        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity, ParVelocity& v)
                {
                    v.x += 2.f;
                });
        }
    };

    std::uint64_t run_independent(const ecs::WorldConfig& cfg)
    {
        ecs::World w(cfg);
        static_cast<void>(w.register_component<ParPosition>());
        static_cast<void>(w.register_component<ParVelocity>());
        static_cast<void>(w.register_system<PosWriter>());
        static_cast<void>(w.register_system<VelWriter>());
        static_cast<void>(w.build());

        for (int i = 0; i < 1000; ++i)
        {
            const ecs::Entity e = w.create();
            static_cast<void>(w.add<ParPosition>(e, {static_cast<float>(i), 0.f, 0.f}));
            static_cast<void>(w.add<ParVelocity>(e, {static_cast<float>(i), 1.f, 0.f}));
        }

        static_cast<void>(w.update(0.016f));
        return w.state_hash();
    }

    std::vector<int> g_writer_log;

    struct WriterA
    {
        static constexpr const char* ecs_name = "WriterA";
        using Writes = ecs::Writes<ParPosition>;
        void update(ecs::SystemContext& ctx)
        {
            g_writer_log.push_back(0);
            ctx.each(
                [&](ecs::Entity, ParPosition& p)
                {
                    p.x += 1.f;
                });
        }
    };

    struct WriterB
    {
        static constexpr const char* ecs_name = "WriterB";
        using Writes = ecs::Writes<ParPosition>;
        void update(ecs::SystemContext& ctx)
        {
            g_writer_log.push_back(1);
            ctx.each(
                [&](ecs::Entity, ParPosition& p)
                {
                    p.x *= 10.f;
                });
        }
    };
} // namespace

TEST(Parallel, IndependentSystemsSameHash1AndNThreads)
{
    ecs::WorldConfig c1{};
    c1.thread_count = 1;
    ecs::WorldConfig c8{};
    c8.thread_count = 8;
    const auto h1 = run_independent(c1);
    const auto h8 = run_independent(c8);
    EXPECT_EQ(h1, h8);
}

TEST(Parallel, RepeatedRunsIdentical)
{
    ecs::WorldConfig cfg{};
    cfg.thread_count = 4;
    const auto first = run_independent(cfg);

    for (int i = 0; i < 19; ++i)
    {
        EXPECT_EQ(run_independent(cfg), first);
    }
}

TEST(Parallel, ConflictingWritersSerializedBySystemId)
{
    g_writer_log.clear();
    ecs::WorldConfig cfg{};
    cfg.thread_count = 8;
    ecs::World w(cfg);
    ASSERT_EQ(w.register_component<ParPosition>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<WriterB>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<WriterA>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    ASSERT_TRUE(w.system_id<WriterA>().has_value());
    ASSERT_TRUE(w.system_id<WriterB>().has_value());
    EXPECT_LT(w.system_id<WriterA>().value(), w.system_id<WriterB>().value());

    const ecs::Entity e = w.create();
    ASSERT_EQ(w.add<ParPosition>(e, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);

    ASSERT_EQ(g_writer_log.size(), 2u);
    EXPECT_EQ(g_writer_log[0], 0);
    EXPECT_EQ(g_writer_log[1], 1);
    ASSERT_NE(w.get<ParPosition>(e), nullptr);
    EXPECT_FLOAT_EQ(w.get<ParPosition>(e)->x, 20.f);
}

TEST(Parallel, StrictUnspecifiedConflictFailsBuild)
{
    ecs::WorldConfig cfg{};
    cfg.strict_unspecified_conflicts = true;
    ecs::World w(cfg);
    ASSERT_EQ(w.register_component<ParPosition>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<WriterB>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<WriterA>(), ecs::EStatus::Ok);
    EXPECT_EQ(w.build(), ecs::EStatus::AccessConflict);
    ASSERT_NE(w.last_error(), nullptr);
    const std::string msg{w.last_error()};
    EXPECT_NE(msg.find("WriterA"), std::string::npos);
    EXPECT_NE(msg.find("WriterB"), std::string::npos);
    EXPECT_NE(msg.find("ParPosition"), std::string::npos);
}

struct SpawnPosSys
{
    static constexpr const char* ecs_name = "ASpawnPos";
    using Writes = ecs::Writes<ParPosition>;
    void update(ecs::SystemContext& ctx)
    {
        const ecs::Entity e = ctx.create();
        static_cast<void>(ctx.add<ParPosition>(e, {1.f, 0.f, 0.f}));
    }
};

struct SpawnVelSys
{
    static constexpr const char* ecs_name = "BSpawnVel";
    using Writes = ecs::Writes<ParVelocity>;
    void update(ecs::SystemContext& ctx)
    {
        const ecs::Entity e = ctx.create();
        static_cast<void>(ctx.add<ParVelocity>(e, {0.f, 2.f, 0.f}));
    }
};

struct WaveSpawnResult
{
    std::uint64_t hash = 0;
    ecs::EntityIndex pos_index = 0;
    ecs::EntityIndex vel_index = 0;
};

WaveSpawnResult run_wave_spawns(std::uint32_t thread_count)
{
    ecs::WorldConfig cfg{};
    cfg.thread_count = thread_count;
    ecs::World w(cfg);
    static_cast<void>(w.register_component<ParPosition>());
    static_cast<void>(w.register_component<ParVelocity>());
    static_cast<void>(w.register_system<SpawnVelSys>());
    static_cast<void>(w.register_system<SpawnPosSys>());
    static_cast<void>(w.build());
    static_cast<void>(w.update(0.016f));
    WaveSpawnResult out;
    out.hash = w.state_hash();
    w.query<ParPosition>().each(
        [&](ecs::Entity e, ParPosition&)
        {
            out.pos_index = e.index;
        });
    w.query<ParVelocity>().each(
        [&](ecs::Entity e, ParVelocity&)
        {
            out.vel_index = e.index;
        });
    return out;
}

TEST(Parallel, WaveCreatesStableEntityIds)
{
    const WaveSpawnResult r1 = run_wave_spawns(1);
    const WaveSpawnResult r8 = run_wave_spawns(8);
    EXPECT_EQ(r1.hash, r8.hash);
    EXPECT_EQ(r1.pos_index, r8.pos_index);
    EXPECT_EQ(r1.vel_index, r8.vel_index);
    EXPECT_LT(r1.pos_index, r1.vel_index);
    EXPECT_EQ(r1.pos_index, 1u);
    EXPECT_EQ(r1.vel_index, 2u);
}

struct RememberSpawnSys
{
    static constexpr const char* ecs_name = "RememberSpawnSys";
    using Writes = ecs::Writes<ParPosition>;
    inline static ecs::Entity spawned{};
    void update(ecs::SystemContext& ctx)
    {
        if (spawned.is_null())
        {
            spawned = ctx.create();
            static_cast<void>(ctx.add<ParPosition>(spawned, {3.f, 0.f, 0.f}));
        }
    }
};

TEST(Parallel, PendingCreateHandleSurvivesLaterUpdates)
{
    RememberSpawnSys::spawned = {};
    ecs::World w;
    ASSERT_EQ(w.register_component<ParPosition>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<RememberSpawnSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    const ecs::Entity handle = RememberSpawnSys::spawned;
    EXPECT_FALSE(handle.is_null());
    EXPECT_TRUE(w.alive(handle));
    ASSERT_NE(w.get<ParPosition>(handle), nullptr);
    EXPECT_FLOAT_EQ(w.get<ParPosition>(handle)->x, 3.f);
    EXPECT_EQ(w.living_count(), 1u);

    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_TRUE(w.alive(handle));
    EXPECT_TRUE(w.alive(RememberSpawnSys::spawned));
    ASSERT_NE(w.get<ParPosition>(handle), nullptr);
    EXPECT_FLOAT_EQ(w.get<ParPosition>(handle)->x, 3.f);
    EXPECT_EQ(w.living_count(), 1u);

    ASSERT_EQ(w.destroy(handle), ecs::EStatus::Ok);
    EXPECT_FALSE(w.alive(handle));
    EXPECT_EQ(w.living_count(), 0u);
}

TEST(StateHash, EmptyWorldStable)
{
    ecs::World a;
    ecs::World b;
    ASSERT_EQ(a.build(), ecs::EStatus::Ok);
    ASSERT_EQ(b.build(), ecs::EStatus::Ok);
    EXPECT_EQ(a.state_hash(), b.state_hash());
    EXPECT_EQ(a.state_hash(), a.state_hash());
}

TEST(StateHash, ComponentBytesChangeHash)
{
    ecs::World a;
    ecs::World b;
    ecs::World c;
    ASSERT_EQ(a.register_component<ParPosition>(), ecs::EStatus::Ok);
    ASSERT_EQ(b.register_component<ParPosition>(), ecs::EStatus::Ok);
    ASSERT_EQ(c.register_component<ParPosition>(), ecs::EStatus::Ok);
    ASSERT_EQ(a.build(), ecs::EStatus::Ok);
    ASSERT_EQ(b.build(), ecs::EStatus::Ok);
    ASSERT_EQ(c.build(), ecs::EStatus::Ok);

    const ecs::Entity ea = a.create();
    const ecs::Entity eb = b.create();
    const ecs::Entity ec = c.create();
    ASSERT_EQ(a.add<ParPosition>(ea, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
    ASSERT_EQ(b.add<ParPosition>(eb, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
    ASSERT_EQ(c.add<ParPosition>(ec, {1.f, 2.f, 4.f}), ecs::EStatus::Ok);

    EXPECT_EQ(a.state_hash(), b.state_hash());
    EXPECT_NE(a.state_hash(), c.state_hash());
}

struct ParClock
{
    float t;
};
ECS_COMPONENT_SINGLETON(ParClock);

struct ParP
{
    int v;
};
ECS_COMPONENT(ParP);

struct ParQ
{
    int v;
};
ECS_COMPONENT(ParQ);

namespace
{
    struct AQueryTimeP
    {
        static constexpr const char* ecs_name = "AQueryTimeP";
        using Reads = ecs::Reads<ParClock, ParP>;
        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.world().query<ParClock>().count());
        }
    };

    struct BQueryTimeQ
    {
        static constexpr const char* ecs_name = "BQueryTimeQ";
        using Reads = ecs::Reads<ParClock, ParQ>;
        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.world().query<ParClock>().count());
        }
    };

    struct ZLateAfterSingletonQuery
    {
        static constexpr const char* ecs_name = "ZLateAfterSingletonQuery";
        static constexpr ecs::EPhase phase = ecs::EPhase::Late;
        inline static int runs = 0;
        void update(ecs::SystemContext&)
        {
            ++runs;
        }
    };

    struct SingletonQueryResult
    {
        ecs::EStatus update = ecs::EStatus::Internal;
        ecs::EStatus status = ecs::EStatus::Internal;
        std::string error;
        int late_runs = -1;
        ecs::FrameIndex frame = 1;
    };

    SingletonQueryResult run_parallel_singleton_query(std::uint32_t threads)
    {
        ZLateAfterSingletonQuery::runs = 0;
        ecs::WorldConfig cfg{};
        cfg.thread_count = threads;
        ecs::World w(cfg);
        static_cast<void>(w.register_component<ParClock>());
        static_cast<void>(w.register_component<ParP>());
        static_cast<void>(w.register_component<ParQ>());
        static_cast<void>(w.register_system<BQueryTimeQ>());
        static_cast<void>(w.register_system<ZLateAfterSingletonQuery>());
        static_cast<void>(w.register_system<AQueryTimeP>());
        static_cast<void>(w.build());
        static_cast<void>(w.set_singleton<ParClock>({1.f}));
        const ecs::Entity p = w.create();
        const ecs::Entity q = w.create();
        static_cast<void>(w.add<ParP>(p, {1}));
        static_cast<void>(w.add<ParQ>(q, {2}));

        SingletonQueryResult out;
        out.update = w.update(0.016f);
        out.status = w.last_status();
        out.error = w.last_error() != nullptr ? w.last_error() : "";
        out.late_runs = ZLateAfterSingletonQuery::runs;
        out.frame = w.frame();
        return out;
    }
} // namespace

TEST(Parallel, SingletonQueryTermIsReportedWithoutSharedStatus)
{
    const SingletonQueryResult one = run_parallel_singleton_query(1);
    const SingletonQueryResult many = run_parallel_singleton_query(4);

    EXPECT_EQ(one.update, ecs::EStatus::IsSingleton);
    EXPECT_EQ(one.status, ecs::EStatus::IsSingleton);
    EXPECT_EQ(one.error, "AQueryTimeP IsSingleton");
    EXPECT_EQ(one.late_runs, 0);
    EXPECT_EQ(one.frame, 0u);

    EXPECT_EQ(many.update, one.update);
    EXPECT_EQ(many.status, one.status);
    EXPECT_EQ(many.error, one.error);
    EXPECT_EQ(many.late_runs, one.late_runs);
    EXPECT_EQ(many.frame, one.frame);
}

namespace
{
    struct ACrossWorldQuery
    {
        static constexpr const char* ecs_name = "ACrossWorldQuery";
        using Reads = ecs::Reads<ParP>;
        inline static ecs::World* other = nullptr;

        void update(ecs::SystemContext&)
        {
            static_cast<void>(other->query<ParClock>().count());
            static_cast<void>(other->query<const ParP>().count());
        }
    };

    struct BCrossWorldQuery
    {
        static constexpr const char* ecs_name = "BCrossWorldQuery";
        using Reads = ecs::Reads<ParQ>;
        inline static ecs::World* other = nullptr;

        void update(ecs::SystemContext&)
        {
            static_cast<void>(other->query<ParClock>().count());
            static_cast<void>(other->query<const ParP>().count());
        }
    };

    struct CrossWorldQueryResult
    {
        ecs::EStatus update = ecs::EStatus::Internal;
        ecs::EStatus status = ecs::EStatus::Internal;
        std::string error;
        ecs::EStatus other_status = ecs::EStatus::Internal;
        std::string other_error;
    };

    CrossWorldQueryResult run_cross_world_query(std::uint32_t threads)
    {
        ecs::World other;
        static_cast<void>(other.register_component<ParClock>());
        static_cast<void>(other.register_component<ParP>());
        static_cast<void>(other.build());
        static_cast<void>(other.set_singleton<ParClock>({1.f}));
        const ecs::Entity kept = other.create();
        static_cast<void>(other.add<ParP>(kept, {7}));
        static_cast<void>(other.query<ParClock>().count());

        ACrossWorldQuery::other = &other;
        BCrossWorldQuery::other = &other;

        ecs::WorldConfig cfg{};
        cfg.thread_count = threads;
        ecs::World home(cfg);
        static_cast<void>(home.register_component<ParP>());
        static_cast<void>(home.register_component<ParQ>());
        static_cast<void>(home.register_system<BCrossWorldQuery>());
        static_cast<void>(home.register_system<ACrossWorldQuery>());
        static_cast<void>(home.build());
        const ecs::Entity p = home.create();
        const ecs::Entity q = home.create();
        static_cast<void>(home.add<ParP>(p, {1}));
        static_cast<void>(home.add<ParQ>(q, {2}));

        CrossWorldQueryResult out;
        out.update = home.update(0.016f);
        out.status = home.last_status();
        out.error = home.last_error() != nullptr ? home.last_error() : "";
        out.other_status = other.last_status();
        out.other_error = other.last_error() != nullptr ? other.last_error() : "";
        return out;
    }
} // namespace

TEST(Parallel, CrossWorldQueryDoesNotWriteSharedStatus)
{
    const CrossWorldQueryResult one = run_cross_world_query(1);
    const CrossWorldQueryResult many = run_cross_world_query(4);

    EXPECT_EQ(one.update, ecs::EStatus::IsSingleton);
    EXPECT_EQ(one.status, ecs::EStatus::IsSingleton);
    EXPECT_EQ(one.error, "ACrossWorldQuery IsSingleton");
    EXPECT_EQ(one.other_status, ecs::EStatus::IsSingleton);
    EXPECT_EQ(one.other_error, "IsSingleton");

    EXPECT_EQ(many.update, one.update);
    EXPECT_EQ(many.status, one.status);
    EXPECT_EQ(many.error, one.error);
    EXPECT_EQ(many.other_status, one.other_status);
    EXPECT_EQ(many.other_error, one.other_error);
}
