#include <ecs/EPhase.hpp>
#include <ecs/Excludes.hpp>
#include <ecs/SystemContext.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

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
