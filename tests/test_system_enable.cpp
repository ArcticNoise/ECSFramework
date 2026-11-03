#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

struct EnPos
{
    float x;
};
ECS_COMPONENT(EnPos);

struct EnVel
{
    float y;
};
ECS_COMPONENT(EnVel);

struct EnTag
{
    int v;
};
ECS_COMPONENT(EnTag);

namespace
{
    struct WritePos
    {
        static constexpr const char* ecs_name = "WritePos";
        using Writes = ecs::Writes<EnPos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [](ecs::Entity, EnPos& position)
                {
                    position.x += 1.f;
                });
        }
    };

    struct WriteVel
    {
        static constexpr const char* ecs_name = "WriteVel";
        using Writes = ecs::Writes<EnVel>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [](ecs::Entity, EnVel& velocity)
                {
                    velocity.y += 1.f;
                });
        }
    };

    struct EnableB
    {
        static constexpr const char* ecs_name = "EnableB";
        using Writes = ecs::Writes<EnVel>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [](ecs::Entity, EnVel& velocity)
                {
                    velocity.y += 1.f;
                });
        }
    };

    struct EnableA
    {
        static constexpr const char* ecs_name = "EnableA";
        using Writes = ecs::Writes<EnPos>;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.world().set_system_enabled<EnableB>(false));
            ctx.each(
                [](ecs::Entity, EnPos& position)
                {
                    position.x += 1.f;
                });
        }
    };

    struct DepA
    {
        static constexpr const char* ecs_name = "DepA";
        using Writes = ecs::Writes<EnPos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [](ecs::Entity, EnPos& position)
                {
                    position.x = 5.f;
                });
        }
    };

    struct DepB
    {
        static constexpr const char* ecs_name = "DepB";
        using Reads = ecs::Reads<EnPos>;
        using Writes = ecs::Writes<EnTag>;
        using DependsOn = ecs::DependsOn<DepA>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, const EnPos& position)
                {
                    static_cast<void>(
                        ctx.world().add<EnTag>(entity, {static_cast<int>(position.x)}));
                });
        }
    };

    struct LateOn
    {
        static constexpr const char* ecs_name = "LateOn";
        static constexpr ecs::EPhase phase = ecs::EPhase::Late;
        using Writes = ecs::Writes<EnTag>;

        void update(ecs::SystemContext& ctx)
        {
            const ecs::Entity entity = ctx.create();
            static_cast<void>(ctx.add<EnTag>(entity, {7}));
        }
    };

    struct EarlyOff
    {
        static constexpr const char* ecs_name = "EarlyOff";
        static constexpr ecs::EPhase phase = ecs::EPhase::Early;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.world().set_system_enabled<LateOn>(false));
        }
    };

    std::uint64_t hash_disabled_vel(std::uint32_t threads)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        ecs::World world{config};
        world.register_component<EnPos>();
        world.register_component<EnVel>();
        world.register_system<WritePos>();
        world.register_system<WriteVel>();
        world.build();
        EXPECT_EQ(world.set_system_enabled<WriteVel>(false), ecs::EStatus::Ok);
        const ecs::Entity entity = world.create();
        world.add<EnPos>(entity, {0.f});
        world.add<EnVel>(entity, {0.f});
        EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        return world.state_hash();
    }

    std::uint64_t hash_same_wave(std::uint32_t threads)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        ecs::World world{config};
        world.register_component<EnPos>();
        world.register_component<EnVel>();
        world.register_system<EnableA>();
        world.register_system<EnableB>();
        world.build();
        const ecs::Entity entity = world.create();
        world.add<EnPos>(entity, {0.f});
        world.add<EnVel>(entity, {0.f});
        EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        return world.state_hash();
    }
} // namespace

struct Missing
{
    static constexpr const char* ecs_name = "Missing";
    void update(ecs::SystemContext&)
    {
    }
};

TEST(SystemEnable, UnknownTypeIsInvalid)
{
    ecs::World world;
    EXPECT_EQ(world.set_system_enabled<Missing>(false), ecs::EStatus::InvalidSystem);
    EXPECT_FALSE(world.system_enabled<Missing>());
}

TEST(SystemEnable, DisabledSystemDoesNotRunAndCanBeReenabled)
{
    ecs::World world;
    world.register_component<EnPos>();
    world.register_system<WritePos>();
    EXPECT_TRUE(world.system_enabled<WritePos>());
    EXPECT_EQ(world.set_system_enabled<WritePos>(false), ecs::EStatus::Ok);
    EXPECT_FALSE(world.system_enabled<WritePos>());
    world.build();
    const ecs::Result<ecs::SystemId> id = world.system_id<WritePos>();
    ASSERT_TRUE(id.has_value());
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<EnPos>(entity, {1.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.frame(), 1u);
    EXPECT_FLOAT_EQ(world.get<EnPos>(entity)->x, 1.f);
    EXPECT_EQ(world.system_id<WritePos>().value(), id.value());
    EXPECT_EQ(world.set_system_enabled<WritePos>(true), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FLOAT_EQ(world.get<EnPos>(entity)->x, 2.f);
}

TEST(SystemEnable, AllDisabledStillIncrementsFrame)
{
    ecs::World world;
    world.register_system<EarlyOff>();
    world.register_system<LateOn>();
    world.register_component<EnTag>();
    world.build();
    EXPECT_EQ(world.set_system_enabled<EarlyOff>(false), ecs::EStatus::Ok);
    EXPECT_EQ(world.set_system_enabled<LateOn>(false), ecs::EStatus::Ok);
    EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.frame(), 1u);
    EXPECT_EQ(world.living_count(), 0u);
}

TEST(SystemEnable, EmptyWorldWithDisabledSystem)
{
    ecs::World world;
    world.register_component<EnPos>();
    world.register_system<WritePos>();
    world.build();
    EXPECT_EQ(world.set_system_enabled<WritePos>(false), ecs::EStatus::Ok);
    EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.living_count(), 0u);
    EXPECT_EQ(world.query<EnPos>().count(), 0u);
}

TEST(SystemEnable, LaterWaveSeesDisableAndDependencyStillFinishes)
{
    ecs::World world;
    world.register_component<EnPos>();
    world.register_component<EnTag>();
    world.register_system<EarlyOff>();
    world.register_system<LateOn>();
    world.register_system<DepA>();
    world.register_system<DepB>();
    world.build();
    EXPECT_EQ(world.set_system_enabled<DepA>(false), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<EnPos>(entity, {0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.living_count(), 1u);
    ASSERT_NE(world.get<EnTag>(entity), nullptr);
    EXPECT_EQ(world.get<EnTag>(entity)->v, 0);
    EXPECT_FLOAT_EQ(world.get<EnPos>(entity)->x, 0.f);
}

TEST(SystemEnable, SameWaveTargetStillRunsThisFrame)
{
    ecs::World world;
    world.register_component<EnPos>();
    world.register_component<EnVel>();
    world.register_system<EnableA>();
    world.register_system<EnableB>();
    world.build();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<EnPos>(entity, {0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<EnVel>(entity, {0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FLOAT_EQ(world.get<EnPos>(entity)->x, 1.f);
    EXPECT_FLOAT_EQ(world.get<EnVel>(entity)->y, 1.f);
    EXPECT_FALSE(world.system_enabled<EnableB>());
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FLOAT_EQ(world.get<EnPos>(entity)->x, 2.f);
    EXPECT_FLOAT_EQ(world.get<EnVel>(entity)->y, 1.f);
}

TEST(SystemEnable, HashMatchesAcrossThreadCounts)
{
    const std::uint64_t disabled_one = hash_disabled_vel(1);
    const std::uint64_t disabled_many = hash_disabled_vel(8);
    EXPECT_EQ(disabled_one, disabled_many);

    const std::uint64_t wave_one = hash_same_wave(1);
    const std::uint64_t wave_many = hash_same_wave(8);
    EXPECT_EQ(wave_one, wave_many);

    ecs::WorldConfig config{};
    config.thread_count = 1;
    ecs::World only_pos{config};
    only_pos.register_component<EnPos>();
    only_pos.register_component<EnVel>();
    only_pos.register_system<WritePos>();
    only_pos.build();
    const ecs::Entity entity = only_pos.create();
    only_pos.add<EnPos>(entity, {0.f});
    only_pos.add<EnVel>(entity, {0.f});
    only_pos.update(0.016f);
    EXPECT_EQ(only_pos.state_hash(), disabled_one);
}
