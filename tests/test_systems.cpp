#include <ecs/EPhase.hpp>
#include <ecs/Excludes.hpp>
#include <ecs/OnModified.hpp>
#include <ecs/Reads.hpp>
#include <ecs/SystemContext.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <string>
#include <vector>

struct Position
{
    float x, y, z;
};
ECS_COMPONENT(Position);
struct Disabled
{
    int v;
};
ECS_COMPONENT(Disabled);
struct Velocity
{
    float x, y, z;
};
ECS_COMPONENT(Velocity);

static std::vector<int> g_phase_log;

struct EarlySys
{
    static constexpr ecs::EPhase phase = ecs::EPhase::Early;
    static constexpr const char* ecs_name = "EarlySys";
    void update(ecs::SystemContext& ctx)
    {
        (void)ctx;
        g_phase_log.push_back(0);
    }
};

struct UpdateSys
{
    static constexpr ecs::EPhase phase = ecs::EPhase::Update;
    static constexpr const char* ecs_name = "UpdateSys";
    void update(ecs::SystemContext& ctx)
    {
        (void)ctx;
        g_phase_log.push_back(1);
    }
};

struct LateSys
{
    static constexpr ecs::EPhase phase = ecs::EPhase::Late;
    static constexpr const char* ecs_name = "LateSys";
    void update(ecs::SystemContext& ctx)
    {
        (void)ctx;
        g_phase_log.push_back(2);
    }
};

struct DefaultSys
{
    static constexpr const char* ecs_name = "DefaultSys";
    void update(ecs::SystemContext& ctx)
    {
        (void)ctx;
        g_phase_log.push_back(static_cast<int>(ecs::EPhase::Update));
    }
};

struct MoveSys
{
    static constexpr const char* ecs_name = "MoveSys";
    using Writes = ecs::Writes<Position>;
    void update(ecs::SystemContext& ctx)
    {
        ctx.each(
            [&](ecs::Entity, Position& p)
            {
                p.x += ctx.dt();
            });
    }
};

struct AlphaSys
{
    static constexpr const char* ecs_name = "AlphaSys";
    void update(ecs::SystemContext& ctx)
    {
        (void)ctx;
    }
};

struct ZebraSys
{
    static constexpr const char* ecs_name = "ZebraSys";
    void update(ecs::SystemContext& ctx)
    {
        (void)ctx;
    }
};

struct SpawnSys
{
    static constexpr const char* ecs_name = "SpawnSys";
    using Writes = ecs::Writes<Position>;
    inline static ecs::EntityIndex living_during_update = 0;
    inline static ecs::EntityIndex living_during_each = 0;
    inline static int each_visits = 0;
    inline static ecs::Entity spawned{};

    void update(ecs::SystemContext& ctx)
    {
        spawned = ctx.create();
        ASSERT_EQ(ctx.add<Position>(spawned, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
        living_during_update = ctx.world().living_count();
        each_visits = 0;
        ctx.each(
            [&](ecs::Entity, Position&)
            {
                ++each_visits;
                living_during_each = ctx.world().living_count();
            });
    }
};

TEST(Systems, PhaseOrderEarlyUpdateLate)
{
    g_phase_log.clear();
    ecs::World w;
    ASSERT_EQ(w.register_system<LateSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<EarlySys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<UpdateSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    ASSERT_EQ(g_phase_log.size(), 3u);
    EXPECT_EQ(g_phase_log[0], 0);
    EXPECT_EQ(g_phase_log[1], 1);
    EXPECT_EQ(g_phase_log[2], 2);
}

TEST(Systems, DefaultPhaseIsUpdate)
{
    g_phase_log.clear();
    ecs::World w;
    ASSERT_EQ(w.register_system<LateSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<DefaultSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<EarlySys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    ASSERT_EQ(g_phase_log.size(), 3u);
    EXPECT_EQ(g_phase_log[0], static_cast<int>(ecs::EPhase::Early));
    EXPECT_EQ(g_phase_log[1], static_cast<int>(ecs::EPhase::Update));
    EXPECT_EQ(g_phase_log[2], static_cast<int>(ecs::EPhase::Late));
}

TEST(Systems, ZeroSystemsUpdateOk)
{
    ecs::World w;
    EXPECT_EQ(w.living_count(), 0u);
    EXPECT_EQ(w.frame(), 0u);
    EXPECT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(w.frame(), 1u);
    EXPECT_EQ(w.living_count(), 0u);
}

TEST(Systems, EachWritesThroughContext)
{
    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<MoveSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    const auto e = w.create();
    ASSERT_EQ(w.add<Position>(e, {0.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(w.update(0.5f), ecs::EStatus::Ok);
    ASSERT_NE(w.get<Position>(e), nullptr);
    EXPECT_EQ(w.get<Position>(e)->x, 0.5f);
}

TEST(Systems, SystemIdsSortedByName)
{
    ecs::World w;
    ASSERT_EQ(w.register_system<ZebraSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<ZebraSys>(), ecs::EStatus::DuplicateRegistration);
    ASSERT_EQ(w.register_system<AlphaSys>(), ecs::EStatus::Ok);
    EXPECT_FALSE(w.system_id<AlphaSys>().has_value());
    EXPECT_FALSE(w.system_id<ZebraSys>().has_value());
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    ASSERT_TRUE(w.system_id<AlphaSys>().has_value());
    ASSERT_TRUE(w.system_id<ZebraSys>().has_value());
    EXPECT_EQ(w.system_id<AlphaSys>().value(), 0);
    EXPECT_EQ(w.system_id<ZebraSys>().value(), 1);
}

struct FilterSys
{
    static constexpr const char* ecs_name = "FilterSys";
    using Writes = ecs::Writes<Position>;
    using Excludes = ecs::Excludes<Disabled>;
    inline static int visits = 0;
    inline static ecs::Entity last{};

    void update(ecs::SystemContext& ctx)
    {
        visits = 0;
        last = {};
        ctx.each(
            [&](ecs::Entity e, Position&)
            {
                ++visits;
                last = e;
            });
    }
};

struct WorldQueryFilterSys
{
    static constexpr const char* ecs_name = "WorldQueryFilterSys";
    using Writes = ecs::Writes<Position>;
    using Excludes = ecs::Excludes<Disabled>;
    inline static int visits = 0;
    inline static std::size_t count = 0;
    inline static ecs::Entity last{};

    void update(ecs::SystemContext& ctx)
    {
        visits = 0;
        last = {};
        count = ctx.world().query<Position>().count();
        ctx.world().query<Position>().each(
            [&](ecs::Entity e, Position&)
            {
                ++visits;
                last = e;
            });
    }
};

struct WorldSpawnSys
{
    static constexpr const char* ecs_name = "WorldSpawnSys";
    inline static ecs::EntityIndex living_during = 0;
    inline static ecs::Entity spawned{};

    void update(ecs::SystemContext& ctx)
    {
        spawned = ctx.world().create();
        living_during = ctx.world().living_count();
    }
};

TEST(Systems, StructuralCreateDeferredUntilAfterSystem)
{
    SpawnSys::living_during_update = 0;
    SpawnSys::living_during_each = 0;
    SpawnSys::each_visits = 0;
    SpawnSys::spawned = {};

    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<SpawnSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    const auto existing = w.create();
    ASSERT_EQ(w.add<Position>(existing, {0.f, 0.f, 0.f}), ecs::EStatus::Ok);
    EXPECT_EQ(w.living_count(), 1u);

    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);

    EXPECT_EQ(SpawnSys::living_during_update, 1u);
    EXPECT_EQ(SpawnSys::living_during_each, 1u);
    EXPECT_EQ(SpawnSys::each_visits, 1);
    EXPECT_EQ(w.living_count(), 2u);
    EXPECT_TRUE(w.alive(SpawnSys::spawned));
    EXPECT_FALSE(SpawnSys::spawned.is_null());
    EXPECT_NE(SpawnSys::spawned, existing);
    ASSERT_NE(w.get<Position>(SpawnSys::spawned), nullptr);
    EXPECT_EQ(w.get<Position>(SpawnSys::spawned)->x, 1.f);
    EXPECT_EQ(w.get<Position>(SpawnSys::spawned)->y, 2.f);
    EXPECT_EQ(w.get<Position>(SpawnSys::spawned)->z, 3.f);
}

TEST(Systems, EachHonorsDeclaredExcludes)
{
    FilterSys::visits = 0;
    FilterSys::last = {};

    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Disabled>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<FilterSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);

    const auto kept = w.create();
    ASSERT_EQ(w.add<Position>(kept, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    const auto skipped = w.create();
    ASSERT_EQ(w.add<Position>(skipped, {2.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Disabled>(skipped, {1}), ecs::EStatus::Ok);

    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(FilterSys::visits, 1);
    EXPECT_EQ(FilterSys::last, kept);
}

TEST(Systems, WorldQueryHonorsDeclaredExcludes)
{
    WorldQueryFilterSys::visits = 0;
    WorldQueryFilterSys::count = 0;
    WorldQueryFilterSys::last = {};

    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Disabled>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<WorldQueryFilterSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);

    const auto kept = w.create();
    ASSERT_EQ(w.add<Position>(kept, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    const auto skipped = w.create();
    ASSERT_EQ(w.add<Position>(skipped, {2.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Disabled>(skipped, {1}), ecs::EStatus::Ok);

    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(WorldQueryFilterSys::count, 1u);
    EXPECT_EQ(WorldQueryFilterSys::visits, 1);
    EXPECT_EQ(WorldQueryFilterSys::last, kept);
}

TEST(Systems, WorldCreateDeferredDuringSystem)
{
    WorldSpawnSys::living_during = 0;
    WorldSpawnSys::spawned = {};

    ecs::World w;
    ASSERT_EQ(w.register_system<WorldSpawnSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    const auto existing = w.create();
    EXPECT_EQ(w.living_count(), 1u);

    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(WorldSpawnSys::living_during, 1u);
    EXPECT_EQ(w.living_count(), 2u);
    EXPECT_TRUE(w.alive(WorldSpawnSys::spawned));
    EXPECT_FALSE(WorldSpawnSys::spawned.is_null());
    EXPECT_NE(WorldSpawnSys::spawned, existing);
}

struct FullSpawnSys
{
    static constexpr const char* ecs_name = "FullSpawnSys";
    inline static ecs::Entity spawned{};

    void update(ecs::SystemContext& ctx)
    {
        spawned = ctx.create();
    }
};

TEST(Systems, CreateReturnsNullWhenWorldFull)
{
    FullSpawnSys::spawned = {};

    ecs::WorldConfig cfg{};
    cfg.max_entities = 4;
    ecs::World w{cfg};
    ASSERT_EQ(w.register_system<FullSpawnSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    ASSERT_FALSE(w.create().is_null());
    ASSERT_FALSE(w.create().is_null());
    ASSERT_FALSE(w.create().is_null());
    EXPECT_EQ(w.living_count(), 3u);

    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_TRUE(FullSpawnSys::spawned.is_null());
    EXPECT_FALSE(w.alive(FullSpawnSys::spawned));
    EXPECT_EQ(w.living_count(), 3u);
}

struct BufferCapSpawnSys
{
    static constexpr const char* ecs_name = "BufferCapSpawnSys";
    inline static ecs::Entity first{};
    inline static ecs::Entity second{};

    void update(ecs::SystemContext& ctx)
    {
        first = ctx.create();
        second = ctx.create();
    }
};

TEST(Systems, CreateCountsPendingInSameBuffer)
{
    BufferCapSpawnSys::first = {};
    BufferCapSpawnSys::second = {};

    ecs::WorldConfig cfg{};
    cfg.max_entities = 4;
    ecs::World w{cfg};
    ASSERT_EQ(w.register_system<BufferCapSpawnSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    ASSERT_FALSE(w.create().is_null());
    ASSERT_FALSE(w.create().is_null());
    EXPECT_EQ(w.living_count(), 2u);

    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FALSE(BufferCapSpawnSys::first.is_null());
    EXPECT_TRUE(w.alive(BufferCapSpawnSys::first));
    EXPECT_TRUE(BufferCapSpawnSys::second.is_null());
    EXPECT_FALSE(w.alive(BufferCapSpawnSys::second));
    EXPECT_EQ(w.living_count(), 3u);
}

struct AccessOkSys
{
    static constexpr const char* ecs_name = "AccessOkSys";
    using Reads = ecs::Reads<Velocity>;
    using Writes = ecs::Writes<Position>;
    using Excludes = ecs::Excludes<Disabled>;
    inline static int visits = 0;
    inline static float read_vx = -1.f;
    inline static bool got_mut = false;

    void update(ecs::SystemContext& ctx)
    {
        visits = 0;
        read_vx = -1.f;
        got_mut = false;
        ctx.each(
            [&](ecs::Entity e, Position& p, const Velocity& v)
            {
                ++visits;
                read_vx = v.x;
                p.x += v.x;
                Position* mutated = ctx.world().get_mut<Position>(e);

                if (mutated != nullptr)
                {
                    got_mut = true;
                    mutated->y += 1.f;
                }
            });
    }
};

struct AccessEachRejectSys
{
    static constexpr const char* ecs_name = "AccessEachRejectSys";
    using Writes = ecs::Writes<Position>;
    inline static int visits = 0;

    void update(ecs::SystemContext& ctx)
    {
        visits = 0;
        ctx.each(
            [&](ecs::Entity, Velocity& v)
            {
                ++visits;
                v.x = 99.f;
            });
    }
};

struct AccessGetMutRejectSys
{
    static constexpr const char* ecs_name = "AccessGetMutRejectSys";
    using Writes = ecs::Writes<Position>;
    inline static ecs::Entity target{};
    inline static bool non_null = false;

    void update(ecs::SystemContext& ctx)
    {
        Velocity* v = ctx.world().get_mut<Velocity>(target);
        non_null = v != nullptr;

        if (v != nullptr)
        {
            v->x = 77.f;
        }
    }
};

struct AccessReadRejectSys
{
    static constexpr const char* ecs_name = "AccessReadRejectSys";
    using Writes = ecs::Writes<Position>;
    inline static int visits = 0;

    void update(ecs::SystemContext& ctx)
    {
        visits = 0;
        ctx.each(
            [&](ecs::Entity, const Velocity&)
            {
                ++visits;
            });
    }
};

struct AccessQueryRejectSys
{
    static constexpr const char* ecs_name = "AccessQueryRejectSys";
    using Writes = ecs::Writes<Position>;
    inline static int visits = 0;

    void update(ecs::SystemContext& ctx)
    {
        visits = 0;
        ctx.world().query<Velocity>().each(
            [&](ecs::Entity, Velocity& v)
            {
                ++visits;
                v.x = 55.f;
            });
    }
};

struct AccessAddRejectSys
{
    static constexpr const char* ecs_name = "AccessAddRejectSys";
    using Writes = ecs::Writes<Position>;
    inline static ecs::Entity target{};
    inline static ecs::EStatus add_status = ecs::EStatus::Ok;

    void update(ecs::SystemContext& ctx)
    {
        add_status = ctx.add<Velocity>(target, {3.f, 0.f, 0.f});
    }
};

TEST(Systems, DeclaredAccessAllowsEachAndGetMut)
{
    AccessOkSys::visits = 0;
    AccessOkSys::read_vx = -1.f;
    AccessOkSys::got_mut = false;

    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Velocity>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Disabled>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<AccessOkSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);

    const auto kept = w.create();
    ASSERT_EQ(w.add<Position>(kept, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Velocity>(kept, {4.f, 0.f, 0.f}), ecs::EStatus::Ok);
    const auto skipped = w.create();
    ASSERT_EQ(w.add<Position>(skipped, {8.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Velocity>(skipped, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(w.add<Disabled>(skipped, {1}), ecs::EStatus::Ok);

    ASSERT_EQ(w.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(w.last_status(), ecs::EStatus::Ok);
    EXPECT_EQ(AccessOkSys::visits, 1);
    EXPECT_TRUE(AccessOkSys::got_mut);
    EXPECT_FLOAT_EQ(AccessOkSys::read_vx, 4.f);
    ASSERT_NE(w.get<Position>(kept), nullptr);
    EXPECT_FLOAT_EQ(w.get<Position>(kept)->x, 5.f);
    EXPECT_FLOAT_EQ(w.get<Position>(kept)->y, 3.f);
    ASSERT_NE(w.get<Position>(skipped), nullptr);
    EXPECT_FLOAT_EQ(w.get<Position>(skipped)->x, 8.f);
}

TEST(Systems, EachRejectsUndeclaredWrite)
{
    AccessEachRejectSys::visits = 0;
    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Velocity>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<AccessEachRejectSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    const auto e = w.create();
    ASSERT_EQ(w.add<Velocity>(e, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);

    EXPECT_EQ(w.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(w.last_status(), ecs::EStatus::AccessConflict);
    const std::string msg = w.last_error() != nullptr ? w.last_error() : "";
    EXPECT_NE(msg.find("AccessEachRejectSys"), std::string::npos);
    EXPECT_NE(msg.find("Velocity"), std::string::npos);
    EXPECT_NE(msg.find("write"), std::string::npos);
    EXPECT_EQ(AccessEachRejectSys::visits, 0);
    ASSERT_NE(w.get<Velocity>(e), nullptr);
    EXPECT_FLOAT_EQ(w.get<Velocity>(e)->x, 1.f);
}

TEST(Systems, GetMutRejectsUndeclaredWrite)
{
    AccessGetMutRejectSys::target = {};
    AccessGetMutRejectSys::non_null = true;
    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Velocity>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<AccessGetMutRejectSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    const auto e = w.create();
    ASSERT_EQ(w.add<Velocity>(e, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
    AccessGetMutRejectSys::target = e;

    EXPECT_EQ(w.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(w.last_status(), ecs::EStatus::AccessConflict);
    EXPECT_FALSE(AccessGetMutRejectSys::non_null);
    ASSERT_NE(w.get<Velocity>(e), nullptr);
    EXPECT_FLOAT_EQ(w.get<Velocity>(e)->x, 1.f);
    EXPECT_FLOAT_EQ(w.get<Velocity>(e)->y, 2.f);
    EXPECT_FLOAT_EQ(w.get<Velocity>(e)->z, 3.f);
}

TEST(Systems, EachRejectsUndeclaredRead)
{
    AccessReadRejectSys::visits = 0;
    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Velocity>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<AccessReadRejectSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    const auto e = w.create();
    ASSERT_EQ(w.add<Velocity>(e, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);

    EXPECT_EQ(w.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(w.last_status(), ecs::EStatus::AccessConflict);
    const std::string msg = w.last_error() != nullptr ? w.last_error() : "";
    EXPECT_NE(msg.find("read"), std::string::npos);
    EXPECT_NE(msg.find("Velocity"), std::string::npos);
    EXPECT_EQ(AccessReadRejectSys::visits, 0);
    ASSERT_NE(w.get<Velocity>(e), nullptr);
    EXPECT_FLOAT_EQ(w.get<Velocity>(e)->x, 1.f);
}

TEST(Systems, WorldQueryRejectsUndeclaredWrite)
{
    AccessQueryRejectSys::visits = 0;
    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Velocity>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<AccessQueryRejectSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    const auto e = w.create();
    ASSERT_EQ(w.add<Velocity>(e, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);

    EXPECT_EQ(w.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(w.last_status(), ecs::EStatus::AccessConflict);
    EXPECT_EQ(AccessQueryRejectSys::visits, 0);
    ASSERT_NE(w.get<Velocity>(e), nullptr);
    EXPECT_FLOAT_EQ(w.get<Velocity>(e)->x, 1.f);
}

TEST(Systems, AddRejectsUndeclaredWrite)
{
    AccessAddRejectSys::target = {};
    AccessAddRejectSys::add_status = ecs::EStatus::Ok;
    ecs::World w;
    ASSERT_EQ(w.register_component<Position>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_component<Velocity>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.register_system<AccessAddRejectSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(w.build(), ecs::EStatus::Ok);
    const auto e = w.create();
    AccessAddRejectSys::target = e;

    EXPECT_EQ(w.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(w.last_status(), ecs::EStatus::AccessConflict);
    EXPECT_EQ(AccessAddRejectSys::add_status, ecs::EStatus::AccessConflict);
    EXPECT_FALSE(w.has<Velocity>(e));
}

struct CrossWorldPartner
{
    static constexpr const char* ecs_name = "CrossWorldPartner";
    using Writes = ecs::Writes<Velocity>;

    void update(ecs::SystemContext& ctx)
    {
        ctx.each(
            [](ecs::Entity, Velocity& velocity)
            {
                velocity.x += 1.f;
            });
    }
};

struct CrossWorldSys
{
    static constexpr const char* ecs_name = "CrossWorldSys";
    using Writes = ecs::Writes<Position>;
    using Excludes = ecs::Excludes<Disabled>;
    inline static ecs::World* other = nullptr;
    inline static ecs::Entity other_kept{};
    inline static int other_visits = 0;
    inline static ecs::EStatus remove_status = ecs::EStatus::Ok;
    inline static bool get_mut_null = false;
    inline static bool read_ok = false;
    inline static std::size_t read_count = 0;

    void update(ecs::SystemContext& ctx)
    {
        other_visits = 0;
        read_count = other->query<const Position>().count();
        const Position* read = other->get<Position>(other_kept);
        read_ok = read != nullptr && read->x == 2.f;
        other->query<const Position>().each(
            [&](ecs::Entity, const Position&)
            {
                ++other_visits;
            });
        get_mut_null = other->get_mut<Position>(other_kept) == nullptr;
        remove_status = other->remove<Position>(other_kept);
        ctx.each(
            [&](ecs::Entity, Position& p)
            {
                p.x += 1.f;
            });
    }
};

TEST(Systems, ThreadStateIsBoundToWorld)
{
    auto run = [](std::uint32_t threads)
    {
        CrossWorldSys::other = nullptr;
        CrossWorldSys::other_kept = {};
        CrossWorldSys::other_visits = 0;
        CrossWorldSys::remove_status = ecs::EStatus::Ok;
        CrossWorldSys::get_mut_null = false;
        CrossWorldSys::read_ok = false;
        CrossWorldSys::read_count = 0;

        ecs::WorldConfig cfg{};
        cfg.thread_count = threads;
        ecs::World a{cfg};
        ecs::World b;
        EXPECT_EQ(a.register_component<Position>(), ecs::EStatus::Ok);
        EXPECT_EQ(a.register_component<Velocity>(), ecs::EStatus::Ok);
        EXPECT_EQ(a.register_component<Disabled>(), ecs::EStatus::Ok);
        EXPECT_EQ(b.register_component<Position>(), ecs::EStatus::Ok);
        EXPECT_EQ(b.register_component<Disabled>(), ecs::EStatus::Ok);
        EXPECT_EQ(a.register_system<CrossWorldPartner>(), ecs::EStatus::Ok);
        EXPECT_EQ(a.register_system<CrossWorldSys>(), ecs::EStatus::Ok);
        EXPECT_EQ(a.build(), ecs::EStatus::Ok);
        EXPECT_EQ(b.build(), ecs::EStatus::Ok);

        const auto self = a.create();
        EXPECT_EQ(a.add<Position>(self, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
        EXPECT_EQ(a.add<Velocity>(self, {0.f, 0.f, 0.f}), ecs::EStatus::Ok);
        const auto kept = b.create();
        EXPECT_EQ(b.add<Position>(kept, {2.f, 0.f, 0.f}), ecs::EStatus::Ok);
        const auto disabled = b.create();
        EXPECT_EQ(b.add<Position>(disabled, {3.f, 0.f, 0.f}), ecs::EStatus::Ok);
        EXPECT_EQ(b.add<Disabled>(disabled, {1}), ecs::EStatus::Ok);

        int b_mods = 0;
        EXPECT_EQ(b.observer<ecs::OnModified<Position>>(
                       [&](ecs::Entity, const Position&)
                       {
                           ++b_mods;
                       })
                      .status(),
                  ecs::EStatus::Ok);
        int a_foreign = 0;
        EXPECT_EQ(a.observer<ecs::OnModified<Position>>(
                       [&](ecs::Entity e, const Position&)
                       {
                           if (e != self)
                           {
                               ++a_foreign;
                           }
                       })
                      .status(),
                  ecs::EStatus::Ok);

        CrossWorldSys::other = &b;
        CrossWorldSys::other_kept = kept;
        const ecs::EStatus update = a.update(0.016f);
        const std::string error = a.last_error() != nullptr ? a.last_error() : "";
        EXPECT_EQ(update, ecs::EStatus::AccessConflict);
        EXPECT_EQ(a.last_status(), ecs::EStatus::AccessConflict);
        EXPECT_EQ(error, "CrossWorldSys cross-world");
        EXPECT_EQ(a.frame(), 0u);
        EXPECT_EQ(CrossWorldSys::other_visits, 0);
        EXPECT_TRUE(CrossWorldSys::get_mut_null);
        EXPECT_EQ(CrossWorldSys::remove_status, ecs::EStatus::AccessConflict);
        EXPECT_TRUE(CrossWorldSys::read_ok);
        EXPECT_EQ(CrossWorldSys::read_count, 2u);
        EXPECT_TRUE(b.has<Position>(kept));
        EXPECT_NE(b.get<Position>(kept), nullptr);
        EXPECT_FLOAT_EQ(b.get<Position>(kept)->x, 2.f);
        EXPECT_NE(b.get<Position>(disabled), nullptr);
        EXPECT_FLOAT_EQ(b.get<Position>(disabled)->x, 3.f);
        EXPECT_NE(a.get<Position>(self), nullptr);
        EXPECT_FLOAT_EQ(a.get<Position>(self)->x, 2.f);
        EXPECT_NE(a.get<Velocity>(self), nullptr);
        EXPECT_FLOAT_EQ(a.get<Velocity>(self)->x, 1.f);
        EXPECT_EQ(a_foreign, 0);
        EXPECT_EQ(b_mods, 0);
        EXPECT_EQ(b.state_hash(),
                  [&]()
                  {
                      ecs::World quiet;
                      quiet.register_component<Position>();
                      quiet.register_component<Disabled>();
                      quiet.build();
                      const auto k = quiet.create();
                      quiet.add<Position>(k, {2.f, 0.f, 0.f});
                      const auto d = quiet.create();
                      quiet.add<Position>(d, {3.f, 0.f, 0.f});
                      quiet.add<Disabled>(d, {1});
                      return quiet.state_hash();
                  }());
        return error;
    };

    const std::string one = run(1);
    const std::string four = run(4);
    EXPECT_EQ(one, four);
}
