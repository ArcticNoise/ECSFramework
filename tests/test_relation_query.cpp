#include "testing.hpp"

#include <ecs/Added.hpp>
#include <ecs/Changed.hpp>
#include <ecs/Exclude.hpp>
#include <ecs/Optional.hpp>
#include <ecs/Or.hpp>
#include <ecs/Reads.hpp>
#include <ecs/RelationAny.hpp>
#include <ecs/RelationTo.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

struct RqPos
{
    int value = 0;
};
ECS_COMPONENT(RqPos);

struct RqVel
{
    int value = 0;
};
ECS_COMPONENT(RqVel);

struct RqTag
{
};
ECS_COMPONENT(RqTag);

struct RqChild
{
};
ECS_RELATION_CHILD(RqChild);

struct RqLikes
{
};
ECS_RELATION(RqLikes);

struct RqWeight
{
    int value = 0;
};
ECS_RELATION(RqWeight);

struct RqOther
{
};
ECS_RELATION(RqOther);

struct RqHeat
{
    int value = 0;
};
ECS_RELATION(RqHeat);

struct RqClock
{
    int value = 0;
};
ECS_COMPONENT_SINGLETON(RqClock);

namespace
{
    ecs::World make_world(std::uint32_t threads = 1)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        return ecs::World{config};
    }

    ecs::World make_child_world()
    {
        ecs::World world = make_world();
        EXPECT_EQ(world.register_component<RqPos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<RqVel>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<RqTag>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<RqChild>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<RqLikes>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<RqWeight>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<RqOther>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<RqClock>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        return world;
    }

    template <typename T>
    concept HasTargetlessRelationTo =
        requires(T& world) { world.template query<ecs::RelationTo<RqChild>>(); };

    template <typename T>
    concept HasTwoRelationTargets = requires(T& world, ecs::Entity target) {
        world.template query<ecs::RelationTo<RqChild>, ecs::RelationTo<RqLikes>>(target);
    };

    static_assert(!HasTargetlessRelationTo<ecs::World>);
    static_assert(!HasTwoRelationTargets<ecs::World>);

    struct EarlyRemove
    {
        static constexpr const char* ecs_name = "EarlyRemove";
        static constexpr ecs::EPhase phase = ecs::EPhase::Early;
        using Writes = ecs::Writes<RqChild>;
        static ecs::Entity child;
        static ecs::Entity parent;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.remove_relation<RqChild>(child, parent));
        }
    };

    struct UpdateQuery
    {
        static constexpr const char* ecs_name = "UpdateQuery";
        using Reads = ecs::Reads<RqChild>;
        static ecs::Entity parent;
        static int seen;

        void update(ecs::SystemContext& ctx)
        {
            seen = 0;
            ctx.world().query<ecs::RelationTo<RqChild>>(parent).each(
                [&](ecs::Entity)
                {
                    ++seen;
                });
        }
    };

    struct EarlyDestroy
    {
        static constexpr const char* ecs_name = "EarlyDestroy";
        static constexpr ecs::EPhase phase = ecs::EPhase::Early;
        static ecs::Entity parent;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.destroy(parent));
        }
    };

    struct RelWriter
    {
        static constexpr const char* ecs_name = "ARelQueryWrite";
        using Writes = ecs::Writes<RqWeight>;
        static ecs::Entity source;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            ctx.world().query<ecs::RelationTo<RqWeight>>(target).each(
                [](ecs::Entity, RqWeight& weight)
                {
                    weight.value += 1;
                });
        }
    };

    struct RelReader
    {
        static constexpr const char* ecs_name = "BRelQueryRead";
        using Reads = ecs::Reads<RqWeight>;
        static ecs::Entity target;
        static int seen;

        void update(ecs::SystemContext& ctx)
        {
            seen = 0;
            ctx.world().query<ecs::RelationTo<const RqWeight>>(target).each(
                [&](ecs::Entity, const RqWeight& weight)
                {
                    seen += weight.value;
                });
        }
    };

    struct PosReader
    {
        static constexpr const char* ecs_name = "PosReader";
        using Reads = ecs::Reads<RqChild>;
        using Writes = ecs::Writes<RqPos>;
        static ecs::Entity parent;

        void update(ecs::SystemContext& ctx)
        {
            ctx.world().query<RqPos, ecs::RelationTo<RqChild>>(parent).each(
                [](ecs::Entity, RqPos& pos)
                {
                    pos.value += 1;
                });
        }
    };

    struct VelReader
    {
        static constexpr const char* ecs_name = "VelReader";
        using Reads = ecs::Reads<RqChild>;
        using Writes = ecs::Writes<RqVel>;
        static ecs::Entity parent;

        void update(ecs::SystemContext& ctx)
        {
            ctx.world().query<RqVel, ecs::RelationTo<const RqChild>>(parent).each(
                [](ecs::Entity, RqVel& vel)
                {
                    vel.value += 1;
                });
        }
    };

    struct UndeclaredQuery
    {
        static constexpr const char* ecs_name = "UndeclaredQuery";
        static ecs::Entity parent;
        static int seen;

        void update(ecs::SystemContext& ctx)
        {
            seen = 0;
            ctx.world().query<ecs::RelationTo<RqChild>>(parent).each(
                [&](ecs::Entity)
                {
                    ++seen;
                });
        }
    };

    ecs::Entity EarlyRemove::child{};
    ecs::Entity EarlyRemove::parent{};
    ecs::Entity UpdateQuery::parent{};
    int UpdateQuery::seen = 0;
    ecs::Entity EarlyDestroy::parent{};
    ecs::Entity RelWriter::source{};
    ecs::Entity RelWriter::target{};
    ecs::Entity RelReader::target{};
    int RelReader::seen = 0;
    ecs::Entity PosReader::parent{};
    ecs::Entity VelReader::parent{};
    ecs::Entity UndeclaredQuery::parent{};
    int UndeclaredQuery::seen = 0;
} // namespace

TEST(RelationQuery, ChildrenMatchEachRelationTo)
{
    ecs::World world = make_child_world();
    const ecs::Entity parent = world.create();
    const ecs::Entity other = world.create();
    std::vector<ecs::Entity> children;
    children.push_back(world.create());
    children.push_back(world.create());
    children.push_back(world.create());
    const ecs::Entity outsider = world.create();
    ASSERT_EQ(world.add_relation<RqChild>(children[2], parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqChild>(children[0], parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqChild>(children[1], parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqChild>(outsider, other), ecs::EStatus::Ok);

    std::vector<ecs::EntityIndex> manual;
    world.each_relation_to<RqChild>(parent,
                                    [&](ecs::Entity source)
                                    {
                                        manual.push_back(source.index);
                                    });
    std::vector<ecs::EntityIndex> queried;
    world.query<ecs::RelationTo<RqChild>>(parent).each(
        [&](ecs::Entity source)
        {
            queried.push_back(source.index);
        });
    EXPECT_EQ(queried, manual);
    EXPECT_EQ(world.query<ecs::RelationTo<RqChild>>(parent).count(), manual.size());
    EXPECT_EQ(queried.size(), 3u);
    EXPECT_LT(queried[0], queried[1]);
    EXPECT_LT(queried[1], queried[2]);
}

TEST(RelationQuery, PayloadReadAndWrite)
{
    ecs::World world = make_child_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    const ecs::Entity other = world.create();
    ASSERT_EQ(world.add_relation<RqWeight>(source, target, RqWeight{4}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqWeight>(other, target, RqWeight{1}), ecs::EStatus::Ok);
    int modified = 0;
    int observed = 0;
    ASSERT_TRUE(world
                    .observer<ecs::OnRelationModified<RqWeight>>(
                        [&](ecs::Entity seen_source, ecs::Entity seen_target)
                        {
                            ++modified;
                            const RqWeight* payload =
                                world.get_relation<RqWeight>(seen_source, seen_target);

                            if (payload != nullptr)
                            {
                                observed = payload->value;
                            }
                        })
                    .has_value());
    int sum = 0;
    world.query<ecs::RelationTo<const RqWeight>>(target).each(
        [&](const RqWeight& weight)
        {
            sum += weight.value;
        });
    EXPECT_EQ(sum, 5);
    world.each_relation_changed<RqWeight>(
        [](ecs::Entity, ecs::Entity)
        {
        });
    world.query<ecs::RelationTo<RqWeight>>(target).each(
        [](ecs::Entity, RqWeight& weight)
        {
            weight.value += 3;
        });
    EXPECT_EQ(world.get_relation<RqWeight>(source, target)->value, 7);
    EXPECT_EQ(world.get_relation<RqWeight>(other, target)->value, 4);
    EXPECT_EQ(modified, 2);
    EXPECT_EQ(observed, 4);
    int changed = 0;
    world.each_relation_changed<RqWeight>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++changed;
        });
    EXPECT_EQ(changed, 2);
    world.query<ecs::RelationTo<const RqWeight>>(target).each(
        [](ecs::Entity, const RqWeight&)
        {
        });
    changed = 0;
    world.each_relation_changed<RqWeight>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++changed;
        });
    EXPECT_EQ(changed, 2);
}

TEST(RelationQuery, ExcludeAndChanged)
{
    ecs::World world = make_child_world();
    const ecs::Entity parent = world.create();
    const ecs::Entity tagged = world.create();
    const ecs::Entity changed = world.create();
    const ecs::Entity plain = world.create();
    ASSERT_EQ(world.add<RqPos>(tagged, RqPos{1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<RqTag>(tagged), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<RqPos>(changed, RqPos{2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<RqPos>(plain, RqPos{3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqChild>(tagged, parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqChild>(changed, parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqChild>(plain, parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<RqPos>(tagged, RqPos{8}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<RqPos>(changed, RqPos{9}), ecs::EStatus::Ok);

    std::vector<ecs::EntityIndex> got;
    world.query<ecs::Changed<const RqPos>, ecs::Exclude<RqTag>, ecs::RelationTo<RqChild>>(parent)
        .each(
            [&](ecs::Entity source, const RqPos& pos)
            {
                got.push_back(source.index);
                EXPECT_EQ(pos.value, 9);
            });
    ASSERT_EQ(got.size(), 1u);
    EXPECT_EQ(got[0], changed.index);

    std::vector<ecs::EntityIndex> manual;
    world.each_relation_to<RqChild>(parent,
                                    [&](ecs::Entity source)
                                    {
                                        if (source == changed)
                                        {
                                            manual.push_back(source.index);
                                        }
                                    });
    EXPECT_EQ(got, manual);
    EXPECT_EQ((world
                   .query<ecs::Changed<const RqPos>, ecs::Exclude<RqTag>, ecs::RelationTo<RqChild>>(
                       parent)
                   .count()),
              1u);
}

TEST(RelationQuery, OptionalOrAddedAndChunk)
{
    ecs::World world = make_child_world();
    const ecs::Entity parent = world.create();
    const ecs::Entity with_vel = world.create();
    const ecs::Entity pos_only = world.create();
    const ecs::Entity added = world.create();
    ASSERT_EQ(world.add<RqPos>(with_vel, RqPos{1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<RqVel>(with_vel, RqVel{5}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<RqPos>(pos_only, RqPos{2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<RqPos>(added, RqPos{3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqChild>(with_vel, parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqChild>(pos_only, parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqChild>(added, parent), ecs::EStatus::Ok);
    int nulls = 0;
    int present = 0;
    world.query<RqPos, ecs::Optional<const RqVel>, ecs::RelationTo<RqChild>>(parent).each(
        [&](ecs::Entity, RqPos&, const RqVel* vel)
        {
            if (vel == nullptr)
            {
                ++nulls;
            }
            else
            {
                ++present;
                EXPECT_EQ(vel->value, 5);
            }
        });
    EXPECT_EQ(present, 1);
    EXPECT_EQ(nulls, 2);
    EXPECT_EQ((world.query<ecs::Or<RqVel, RqTag>, ecs::RelationTo<RqChild>>(parent).count()), 1u);
    EXPECT_EQ((world.query<ecs::Added<const RqPos>, ecs::RelationTo<RqChild>>(parent).count()), 3u);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ((world.query<ecs::Added<const RqPos>, ecs::RelationTo<RqChild>>(parent).count()), 0u);
}

TEST(RelationQuery, MutableComponentMarksOnlyMatches)
{
    ecs::World world = make_child_world();
    const ecs::Entity parent = world.create();
    const ecs::Entity child = world.create();
    const ecs::Entity bystander = world.create();
    ASSERT_EQ(world.add<RqPos>(child, RqPos{1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<RqPos>(bystander, RqPos{2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqChild>(child, parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    world.query<RqPos, ecs::RelationTo<RqChild>>(parent).each(
        [](ecs::Entity, RqPos& pos)
        {
            pos.value += 10;
        });
    EXPECT_EQ((world.query<ecs::Changed<const RqPos>>().count()), 1u);
    EXPECT_EQ(world.get<RqPos>(child)->value, 11);
    EXPECT_EQ(world.get<RqPos>(bystander)->value, 2);
}

TEST(RelationQuery, EmptyStaleAndRemoved)
{
    ecs::World world = make_child_world();
    const ecs::Entity parent = world.create();
    int visits = 0;
    world.query<ecs::RelationTo<RqChild>>(parent).each(
        [&](ecs::Entity)
        {
            ++visits;
        });
    EXPECT_EQ(visits, 0);
    EXPECT_EQ(world.query<ecs::RelationTo<RqChild>>(parent).count(), 0u);
    EXPECT_EQ(world.query<ecs::RelationTo<RqChild>>(ecs::kNullEntity).count(), 0u);
    EXPECT_EQ(world.query<ecs::RelationAny<RqChild>>().count(), 0u);

    const ecs::Entity child = world.create();
    ASSERT_EQ(world.add_relation<RqChild>(child, parent), ecs::EStatus::Ok);
    int during = 0;
    world.query<ecs::RelationTo<RqChild>>(parent).each(
        [&](ecs::Entity source)
        {
            ++during;
            EXPECT_TRUE(world.has_relation<RqChild>(source, parent));
            EXPECT_EQ(world.remove_relation<RqChild>(source, parent), ecs::EStatus::Ok);
            EXPECT_TRUE(world.has_relation<RqChild>(source, parent));
        });
    EXPECT_EQ(during, 1);
    EXPECT_FALSE(world.has_relation<RqChild>(child, parent));

    ASSERT_EQ(world.add_relation<RqLikes>(child, parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(parent), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::RelationTo<RqLikes>>(parent).count(), 0u);
    ecs::Entity recycled{};

    for (int i = 0; i < 8; ++i)
    {
        recycled = world.create();

        if (recycled.index == parent.index)
        {
            break;
        }
    }

    if (recycled.index == parent.index)
    {
        const ecs::Entity fresh = world.create();
        ASSERT_EQ(world.add_relation<RqLikes>(fresh, recycled), ecs::EStatus::Ok);
        EXPECT_EQ(world.query<ecs::RelationTo<RqLikes>>(parent).count(), 0u);
        EXPECT_EQ(world.query<ecs::RelationTo<RqLikes>>(recycled).count(), 1u);
    }
}

TEST(RelationQuery, WildcardVisitsEachSourceOnce)
{
    ecs::World world = make_child_world();
    const ecs::Entity first = world.create();
    const ecs::Entity second = world.create();
    const ecs::Entity third = world.create();
    const ecs::Entity target_a = world.create();
    const ecs::Entity target_b = world.create();
    ASSERT_EQ(world.add<RqPos>(first, RqPos{1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<RqPos>(third, RqPos{3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqLikes>(second, target_b), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqLikes>(second, target_a), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqLikes>(first, target_a), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqLikes>(third, target_b), ecs::EStatus::Ok);

    std::vector<ecs::EntityIndex> manual;
    ecs::EntityIndex last = 0;
    bool seen = false;
    world.each_relation<RqLikes>(
        [&](ecs::Entity source, ecs::Entity)
        {
            if (!seen || source.index != last)
            {
                manual.push_back(source.index);
                last = source.index;
                seen = true;
            }
        });
    std::vector<ecs::EntityIndex> queried;
    world.query<ecs::RelationAny<RqLikes>>().each(
        [&](ecs::Entity source)
        {
            queried.push_back(source.index);
        });
    EXPECT_EQ(queried, manual);
    EXPECT_EQ(queried.size(), 3u);
    std::vector<ecs::EntityIndex> with_pos;
    world.query<const RqPos, ecs::RelationAny<RqLikes>>().each(
        [&](ecs::Entity source, const RqPos&)
        {
            with_pos.push_back(source.index);
        });
    ASSERT_EQ(with_pos.size(), 2u);
    EXPECT_EQ(with_pos[0], first.index);
    EXPECT_EQ(with_pos[1], third.index);
    EXPECT_EQ((world.query<ecs::RelationTo<RqLikes>, ecs::RelationAny<RqOther>>(target_a).count()),
              0u);
    ASSERT_EQ(world.add_relation<RqOther>(first, target_b), ecs::EStatus::Ok);
    std::vector<ecs::EntityIndex> both;
    world.query<ecs::RelationTo<RqLikes>, ecs::RelationAny<RqOther>>(target_a).each(
        [&](ecs::Entity source)
        {
            both.push_back(source.index);
        });
    ASSERT_EQ(both.size(), 1u);
    EXPECT_EQ(both[0], first.index);
}

TEST(RelationQuery, CommandBufferHidesRemovalFromLaterPhase)
{
    ecs::World world = make_world();
    ASSERT_EQ(world.register_relation<RqChild>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<EarlyRemove>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<UpdateQuery>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    EarlyRemove::parent = world.create();
    EarlyRemove::child = world.create();
    UpdateQuery::parent = EarlyRemove::parent;
    ASSERT_EQ(world.add_relation<RqChild>(EarlyRemove::child, EarlyRemove::parent),
              ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(UpdateQuery::seen, 0);
    EXPECT_FALSE(world.has_relation<RqChild>(EarlyRemove::child, EarlyRemove::parent));
}

TEST(RelationQuery, DestroyedTargetIsAbsentNextPhase)
{
    ecs::World world = make_world();
    ASSERT_EQ(world.register_relation<RqChild>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<EarlyDestroy>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<UpdateQuery>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    EarlyDestroy::parent = world.create();
    const ecs::Entity child = world.create();
    UpdateQuery::parent = EarlyDestroy::parent;
    ASSERT_EQ(world.add_relation<RqChild>(child, EarlyDestroy::parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(UpdateQuery::seen, 0);
    EXPECT_FALSE(world.alive(child));
    EXPECT_FALSE(world.alive(EarlyDestroy::parent));
}

TEST(RelationQuery, SchedulerOrdersWriterBeforeQuery)
{
    auto run = [](std::uint32_t threads) -> std::pair<int, std::uint64_t>
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        ecs::World world{config};
        EXPECT_EQ(world.register_relation<RqWeight>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<RelReader>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<RelWriter>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        RelWriter::source = world.create();
        RelWriter::target = world.create();
        RelReader::target = RelWriter::target;
        RelReader::seen = 0;
        EXPECT_EQ(world.add_relation<RqWeight>(RelWriter::source, RelWriter::target, RqWeight{2}),
                  ecs::EStatus::Ok);
        EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        const int seen = RelReader::seen;
        const std::uint64_t hash = world.state_hash();
        return {seen, hash};
    };
    const auto one = run(1);
    const auto many = run(4);
    EXPECT_EQ(one.first, 3);
    EXPECT_EQ(many.first, 3);
    EXPECT_EQ(one.second, many.second);

    ecs::WorldConfig strict{};
    strict.strict_unspecified_conflicts = true;
    ecs::World conflict{strict};
    ASSERT_EQ(conflict.register_relation<RqWeight>(), ecs::EStatus::Ok);
    ASSERT_EQ(conflict.register_system<RelWriter>(), ecs::EStatus::Ok);
    ASSERT_EQ(conflict.register_system<RelReader>(), ecs::EStatus::Ok);
    EXPECT_EQ(conflict.build(), ecs::EStatus::AccessConflict);
    ASSERT_NE(conflict.last_error(), nullptr);
    const std::string msg{conflict.last_error()};
    EXPECT_NE(msg.find("ARelQueryWrite"), std::string::npos);
    EXPECT_NE(msg.find("BRelQueryRead"), std::string::npos);
    EXPECT_NE(msg.find("RqWeight"), std::string::npos);
    EXPECT_NE(msg.find("conflict on"), std::string::npos);
}

TEST(RelationQuery, ParallelReadersMatchAcrossThreadCounts)
{
    auto run = [](std::uint32_t threads) -> std::uint64_t
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        ecs::World world{config};
        EXPECT_EQ(world.register_component<RqPos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<RqVel>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<RqChild>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<PosReader>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<VelReader>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        PosReader::parent = world.create();
        VelReader::parent = PosReader::parent;

        for (int i = 0; i < 32; ++i)
        {
            const ecs::Entity child = world.create();
            EXPECT_EQ(world.add<RqPos>(child, RqPos{i}), ecs::EStatus::Ok);
            EXPECT_EQ(world.add<RqVel>(child, RqVel{i}), ecs::EStatus::Ok);
            EXPECT_EQ(world.add_relation<RqChild>(child, PosReader::parent), ecs::EStatus::Ok);
        }

        EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        return world.state_hash();
    };
    EXPECT_EQ(run(1), run(4));
}

TEST(RelationQuery, UndeclaredReadDoesNotIterate)
{
    ecs::World world = make_world();
    ASSERT_EQ(world.register_relation<RqChild>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<UndeclaredQuery>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    UndeclaredQuery::parent = world.create();
    const ecs::Entity child = world.create();
    ASSERT_EQ(world.add_relation<RqChild>(child, UndeclaredQuery::parent), ecs::EStatus::Ok);
    UndeclaredQuery::seen = 0;
    EXPECT_EQ(world.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(UndeclaredQuery::seen, 0);
    EXPECT_NE(std::string(world.last_error()).find("read"), std::string::npos);
    EXPECT_NE(std::string(world.last_error()).find("RqChild"), std::string::npos);
}

TEST(RelationQuery, SharedSignatureKeepsRelationsApart)
{
    ecs::World world = make_child_world();
    const ecs::Entity parent = world.create();
    const ecs::Entity child = world.create();
    const ecs::Entity fan = world.create();
    ASSERT_EQ(world.add<RqPos>(child, RqPos{1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<RqPos>(fan, RqPos{2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqChild>(child, parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<RqLikes>(fan, parent), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<RqPos>().count(), 2u);
    auto sources = [&](auto query)
    {
        std::vector<ecs::EntityIndex> out;
        query.each(
            [&](ecs::Entity source, const RqPos&)
            {
                out.push_back(source.index);
            });
        return out;
    };

    for (int round = 0; round < 2; ++round)
    {
        EXPECT_EQ(sources(world.query<const RqPos, ecs::RelationTo<RqChild>>(parent)),
                  std::vector<ecs::EntityIndex>{child.index});
        EXPECT_EQ(sources(world.query<const RqPos, ecs::RelationTo<RqLikes>>(parent)),
                  std::vector<ecs::EntityIndex>{fan.index});
        EXPECT_EQ(sources(world.query<const RqPos, ecs::RelationAny<RqChild>>()),
                  std::vector<ecs::EntityIndex>{child.index});
    }
}

TEST(RelationQuery, SingletonAndUnregisteredMatchNothing)
{
    ecs::World world = make_child_world();
    const ecs::Entity parent = world.create();
    const ecs::Entity child = world.create();
    ASSERT_EQ(world.add_relation<RqChild>(child, parent), ecs::EStatus::Ok);
    EXPECT_EQ((world.query<RqClock, ecs::RelationTo<RqChild>>(parent).count()), 0u);
    EXPECT_EQ(world.last_status(), ecs::EStatus::IsSingleton);
    struct RqMissing
    {
    };
    EXPECT_EQ(world.query<ecs::RelationTo<RqMissing>>(parent).count(), 0u);
    EXPECT_EQ(world.query<ecs::RelationAny<RqMissing>>().count(), 0u);
}

struct RqCrossSystem
{
    static constexpr const char* ecs_name = "RqCrossSystem";
    using Reads = ecs::Reads<RqChild>;
    static ecs::World* other;
    static ecs::Entity parent;
    static int seen;
    static std::size_t counted;

    void update(ecs::SystemContext&)
    {
        counted = other->query<ecs::RelationTo<RqChild>>(parent).count();
        seen = 0;
        other->query<ecs::RelationTo<RqChild>>(parent).each(
            [&](ecs::Entity)
            {
                ++seen;
            });
    }
};

ecs::World* RqCrossSystem::other = nullptr;
ecs::Entity RqCrossSystem::parent{};
int RqCrossSystem::seen = 0;
std::size_t RqCrossSystem::counted = 0;

TEST(RelationQuery, CrossWorldCountReadsEachDoesNot)
{
    ecs::World runner = make_world();
    ecs::World other = make_child_world();
    ASSERT_EQ(runner.register_system<RqCrossSystem>(), ecs::EStatus::Ok);
    ASSERT_EQ(runner.build(), ecs::EStatus::Ok);
    const ecs::Entity parent = other.create();
    const ecs::Entity child = other.create();
    ASSERT_EQ(other.add_relation<RqChild>(child, parent), ecs::EStatus::Ok);
    RqCrossSystem::other = &other;
    RqCrossSystem::parent = parent;
    RqCrossSystem::seen = 0;
    RqCrossSystem::counted = 0;
    EXPECT_EQ(runner.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(RqCrossSystem::counted, 1u);
    EXPECT_EQ(RqCrossSystem::seen, 0);
    EXPECT_NE(std::string(runner.last_error()).find("cross-world"), std::string::npos);
}

struct RqWeightBump
{
    static constexpr const char* ecs_name = "RqWeightBump";
    using Writes = ecs::Writes<RqWeight>;
    static ecs::Entity target;

    void update(ecs::SystemContext& ctx)
    {
        ctx.world().query<ecs::RelationTo<RqWeight>>(target).each(
            [](RqWeight& weight)
            {
                weight.value += 1;
            });
    }
};

struct RqHeatBump
{
    static constexpr const char* ecs_name = "RqHeatBump";
    using Writes = ecs::Writes<RqHeat>;
    static ecs::Entity target;

    void update(ecs::SystemContext& ctx)
    {
        ecs::World& world = ctx.world();
        std::vector<ecs::Entity> sources;
        world.each_relation_to<RqHeat>(target,
                                       [&](ecs::Entity source)
                                       {
                                           sources.push_back(source);
                                       });

        for (const ecs::Entity source : sources)
        {
            RqHeat heat = *world.get_relation<RqHeat>(source, target);
            heat.value += 2;
            static_cast<void>(world.set_relation<RqHeat>(source, target, heat));
        }
    }
};

ecs::Entity RqWeightBump::target{};
ecs::Entity RqHeatBump::target{};

// One system writes through the term, the other through set_relation. Both fire
// OnRelationModified from a wave worker.
TEST(RelationQuery, DisjointRelationWritersShareAWave)
{
    auto run = [](std::uint32_t threads) -> std::uint64_t
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        ecs::World world{config};
        EXPECT_EQ(world.register_relation<RqWeight>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<RqHeat>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<RqWeightBump>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<RqHeatBump>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        int weight_events = 0;
        int heat_events = 0;
        EXPECT_TRUE(world
                        .observer<ecs::OnRelationModified<RqWeight>>(
                            [&](ecs::Entity, ecs::Entity)
                            {
                                ++weight_events;
                            })
                        .has_value());
        EXPECT_TRUE(world
                        .observer<ecs::OnRelationModified<RqHeat>>(
                            [&](ecs::Entity, ecs::Entity)
                            {
                                ++heat_events;
                            })
                        .has_value());
        const ecs::Entity target = world.create();
        RqWeightBump::target = target;
        RqHeatBump::target = target;

        for (int i = 0; i < 64; ++i)
        {
            const ecs::Entity source = world.create();
            EXPECT_EQ(world.add_relation<RqWeight>(source, target, RqWeight{i}), ecs::EStatus::Ok);
            EXPECT_EQ(world.add_relation<RqHeat>(source, target, RqHeat{i}), ecs::EStatus::Ok);
        }

        EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        EXPECT_EQ(weight_events, 64);
        EXPECT_EQ(heat_events, 64);
        int weight_sum = 0;
        int heat_sum = 0;
        world.query<ecs::RelationTo<const RqWeight>>(target).each(
            [&](const RqWeight& weight)
            {
                weight_sum += weight.value;
            });
        world.query<ecs::RelationTo<const RqHeat>>(target).each(
            [&](const RqHeat& heat)
            {
                heat_sum += heat.value;
            });
        EXPECT_EQ(weight_sum, 2016 + 64);
        EXPECT_EQ(heat_sum, 2016 + 128);
        return world.state_hash();
    };
    EXPECT_EQ(run(1), run(4));
}

TEST(RelationQuery, DestroyInsideEachIsDeferred)
{
    ecs::World world = make_child_world();
    const ecs::Entity parent = world.create();
    std::vector<ecs::Entity> children;

    for (int i = 0; i < 4; ++i)
    {
        children.push_back(world.create());
        ASSERT_EQ(world.add<RqPos>(children.back(), RqPos{i}), ecs::EStatus::Ok);
        ASSERT_EQ(world.add_relation<RqChild>(children.back(), parent), ecs::EStatus::Ok);
    }

    const ecs::Entity bare = world.create();
    ASSERT_EQ(world.add_relation<RqChild>(bare, parent), ecs::EStatus::Ok);
    std::vector<ecs::EntityIndex> seen;
    world.query<const RqPos, ecs::RelationTo<RqChild>>(parent).each(
        [&](ecs::Entity source, const RqPos&)
        {
            seen.push_back(source.index);

            for (const ecs::Entity child : children)
            {
                if (child != source && world.alive(child))
                {
                    EXPECT_EQ(world.destroy(child), ecs::EStatus::Ok);
                }
            }

            EXPECT_TRUE(world.alive(children.back()));
        });
    ASSERT_EQ(seen.size(), 4u);

    for (const ecs::Entity child : children)
    {
        EXPECT_FALSE(world.alive(child));
    }

    EXPECT_EQ(world.query<ecs::RelationTo<RqChild>>(parent).count(), 1u);
}
