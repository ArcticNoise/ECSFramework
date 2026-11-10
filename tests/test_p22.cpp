#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

struct P22Pos
{
    float x;
    float y;
};
ECS_COMPONENT(P22Pos);

struct P22Vel
{
    float x;
    float y;
};
ECS_COMPONENT(P22Vel);

struct P22Score
{
    int value;
};
ECS_COMPONENT(P22Score);

struct P22Flag
{
    int value;
};
ECS_COMPONENT(P22Flag);

struct P22Tag
{
};
ECS_COMPONENT(P22Tag);

struct P22Clock
{
    int tick;
};
ECS_COMPONENT_SINGLETON(P22Clock);

struct P22Hit
{
    int damage;
};
ECS_COMPONENT_ONEFRAME(P22Hit);

struct P22Missing
{
    int value;
};

struct P22Likes
{
};
ECS_RELATION(P22Likes);

namespace
{
    ecs::WorldConfig cfg_threads(std::uint32_t threads)
    {
        ecs::WorldConfig cfg;
        cfg.thread_count = threads;
        return cfg;
    }

    ecs::World make_built()
    {
        ecs::World world(cfg_threads(1));
        EXPECT_EQ(world.register_component<P22Pos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<P22Vel>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<P22Score>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<P22Flag>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<P22Tag>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<P22Clock>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<P22Likes>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        return world;
    }

    struct P22OrDeny
    {
        ECS_SYSTEM(P22OrDeny, ecs::EPhase::Update);
        using Writes = ecs::Writes<P22Vel>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.world().query<ecs::Or<P22Pos>>().each(
                [](ecs::Entity)
                {
                });
        }
    };

    struct P22OrRead
    {
        ECS_SYSTEM(P22OrRead, ecs::EPhase::Update);
        using Reads = ecs::Reads<P22Pos>;

        static int seen;

        void update(ecs::SystemContext& ctx)
        {
            seen = 0;
            ctx.world().query<ecs::Or<P22Pos>>().each(
                [&](ecs::Entity)
                {
                    ++seen;
                });
        }
    };

    struct P22WritePos
    {
        ECS_SYSTEM(P22WritePos, ecs::EPhase::Update);
        using Writes = ecs::Writes<P22Pos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [](ecs::Entity, P22Pos& position)
                {
                    position.x += 1.f;
                });
        }
    };

    struct P22ReadScore
    {
        ECS_SYSTEM(P22ReadScore, ecs::EPhase::Update);
        using Reads = ecs::Reads<P22Pos>;
        using Writes = ecs::Writes<P22Score>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.world().query<P22Score, ecs::Or<P22Pos>>().each(
                [](ecs::Entity, P22Score& score)
                {
                    score.value += 1;
                });
        }
    };

    struct P22ReadFlag
    {
        ECS_SYSTEM(P22ReadFlag, ecs::EPhase::Update);
        using Reads = ecs::Reads<P22Pos>;
        using Writes = ecs::Writes<P22Flag>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.world().query<P22Flag, ecs::Or<const P22Pos>>().each(
                [](ecs::Entity, P22Flag& flag)
                {
                    flag.value += 1;
                });
        }
    };

    struct P22OrExclude
    {
        ECS_SYSTEM(P22OrExclude, ecs::EPhase::Update);
        using Reads = ecs::Reads<P22Pos>;
        using Excludes = ecs::Excludes<P22Tag>;

        static int seen;

        void update(ecs::SystemContext& ctx)
        {
            seen = 0;
            ctx.world().query<ecs::Or<P22Pos>>().each(
                [&](ecs::Entity)
                {
                    ++seen;
                });
        }
    };

    struct P22OrLate
    {
        ECS_SYSTEM(P22OrLate, ecs::EPhase::Update);
        using Reads = ecs::Reads<P22Pos, P22Vel>;
        using Writes = ecs::Writes<P22Vel>;

        static int seen;

        void update(ecs::SystemContext& ctx)
        {
            seen = 0;
            ctx.world().query<ecs::Or<P22Vel>>().each(
                [&](ecs::Entity)
                {
                    ++seen;
                });
            ctx.world().query<const P22Pos>().each(
                [&](ecs::Entity entity, const P22Pos&)
                {
                    static_cast<void>(ctx.add<P22Vel>(entity, {3.f, 4.f}));
                });
            ctx.world().query<ecs::Or<P22Vel>>().each(
                [&](ecs::Entity)
                {
                    ++seen;
                });
        }
    };

    struct P22Cloner
    {
        ECS_SYSTEM(P22Cloner, ecs::EPhase::Update);
        using Writes = ecs::Writes<P22Pos, P22Vel, P22Tag>;

        static ecs::Entity source;
        static ecs::Entity result;

        void update(ecs::SystemContext& ctx)
        {
            result = ctx.clone(source);
        }
    };

    struct P22CloneDeny
    {
        ECS_SYSTEM(P22CloneDeny, ecs::EPhase::Update);
        using Writes = ecs::Writes<P22Vel>;

        static ecs::Entity source;
        static ecs::Entity result;

        void update(ecs::SystemContext& ctx)
        {
            result = ctx.clone(source);
        }
    };

    struct P22Bulk
    {
        ECS_SYSTEM(P22Bulk, ecs::EPhase::Update);
        using Writes = ecs::Writes<P22Pos, P22Vel>;

        static ecs::Entity ids[2];
        static ecs::EStatus status;

        void update(ecs::SystemContext& ctx)
        {
            status = ctx.create_n(2, ids, P22Vel{1.f, 2.f}, P22Pos{3.f, 4.f});
        }
    };

    struct P22CountAdded
    {
        ECS_SYSTEM(P22CountAdded, ecs::EPhase::Late);
        using Reads = ecs::Reads<P22Pos, P22Vel>;

        static std::size_t pos;
        static std::size_t changed;

        void update(ecs::SystemContext& ctx)
        {
            pos = ctx.world().query<ecs::Added<const P22Pos>>().count();
            changed = ctx.world().query<ecs::Changed<const P22Vel>>().count();
        }
    };

    struct P22BulkDeny
    {
        ECS_SYSTEM(P22BulkDeny, ecs::EPhase::Update);
        using Writes = ecs::Writes<P22Vel>;

        static ecs::EStatus status;

        void update(ecs::SystemContext& ctx)
        {
            ecs::Entity id{};
            status = ctx.create_n(1, &id, P22Pos{1.f, 1.f});
        }
    };

    struct P22ResetSys
    {
        ECS_SYSTEM(P22ResetSys, ecs::EPhase::Update);
        using Writes = ecs::Writes<P22Pos>;

        static ecs::EStatus status;

        void update(ecs::SystemContext& ctx)
        {
            status = ctx.world().reset();
        }
    };

    struct P22ResetOther
    {
        ECS_SYSTEM(P22ResetOther, ecs::EPhase::Update);

        static ecs::World* other;
        static ecs::EStatus status;

        void update(ecs::SystemContext&)
        {
            status = other != nullptr ? other->reset() : ecs::EStatus::Internal;
        }
    };

    struct P22AddVel
    {
        ECS_SYSTEM(P22AddVel, ecs::EPhase::Update);
        using Writes = ecs::Writes<P22Vel, P22Likes>;

        static ecs::Entity source;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.add<P22Vel>(source, {1.f, 2.f}));
            static_cast<void>(ctx.add_relation<P22Likes>(source, target));
        }
    };

    struct P22ClonePos
    {
        ECS_SYSTEM(P22ClonePos, ecs::EPhase::Update);
        using Writes = ecs::Writes<P22Pos>;

        static ecs::Entity source;
        static ecs::Entity result;

        void update(ecs::SystemContext& ctx)
        {
            result = ctx.clone(source);
        }
    };

    struct P22RecordAdd
    {
        ECS_SYSTEM(P22RecordAdd, ecs::EPhase::Update);
        using Writes = ecs::Writes<P22Pos>;

        static ecs::Entity entity;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.add<P22Pos>(entity, {1.f, 1.f}));
        }
    };

    struct P22RecordLink
    {
        ECS_SYSTEM(P22RecordLink, ecs::EPhase::Update);
        using Writes = ecs::Writes<P22Likes>;

        static ecs::Entity source;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.add_relation<P22Likes>(source, target));
        }
    };

    struct P22Counter
    {
        ECS_SYSTEM(P22Counter, ecs::EPhase::Update);
        using Writes = ecs::Writes<P22Score>;

        static int runs;

        void update(ecs::SystemContext& ctx)
        {
            ++runs;
            ctx.each(
                [](ecs::Entity, P22Score& score)
                {
                    score.value += 1;
                });
        }
    };

    int P22OrRead::seen = 0;
    int P22OrExclude::seen = 0;
    int P22OrLate::seen = 0;
    ecs::Entity P22Cloner::source{};
    ecs::Entity P22Cloner::result{};
    ecs::Entity P22CloneDeny::source{};
    ecs::Entity P22CloneDeny::result{};
    ecs::Entity P22Bulk::ids[2]{};
    ecs::EStatus P22Bulk::status = ecs::EStatus::Ok;
    std::size_t P22CountAdded::pos = 0;
    std::size_t P22CountAdded::changed = 0;
    ecs::EStatus P22BulkDeny::status = ecs::EStatus::Ok;
    ecs::EStatus P22ResetSys::status = ecs::EStatus::Ok;
    ecs::World* P22ResetOther::other = nullptr;
    ecs::EStatus P22ResetOther::status = ecs::EStatus::Ok;
    int P22Counter::runs = 0;
    ecs::Entity P22AddVel::source{};
    ecs::Entity P22AddVel::target{};
    ecs::Entity P22ClonePos::source{};
    ecs::Entity P22ClonePos::result{};
    ecs::Entity P22RecordAdd::entity{};
    ecs::Entity P22RecordLink::source{};
    ecs::Entity P22RecordLink::target{};

    void register_basics(ecs::World& world)
    {
        ASSERT_EQ(world.register_component<P22Pos>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<P22Vel>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<P22Score>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<P22Flag>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<P22Tag>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_component<P22Clock>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_relation<P22Likes>(), ecs::EStatus::Ok);
    }
} // namespace

TEST(OrQuery, MatchesAtLeastOneAndCombines)
{
    ecs::World world = make_built();
    const ecs::Entity only_pos = world.create();
    const ecs::Entity only_vel = world.create();
    const ecs::Entity both = world.create();
    const ecs::Entity tagged = world.create();
    const ecs::Entity pos_score = world.create();
    ASSERT_EQ(world.add<P22Pos>(only_pos, {1.f, 2.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<P22Vel>(only_vel, {3.f, 4.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<P22Pos>(both, {5.f, 6.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<P22Vel>(both, {7.f, 8.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<P22Pos>(tagged, {9.f, 1.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<P22Tag>(tagged), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<P22Pos>(pos_score, {2.f, 2.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<P22Score>(pos_score, {4}), ecs::EStatus::Ok);

    std::vector<ecs::Entity> either;
    world.query<ecs::Or<P22Vel, P22Pos>>().each(
        [&](ecs::Entity entity)
        {
            either.push_back(entity);
        });
    EXPECT_EQ(either.size(), 5u);
    EXPECT_EQ((world.query<ecs::Or<P22Pos, P22Vel>>().count()), 5u);
    EXPECT_EQ(world.query<ecs::Or<P22Pos>>().count(), 4u);
    EXPECT_EQ((world.query<ecs::Or<P22Pos, P22Pos>>().count()), 4u);
    EXPECT_EQ(world.query<ecs::Or<const P22Vel>>().count(), 2u);
    EXPECT_EQ(world.query<ecs::Or<P22Score>>().count(), 1u);
    EXPECT_EQ((world.query<ecs::Or<P22Pos>, ecs::Or<P22Vel>>().count()), 1u);
    EXPECT_EQ((world.query<ecs::Or<P22Pos, P22Vel>, ecs::Exclude<P22Tag>>().count()), 4u);
    EXPECT_EQ((world.query<P22Pos, ecs::Or<P22Score>, ecs::Optional<const P22Tag>>().count()), 1u);

    int optional_null = 0;
    int optional_set = 0;
    world.query<ecs::Or<P22Pos>, ecs::Optional<const P22Tag>>().each(
        [&](ecs::Entity, const P22Tag* tag)
        {
            if (tag == nullptr)
            {
                ++optional_null;
            }
            else
            {
                ++optional_set;
            }
        });
    EXPECT_EQ(optional_null, 3);
    EXPECT_EQ(optional_set, 1);

    int runs = 0;
    world.query<P22Pos, ecs::Or<P22Vel>>().each_chunk(
        [&](std::uint32_t count, ecs::ColumnSpan<P22Pos> positions)
        {
            EXPECT_GT(count, 0u);
            EXPECT_NE(positions.data(), nullptr);
            runs += static_cast<int>(count);
        });
    EXPECT_EQ(runs, 1);

    world.query<ecs::Or<P22Missing>>().each(
        [](ecs::Entity)
        {
            FAIL();
        });
    EXPECT_EQ(world.query<ecs::Or<P22Missing>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Or<P22Clock>>().count(), 0u);
    EXPECT_EQ(world.last_status(), ecs::EStatus::IsSingleton);
    EXPECT_STREQ(world.last_error(), "IsSingleton");
}

TEST(OrQuery, IsReadOnlyAndLeavesMarks)
{
    ecs::World world = make_built();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<P22Pos>(entity, {1.f, 2.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<P22Vel>(entity, {3.f, 4.f}), ecs::EStatus::Ok);
    const std::size_t added = world.query<ecs::Added<const P22Pos>>().count() +
                              world.query<ecs::Added<const P22Vel>>().count();
    ASSERT_NE(world.get_mut<P22Pos>(entity), nullptr);
    const std::size_t changed = world.query<ecs::Changed<const P22Pos>>().count();
    ASSERT_EQ(changed, 1u);

    world.query<ecs::Or<P22Pos, P22Vel>>().each(
        [](ecs::Entity)
        {
        });
    world.query<ecs::Changed<const P22Pos>, ecs::Or<P22Pos, P22Score>>().each(
        [](ecs::Entity, const P22Pos&)
        {
        });
    EXPECT_EQ(world.query<ecs::Added<const P22Pos>>().count() +
                  world.query<ecs::Added<const P22Vel>>().count(),
              added);
    EXPECT_EQ(world.query<ecs::Changed<const P22Pos>>().count(), changed);
    EXPECT_EQ((world.query<ecs::Changed<const P22Pos>, ecs::Or<P22Vel>>().count()), 1u);
    EXPECT_EQ((world.query<ecs::Added<const P22Pos>, ecs::Or<P22Score, P22Pos>>().count()), 1u);
    EXPECT_EQ((world.query<ecs::Or<P22Score>, ecs::Changed<const P22Pos>>().count()), 0u);
}

TEST(OrQuery, AccessConflictAndSchedule)
{
    ecs::World denied;
    ASSERT_EQ(denied.register_component<P22Pos>(), ecs::EStatus::Ok);
    ASSERT_EQ(denied.register_component<P22Vel>(), ecs::EStatus::Ok);
    ASSERT_EQ(denied.register_system<P22OrDeny>(), ecs::EStatus::Ok);
    ASSERT_EQ(denied.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = denied.create();
    ASSERT_EQ(denied.add<P22Pos>(entity, {1.f, 0.f}), ecs::EStatus::Ok);
    EXPECT_EQ(denied.update(0.1f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(denied.last_status(), ecs::EStatus::AccessConflict);
    EXPECT_NE(std::string(denied.last_error()).find("P22OrDeny read P22Pos"), std::string::npos);

    ecs::WorldConfig strict = cfg_threads(1);
    strict.strict_unspecified_conflicts = true;
    ecs::World conflict(strict);
    ASSERT_EQ(conflict.register_component<P22Pos>(), ecs::EStatus::Ok);
    ASSERT_EQ(conflict.register_system<P22OrRead>(), ecs::EStatus::Ok);
    ASSERT_EQ(conflict.register_system<P22WritePos>(), ecs::EStatus::Ok);
    EXPECT_EQ(conflict.build(), ecs::EStatus::AccessConflict);
    EXPECT_NE(std::string(conflict.last_error()).find("conflict on"), std::string::npos);
    EXPECT_NE(std::string(conflict.last_error()).find("P22Pos"), std::string::npos);

    ecs::World readers(strict);
    ASSERT_EQ(readers.register_component<P22Pos>(), ecs::EStatus::Ok);
    ASSERT_EQ(readers.register_component<P22Score>(), ecs::EStatus::Ok);
    ASSERT_EQ(readers.register_component<P22Flag>(), ecs::EStatus::Ok);
    ASSERT_EQ(readers.register_system<P22ReadScore>(), ecs::EStatus::Ok);
    ASSERT_EQ(readers.register_system<P22ReadFlag>(), ecs::EStatus::Ok);
    EXPECT_EQ(readers.build(), ecs::EStatus::Ok);

    auto run_parallel = [](std::uint32_t threads) -> std::uint64_t
    {
        ecs::World world(cfg_threads(threads));
        register_basics(world);
        EXPECT_EQ(world.register_system<P22ReadScore>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<P22ReadFlag>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<P22WritePos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        const ecs::Entity entity = world.create();
        EXPECT_EQ(world.add<P22Pos>(entity, {1.f, 2.f}), ecs::EStatus::Ok);
        EXPECT_EQ(world.add<P22Score>(entity, {0}), ecs::EStatus::Ok);
        EXPECT_EQ(world.add<P22Flag>(entity, {0}), ecs::EStatus::Ok);
        EXPECT_EQ(world.update(0.16f), ecs::EStatus::Ok);
        return world.state_hash();
    };
    EXPECT_EQ(run_parallel(1), run_parallel(4));
}

TEST(OrQuery, InsideUpdateSeesPreWaveAndExcludes)
{
    ecs::World world(cfg_threads(1));
    register_basics(world);
    ASSERT_EQ(world.register_system<P22OrLate>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<P22OrExclude>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity plain = world.create();
    const ecs::Entity tagged = world.create();
    ASSERT_EQ(world.add<P22Pos>(plain, {1.f, 1.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<P22Pos>(tagged, {2.f, 2.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<P22Tag>(tagged), ecs::EStatus::Ok);
    P22OrLate::seen = 0;
    P22OrExclude::seen = 0;
    ASSERT_EQ(world.update(0.1f), ecs::EStatus::Ok);
    EXPECT_EQ(P22OrLate::seen, 0);
    EXPECT_TRUE(world.has<P22Vel>(plain));
    EXPECT_EQ(P22OrExclude::seen, 1);
    EXPECT_EQ(world.query<ecs::Or<P22Pos>>().count(), 2u);
}

TEST(CloneEntity, CopiesComponentsTagsAndOutgoingRelations)
{
    ecs::World world = make_built();
    std::vector<std::pair<ecs::Entity, char>> added;
    ASSERT_TRUE(world
                    .observer<ecs::OnAdded<P22Pos>>(
                        [&](ecs::Entity entity, const P22Pos&)
                        {
                            added.push_back({entity, 'P'});
                        })
                    .has_value());
    ASSERT_TRUE(world
                    .observer<ecs::OnAdded<P22Tag>>(
                        [&](ecs::Entity entity, const P22Tag&)
                        {
                            added.push_back({entity, 'T'});
                        })
                    .has_value());
    const ecs::Entity source = world.create();
    const ecs::Entity other = world.create();
    const ecs::Entity inbound = world.create();
    ASSERT_EQ(world.add<P22Pos>(source, {8.f, 9.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<P22Tag>(source), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_singleton<P22Clock>({3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<P22Likes>(source, other), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<P22Likes>(source, source), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<P22Likes>(inbound, source), ecs::EStatus::Ok);
    ASSERT_NE(world.get_mut<P22Pos>(source), nullptr);
    const std::size_t changed_before = world.query<ecs::Changed<const P22Pos>>().count();
    const std::size_t added_before = world.query<ecs::Added<const P22Pos>>().count();
    added.clear();

    const ecs::Entity copy = world.clone(source);
    ASSERT_FALSE(copy.is_null());
    ASSERT_NE(copy, source);
    ASSERT_NE(world.get<P22Pos>(copy), nullptr);
    EXPECT_EQ(world.get<P22Pos>(copy)->x, 8.f);
    EXPECT_EQ(world.get<P22Pos>(copy)->y, 9.f);
    EXPECT_TRUE(world.has<P22Tag>(copy));
    EXPECT_FALSE(world.has<P22Vel>(copy));
    EXPECT_EQ(world.singleton<P22Clock>()->tick, 3);
    EXPECT_TRUE(world.has_relation<P22Likes>(copy, other));
    EXPECT_TRUE(world.has_relation<P22Likes>(copy, copy));
    EXPECT_FALSE(world.has_relation<P22Likes>(copy, source));
    EXPECT_TRUE(world.has_relation<P22Likes>(source, source));
    EXPECT_FALSE(world.has_relation<P22Likes>(inbound, copy));
    EXPECT_EQ(world.query<ecs::Changed<const P22Pos>>().count(), changed_before);
    EXPECT_EQ(world.query<ecs::Added<const P22Pos>>().count(), added_before + 1u);
    EXPECT_EQ(world.query<ecs::Changed<const P22Pos>>().count(), 1u);
    ASSERT_EQ(added.size(), 2u);
    EXPECT_EQ(added[0].second, 'P');
    EXPECT_EQ(added[1].second, 'T');
    EXPECT_EQ(added[0].first, copy);
}

TEST(CloneEntity, ErrorsAndRecordedCommand)
{
    ecs::WorldConfig small = cfg_threads(1);
    small.max_entities = 2;
    ecs::World tiny(small);
    ASSERT_EQ(tiny.register_component<P22Pos>(), ecs::EStatus::Ok);
    ASSERT_EQ(tiny.build(), ecs::EStatus::Ok);
    const ecs::Entity only = tiny.create();
    ASSERT_EQ(tiny.add<P22Pos>(only, {1.f, 1.f}), ecs::EStatus::Ok);
    EXPECT_TRUE(tiny.clone(only).is_null());
    EXPECT_EQ(tiny.last_status(), ecs::EStatus::CapacityExceeded);
    EXPECT_EQ(tiny.living_count(), 1u);

    ecs::World world = make_built();
    EXPECT_TRUE(world.clone(ecs::kNullEntity).is_null());
    EXPECT_EQ(world.last_status(), ecs::EStatus::InvalidEntity);
    const ecs::Entity stale = world.create();
    ASSERT_EQ(world.destroy(stale), ecs::EStatus::Ok);
    EXPECT_TRUE(world.clone(stale).is_null());
    EXPECT_EQ(world.last_status(), ecs::EStatus::InvalidEntity);
    EXPECT_EQ(world.living_count(), 0u);

    ecs::World scheduled(cfg_threads(1));
    register_basics(scheduled);
    ASSERT_EQ(scheduled.register_system<P22Cloner>(), ecs::EStatus::Ok);
    ASSERT_EQ(scheduled.build(), ecs::EStatus::Ok);
    P22Cloner::source = scheduled.create();
    ASSERT_EQ(scheduled.add<P22Pos>(P22Cloner::source, {4.f, 5.f}), ecs::EStatus::Ok);
    ASSERT_EQ(scheduled.add<P22Vel>(P22Cloner::source, {1.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(scheduled.add<P22Tag>(P22Cloner::source), ecs::EStatus::Ok);
    std::vector<char> order;
    ASSERT_TRUE(scheduled
                    .observer<ecs::OnAdded<P22Pos>>(
                        [&](ecs::Entity, const P22Pos&)
                        {
                            order.push_back('P');
                        })
                    .has_value());
    ASSERT_TRUE(scheduled
                    .observer<ecs::OnAdded<P22Vel>>(
                        [&](ecs::Entity, const P22Vel&)
                        {
                            order.push_back('V');
                        })
                    .has_value());
    ASSERT_TRUE(scheduled
                    .observer<ecs::OnAdded<P22Tag>>(
                        [&](ecs::Entity, const P22Tag&)
                        {
                            order.push_back('T');
                        })
                    .has_value());
    order.clear();
    ASSERT_EQ(scheduled.update(0.2f), ecs::EStatus::Ok);
    EXPECT_TRUE(scheduled.alive(P22Cloner::result));
    ASSERT_NE(scheduled.get<P22Pos>(P22Cloner::result), nullptr);
    EXPECT_EQ(scheduled.get<P22Pos>(P22Cloner::result)->x, 4.f);
    EXPECT_TRUE(scheduled.has<P22Tag>(P22Cloner::result));
    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], 'P');
    EXPECT_EQ(order[1], 'T');
    EXPECT_EQ(order[2], 'V');

    ecs::World denied(cfg_threads(1));
    ASSERT_EQ(denied.register_component<P22Pos>(), ecs::EStatus::Ok);
    ASSERT_EQ(denied.register_component<P22Vel>(), ecs::EStatus::Ok);
    ASSERT_EQ(denied.register_system<P22CloneDeny>(), ecs::EStatus::Ok);
    ASSERT_EQ(denied.build(), ecs::EStatus::Ok);
    P22CloneDeny::source = denied.create();
    ASSERT_EQ(denied.add<P22Pos>(P22CloneDeny::source, {1.f, 1.f}), ecs::EStatus::Ok);
    const auto living = denied.living_count();
    EXPECT_EQ(denied.update(0.1f), ecs::EStatus::AccessConflict);
    EXPECT_TRUE(P22CloneDeny::result.is_null());
    EXPECT_EQ(denied.living_count(), living);
    EXPECT_NE(std::string(denied.last_error()).find("write P22Pos"), std::string::npos);
}

TEST(CloneEntity, SameHashOnOneAndManyThreads)
{
    auto run = [](std::uint32_t threads) -> std::uint64_t
    {
        ecs::World world(cfg_threads(threads));
        register_basics(world);
        EXPECT_EQ(world.register_system<P22WritePos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        const ecs::Entity source = world.create();
        EXPECT_EQ(world.add<P22Pos>(source, {2.f, 3.f}), ecs::EStatus::Ok);
        EXPECT_EQ(world.add<P22Tag>(source), ecs::EStatus::Ok);
        const ecs::Entity other = world.create();
        EXPECT_EQ(world.add_relation<P22Likes>(source, other), ecs::EStatus::Ok);
        const ecs::Entity copy = world.clone(source);
        EXPECT_FALSE(copy.is_null());
        EXPECT_EQ(world.update(0.5f), ecs::EStatus::Ok);
        return world.state_hash();
    };
    EXPECT_EQ(run(1), run(4));
}

TEST(BulkCreate, PlacesPackOnceAndMatchesSingles)
{
    ecs::World bulk = make_built();
    ecs::World singles = make_built();
    ecs::Entity ids[4]{};
    ASSERT_EQ(bulk.create_n(4, ids, P22Pos{1.f, 2.f}, P22Tag{}), ecs::EStatus::Ok);

    for (int i = 0; i < 4; ++i)
    {
        const ecs::Entity entity = singles.create();
        ASSERT_EQ(singles.add<P22Pos>(entity, {1.f, 2.f}), ecs::EStatus::Ok);
        ASSERT_EQ(singles.add<P22Tag>(entity), ecs::EStatus::Ok);
        EXPECT_TRUE(bulk.alive(ids[i]));
        ASSERT_NE(bulk.get<P22Pos>(ids[i]), nullptr);
        EXPECT_EQ(bulk.get<P22Pos>(ids[i])->x, 1.f);
        EXPECT_TRUE(bulk.has<P22Tag>(ids[i]));
    }

    EXPECT_EQ(bulk.state_hash(), singles.state_hash());
    EXPECT_EQ(bulk.query<ecs::Added<const P22Pos>>().count(), 4u);
    EXPECT_EQ(bulk.query<ecs::Changed<const P22Pos>>().count(), 0u);
    EXPECT_EQ(singles.query<ecs::Added<const P22Pos>>().count(), 4u);

    ecs::Entity none[2]{};
    ASSERT_EQ(bulk.create_n(0, nullptr), ecs::EStatus::Ok);
    EXPECT_EQ(bulk.create_n(1, nullptr, P22Pos{}), ecs::EStatus::InvalidEntity);
    EXPECT_EQ(bulk.create_n(1, none, P22Pos{}, P22Pos{}), ecs::EStatus::AlreadyExists);
    EXPECT_EQ(bulk.create_n(1, none, P22Pos{}, P22Clock{}), ecs::EStatus::IsSingleton);
    EXPECT_EQ(bulk.create_n(1, none, P22Missing{}), ecs::EStatus::InvalidComponent);
    EXPECT_EQ(bulk.living_count(), 4u);

    ecs::World early;
    ASSERT_EQ(early.register_component<P22Pos>(), ecs::EStatus::Ok);
    EXPECT_EQ(early.create_n(1, none, P22Pos{}), ecs::EStatus::WorldNotBuilt);
    EXPECT_EQ(early.living_count(), 0u);
    ASSERT_EQ(early.create_n(2, none), ecs::EStatus::Ok);
    EXPECT_EQ(early.living_count(), 2u);

    ecs::WorldConfig small = cfg_threads(1);
    small.max_entities = 3;
    ecs::World tiny(small);
    ASSERT_EQ(tiny.register_component<P22Pos>(), ecs::EStatus::Ok);
    ASSERT_EQ(tiny.build(), ecs::EStatus::Ok);
    ecs::Entity overflow[3]{};
    EXPECT_EQ(tiny.create_n(3, overflow, P22Pos{1.f, 0.f}), ecs::EStatus::CapacityExceeded);
    EXPECT_EQ(tiny.living_count(), 0u);
    ASSERT_EQ(tiny.create_n(2, overflow, P22Pos{2.f, 0.f}), ecs::EStatus::Ok);
    EXPECT_EQ(tiny.living_count(), 2u);
}

TEST(BulkCreate, RecordedOrderMarksAndThreads)
{
    ecs::World direct = make_built();
    std::vector<char> order;
    ASSERT_TRUE(direct
                    .observer<ecs::OnAdded<P22Pos>>(
                        [&](ecs::Entity, const P22Pos&)
                        {
                            order.push_back('P');
                        })
                    .has_value());
    ASSERT_TRUE(direct
                    .observer<ecs::OnAdded<P22Vel>>(
                        [&](ecs::Entity, const P22Vel&)
                        {
                            order.push_back('V');
                        })
                    .has_value());
    ecs::Entity ids[2]{};
    ASSERT_EQ(direct.create_n(2, ids, P22Vel{1.f, 2.f}, P22Pos{3.f, 4.f}), ecs::EStatus::Ok);
    ASSERT_EQ(order.size(), 4u);
    EXPECT_EQ(order[0], 'V');
    EXPECT_EQ(order[1], 'P');
    EXPECT_EQ(order[2], 'V');
    EXPECT_EQ(order[3], 'P');

    ecs::World recorded(cfg_threads(1));
    register_basics(recorded);
    ASSERT_EQ(recorded.register_system<P22Bulk>(), ecs::EStatus::Ok);
    ASSERT_EQ(recorded.register_system<P22CountAdded>(), ecs::EStatus::Ok);
    ASSERT_EQ(recorded.build(), ecs::EStatus::Ok);
    order.clear();
    ASSERT_TRUE(recorded
                    .observer<ecs::OnAdded<P22Pos>>(
                        [&](ecs::Entity, const P22Pos&)
                        {
                            order.push_back('P');
                        })
                    .has_value());
    ASSERT_TRUE(recorded
                    .observer<ecs::OnAdded<P22Vel>>(
                        [&](ecs::Entity, const P22Vel&)
                        {
                            order.push_back('V');
                        })
                    .has_value());
    ASSERT_EQ(recorded.update(0.1f), ecs::EStatus::Ok);
    EXPECT_EQ(P22Bulk::status, ecs::EStatus::Ok);
    EXPECT_TRUE(recorded.alive(P22Bulk::ids[0]));
    EXPECT_TRUE(recorded.alive(P22Bulk::ids[1]));
    ASSERT_NE(recorded.get<P22Pos>(P22Bulk::ids[0]), nullptr);
    EXPECT_EQ(recorded.get<P22Pos>(P22Bulk::ids[0])->x, 3.f);
    EXPECT_EQ(recorded.get<P22Vel>(P22Bulk::ids[1])->y, 2.f);
    ASSERT_EQ(order.size(), 4u);
    EXPECT_EQ(order[0], 'P');
    EXPECT_EQ(order[1], 'P');
    EXPECT_EQ(order[2], 'V');
    EXPECT_EQ(order[3], 'V');
    EXPECT_EQ(P22CountAdded::pos, 2u);
    EXPECT_EQ(P22CountAdded::changed, 0u);
    EXPECT_EQ(recorded.query<ecs::Added<const P22Pos>>().count(), 0u);

    ecs::World denied(cfg_threads(1));
    ASSERT_EQ(denied.register_component<P22Pos>(), ecs::EStatus::Ok);
    ASSERT_EQ(denied.register_component<P22Vel>(), ecs::EStatus::Ok);
    ASSERT_EQ(denied.register_system<P22BulkDeny>(), ecs::EStatus::Ok);
    ASSERT_EQ(denied.build(), ecs::EStatus::Ok);
    EXPECT_EQ(denied.update(0.1f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(P22BulkDeny::status, ecs::EStatus::AccessConflict);
    EXPECT_EQ(denied.living_count(), 0u);

    auto run = [](std::uint32_t threads) -> std::uint64_t
    {
        ecs::World world(cfg_threads(threads));
        register_basics(world);
        EXPECT_EQ(world.register_system<P22Bulk>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        ecs::Entity seeded[3]{};
        EXPECT_EQ(world.create_n(3, seeded, P22Pos{1.f, 0.f}), ecs::EStatus::Ok);
        EXPECT_EQ(world.update(0.25f), ecs::EStatus::Ok);
        return world.state_hash();
    };
    EXPECT_EQ(run(1), run(4));
}

TEST(WorldReset, MatchesFreshWorldAndStaysUsable)
{
    ecs::WorldConfig cfg = cfg_threads(1);
    ecs::World fresh(cfg);
    register_basics(fresh);
    ASSERT_EQ(fresh.register_system<P22Counter>(), ecs::EStatus::Ok);
    ASSERT_TRUE(fresh
                    .observer<ecs::OnAdded<P22Pos>>(
                        [](ecs::Entity, const P22Pos&)
                        {
                        })
                    .has_value());
    ASSERT_EQ(fresh.build(), ecs::EStatus::Ok);

    ecs::World used(cfg);
    register_basics(used);
    ASSERT_EQ(used.register_system<P22Counter>(), ecs::EStatus::Ok);
    int observer_hits = 0;
    ASSERT_TRUE(used.observer<ecs::OnAdded<P22Pos>>(
                        [&](ecs::Entity, const P22Pos&)
                        {
                            ++observer_hits;
                        })
                    .has_value());
    ASSERT_EQ(used.build(), ecs::EStatus::Ok);
    ASSERT_EQ(used.set_system_enabled<P22Counter>(false), ecs::EStatus::Ok);
    const ecs::Entity entity = used.create();
    ASSERT_EQ(used.add<P22Pos>(entity, {1.f, 2.f}), ecs::EStatus::Ok);
    ASSERT_EQ(used.add<P22Score>(entity, {7}), ecs::EStatus::Ok);
    ASSERT_EQ(used.set_singleton<P22Clock>({9}), ecs::EStatus::Ok);
    const ecs::Entity other = used.create();
    ASSERT_EQ(used.add_relation<P22Likes>(entity, other), ecs::EStatus::Ok);
    const ecs::PrefabId prefab = used.create_prefab();
    ASSERT_FALSE(prefab.is_null());
    ASSERT_EQ(used.prefab_set<P22Pos>(prefab, {1.f, 1.f}), ecs::EStatus::Ok);
    ASSERT_GT(used.query<ecs::Added<const P22Pos>>().count(), 0u);
    ASSERT_EQ(used.update(0.1f), ecs::EStatus::Ok);
    const auto before_hash = used.state_hash();
    EXPECT_NE(before_hash, fresh.state_hash());

    ASSERT_EQ(used.reset(), ecs::EStatus::Ok);
    EXPECT_EQ(used.state_hash(), fresh.state_hash());
    EXPECT_EQ(used.frame(), fresh.frame());
    EXPECT_EQ(used.living_count(), 0u);
    EXPECT_FALSE(used.alive(entity));
    EXPECT_FALSE(used.has_singleton<P22Clock>());
    EXPECT_FALSE(used.has_relation<P22Likes>(entity, other));
    EXPECT_EQ(used.instantiate(prefab), ecs::kNullEntity);
    EXPECT_EQ(used.query<ecs::Added<const P22Pos>>().count(), 0u);
    EXPECT_EQ(used.query<P22Pos>().count(), 0u);
    EXPECT_FALSE(used.system_enabled<P22Counter>());
    EXPECT_EQ(used.register_component<P22Pos>(), ecs::EStatus::WorldNotBuilt);
    EXPECT_EQ(used.register_relation<P22Likes>(), ecs::EStatus::WorldNotBuilt);

    const ecs::Entity again = used.create();
    EXPECT_FALSE(used.alive(entity));
    EXPECT_FALSE(used.alive(other));
    EXPECT_NE(again, entity);
    EXPECT_TRUE(used.alive(again));
    ASSERT_EQ(used.add<P22Pos>(again, {3.f, 4.f}), ecs::EStatus::Ok);
    EXPECT_EQ(observer_hits, 2);
    const ecs::PrefabId rebuilt = used.create_prefab();
    EXPECT_NE(rebuilt, prefab);
    EXPECT_EQ(used.instantiate(prefab), ecs::kNullEntity);
    EXPECT_EQ(used.last_status(), ecs::EStatus::NotFound);
    P22Counter::runs = 0;
    ASSERT_EQ(used.set_system_enabled<P22Counter>(true), ecs::EStatus::Ok);
    ASSERT_EQ(used.add<P22Score>(again, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(used.update(0.2f), ecs::EStatus::Ok);
    EXPECT_EQ(P22Counter::runs, 1);
    EXPECT_EQ(used.frame(), 1u);
    ASSERT_NE(used.get<P22Score>(again), nullptr);
    EXPECT_EQ(used.get<P22Score>(again)->value, 2);

    auto run = [](std::uint32_t threads) -> std::uint64_t
    {
        ecs::World world(cfg_threads(threads));
        register_basics(world);
        EXPECT_EQ(world.register_system<P22Counter>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        const ecs::Entity made = world.create();
        EXPECT_EQ(world.add<P22Pos>(made, {1.f, 1.f}), ecs::EStatus::Ok);
        EXPECT_EQ(world.add<P22Score>(made, {1}), ecs::EStatus::Ok);
        EXPECT_EQ(world.update(0.1f), ecs::EStatus::Ok);
        EXPECT_EQ(world.reset(), ecs::EStatus::Ok);
        const ecs::Entity next = world.create();
        EXPECT_EQ(world.add<P22Pos>(next, {5.f, 6.f}), ecs::EStatus::Ok);
        EXPECT_EQ(world.add<P22Score>(next, {2}), ecs::EStatus::Ok);
        EXPECT_EQ(world.update(0.3f), ecs::EStatus::Ok);
        return world.state_hash();
    };
    EXPECT_EQ(run(1), run(4));
}

TEST(WorldReset, RejectsUpdateEachAndForeignWorld)
{
    ecs::World world(cfg_threads(1));
    register_basics(world);
    ASSERT_EQ(world.register_system<P22ResetSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<P22Pos>(entity, {1.f, 2.f}), ecs::EStatus::Ok);
    const auto hash = world.state_hash();
    EXPECT_EQ(world.update(0.1f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(P22ResetSys::status, ecs::EStatus::AccessConflict);
    EXPECT_EQ(world.living_count(), 1u);
    EXPECT_EQ(world.state_hash(), hash);
    EXPECT_NE(std::string(world.last_error()).find("reset"), std::string::npos);

    ecs::EStatus during_each = ecs::EStatus::Ok;
    world.query<ecs::Or<P22Pos>>().each(
        [&](ecs::Entity)
        {
            during_each = world.reset();
        });
    EXPECT_EQ(during_each, ecs::EStatus::AccessConflict);
    EXPECT_EQ(world.living_count(), 1u);
    EXPECT_EQ(world.last_status(), ecs::EStatus::AccessConflict);

    ecs::World other = make_built();
    const ecs::Entity foreign_entity = other.create();
    ASSERT_EQ(other.add<P22Pos>(foreign_entity, {1.f, 0.f}), ecs::EStatus::Ok);
    const auto foreign_hash = other.state_hash();
    ecs::World host(cfg_threads(1));
    ASSERT_EQ(host.register_system<P22ResetOther>(), ecs::EStatus::Ok);
    ASSERT_EQ(host.build(), ecs::EStatus::Ok);
    P22ResetOther::other = &other;
    EXPECT_EQ(host.update(0.1f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(P22ResetOther::status, ecs::EStatus::AccessConflict);
    EXPECT_EQ(other.state_hash(), foreign_hash);
    EXPECT_EQ(other.living_count(), 1u);
}

TEST(WorldReset, RetiresEntityAndPrefabHandles)
{
    ecs::WorldConfig cfg = cfg_threads(1);
    ecs::World fresh(cfg);
    register_basics(fresh);
    ASSERT_EQ(fresh.build(), ecs::EStatus::Ok);

    ecs::World world(cfg);
    register_basics(world);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity live = world.create();
    const ecs::Entity destroyed = world.create();
    ASSERT_EQ(world.destroy(destroyed), ecs::EStatus::Ok);
    const ecs::Entity recycled = world.create();
    const ecs::Entity later = world.create();
    EXPECT_NE(recycled, destroyed);
    const ecs::PrefabId prefab = world.create_prefab();
    const ecs::Result<ecs::PrefabId> child = world.prefab_add_node(prefab);
    ASSERT_TRUE(child.has_value());
    const ecs::PrefabId dropped = world.create_prefab();
    ASSERT_EQ(world.destroy_prefab(dropped), ecs::EStatus::Ok);
    const ecs::PrefabId recycled_prefab = world.create_prefab();
    EXPECT_NE(recycled_prefab, dropped);

    ASSERT_EQ(world.reset(), ecs::EStatus::Ok);
    EXPECT_EQ(world.state_hash(), fresh.state_hash());
    EXPECT_FALSE(world.alive(live));
    EXPECT_FALSE(world.alive(destroyed));
    EXPECT_FALSE(world.alive(recycled));
    EXPECT_FALSE(world.alive(later));
    EXPECT_EQ(world.instantiate(prefab), ecs::kNullEntity);
    EXPECT_EQ(world.last_status(), ecs::EStatus::NotFound);
    EXPECT_EQ(world.instantiate(child.value()), ecs::kNullEntity);
    EXPECT_EQ(world.instantiate(dropped), ecs::kNullEntity);
    EXPECT_EQ(world.instantiate(recycled_prefab), ecs::kNullEntity);

    const ecs::Entity created = world.create();
    const ecs::Entity created_again = world.create();
    EXPECT_TRUE(world.alive(created));
    EXPECT_TRUE(world.alive(created_again));
    EXPECT_FALSE(world.alive(live));
    EXPECT_FALSE(world.alive(destroyed));
    EXPECT_FALSE(world.alive(recycled));
    EXPECT_FALSE(world.alive(later));
    EXPECT_NE(created, live);
    EXPECT_NE(created, destroyed);
    EXPECT_NE(created, recycled);
    EXPECT_NE(created_again, later);

    const ecs::PrefabId next = world.create_prefab();
    EXPECT_FALSE(next.is_null());
    EXPECT_NE(next, prefab);
    EXPECT_NE(next, child.value());
    EXPECT_NE(next, dropped);
    EXPECT_NE(next, recycled_prefab);
    EXPECT_EQ(world.instantiate(prefab), ecs::kNullEntity);
    EXPECT_EQ(world.instantiate(dropped), ecs::kNullEntity);
    EXPECT_EQ(world.instantiate(recycled_prefab), ecs::kNullEntity);
    EXPECT_FALSE(world.instantiate(next).is_null());
}

TEST(WorldReset, ObserversCannotReset)
{
    ecs::World world = make_built();
    ecs::EStatus added = ecs::EStatus::Ok;
    ecs::EStatus removed = ecs::EStatus::Ok;
    ecs::EStatus linked = ecs::EStatus::Ok;
    ecs::EStatus unlinked = ecs::EStatus::Ok;
    ASSERT_TRUE(world
                    .observer<ecs::OnAdded<P22Pos>>(
                        [&](ecs::Entity, const P22Pos&)
                        {
                            added = world.reset();
                        })
                    .has_value());
    ASSERT_TRUE(world
                    .observer<ecs::OnRemoved<P22Pos>>(
                        [&](ecs::Entity, const P22Pos&)
                        {
                            removed = world.reset();
                        })
                    .has_value());
    ASSERT_TRUE(world
                    .observer<ecs::OnRelationAdded<P22Likes>>(
                        [&](ecs::Entity, ecs::Entity)
                        {
                            linked = world.reset();
                        })
                    .has_value());
    ASSERT_TRUE(world
                    .observer<ecs::OnRelationRemoved<P22Likes>>(
                        [&](ecs::Entity, ecs::Entity)
                        {
                            unlinked = world.reset();
                        })
                    .has_value());
    const ecs::Entity entity = world.create();
    const ecs::Entity other = world.create();
    ASSERT_EQ(world.add<P22Pos>(entity, {1.f, 2.f}), ecs::EStatus::Ok);
    EXPECT_EQ(added, ecs::EStatus::AccessConflict);
    EXPECT_TRUE(world.has<P22Pos>(entity));
    EXPECT_EQ(world.living_count(), 2u);
    ASSERT_EQ(world.add_relation<P22Likes>(entity, other), ecs::EStatus::Ok);
    EXPECT_EQ(linked, ecs::EStatus::AccessConflict);
    EXPECT_TRUE(world.has_relation<P22Likes>(entity, other));
    ASSERT_EQ(world.remove_relation<P22Likes>(entity, other), ecs::EStatus::Ok);
    EXPECT_EQ(unlinked, ecs::EStatus::AccessConflict);
    EXPECT_FALSE(world.has_relation<P22Likes>(entity, other));
    EXPECT_TRUE(world.alive(entity));
    ASSERT_EQ(world.remove<P22Pos>(entity), ecs::EStatus::Ok);
    EXPECT_EQ(removed, ecs::EStatus::AccessConflict);
    EXPECT_FALSE(world.has<P22Pos>(entity));
    EXPECT_TRUE(world.alive(entity));

    ecs::World recorded(cfg_threads(1));
    register_basics(recorded);
    ASSERT_EQ(recorded.register_component<P22Hit>(), ecs::EStatus::Ok);
    ASSERT_EQ(recorded.register_system<P22RecordAdd>(), ecs::EStatus::Ok);
    ASSERT_EQ(recorded.register_system<P22RecordLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(recorded.build(), ecs::EStatus::Ok);
    ecs::EStatus recorded_add = ecs::EStatus::Ok;
    ecs::EStatus recorded_link = ecs::EStatus::Ok;
    ecs::EStatus stripped = ecs::EStatus::Ok;
    ASSERT_TRUE(recorded
                    .observer<ecs::OnAdded<P22Pos>>(
                        [&](ecs::Entity, const P22Pos&)
                        {
                            recorded_add = recorded.reset();
                        })
                    .has_value());
    ASSERT_TRUE(recorded
                    .observer<ecs::OnRelationAdded<P22Likes>>(
                        [&](ecs::Entity, ecs::Entity)
                        {
                            recorded_link = recorded.reset();
                        })
                    .has_value());
    ASSERT_TRUE(recorded
                    .observer<ecs::OnRemoved<P22Hit>>(
                        [&](ecs::Entity, const P22Hit&)
                        {
                            stripped = recorded.reset();
                        })
                    .has_value());
    P22RecordAdd::entity = recorded.create();
    P22RecordLink::source = P22RecordAdd::entity;
    P22RecordLink::target = recorded.create();
    ASSERT_EQ(recorded.add<P22Hit>(P22RecordAdd::entity, {4}), ecs::EStatus::Ok);
    ASSERT_EQ(recorded.update(0.1f), ecs::EStatus::Ok);
    EXPECT_EQ(recorded_add, ecs::EStatus::AccessConflict);
    EXPECT_EQ(recorded_link, ecs::EStatus::AccessConflict);
    EXPECT_EQ(stripped, ecs::EStatus::AccessConflict);
    EXPECT_TRUE(recorded.alive(P22RecordAdd::entity));
    EXPECT_TRUE(recorded.has<P22Pos>(P22RecordAdd::entity));
    EXPECT_FALSE(recorded.has<P22Hit>(P22RecordAdd::entity));
    EXPECT_TRUE(recorded.has_relation<P22Likes>(P22RecordLink::source, P22RecordLink::target));
    EXPECT_EQ(recorded.frame(), 1u);
}

TEST(BulkCreate, HugeCountDoesNotWrap)
{
    ecs::WorldConfig cfg = cfg_threads(1);
    cfg.max_entities = 8;
    ecs::World world(cfg);
    ASSERT_EQ(world.register_component<P22Pos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity first = world.create();
    ecs::Entity slot{99, 7};
    EXPECT_EQ(world.create_n(0xffffffffu, &slot), ecs::EStatus::CapacityExceeded);
    EXPECT_EQ(world.create_n(0xffffffffu, &slot, P22Pos{1.f, 0.f}), ecs::EStatus::CapacityExceeded);
    EXPECT_EQ(slot.index, 99u);
    EXPECT_EQ(slot.generation, 7u);
    EXPECT_EQ(world.living_count(), 1u);
    EXPECT_TRUE(world.alive(first));
}

TEST(CloneEntity, PlaybackRejectsUndeclaredComponents)
{
    ecs::World world(cfg_threads(1));
    ASSERT_EQ(world.register_component<P22Pos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_component<P22Vel>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_relation<P22Likes>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<P22AddVel>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<P22ClonePos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    P22AddVel::source = world.create();
    P22AddVel::target = world.create();
    P22ClonePos::source = P22AddVel::source;
    P22ClonePos::result = ecs::kNullEntity;
    ASSERT_EQ(world.add<P22Pos>(P22ClonePos::source, {4.f, 5.f}), ecs::EStatus::Ok);
    EXPECT_EQ(world.update(0.2f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(world.last_status(), ecs::EStatus::AccessConflict);
    EXPECT_NE(std::string(world.last_error()).find("P22ClonePos write P22Vel"), std::string::npos);
    EXPECT_FALSE(world.alive(P22ClonePos::result));
    EXPECT_EQ(world.living_count(), 2u);
    EXPECT_TRUE(world.has<P22Vel>(P22AddVel::source));
    EXPECT_TRUE(world.has_relation<P22Likes>(P22AddVel::source, P22AddVel::target));
    EXPECT_TRUE(world.has<P22Pos>(P22AddVel::source));
    EXPECT_EQ(world.frame(), 0u);
}
