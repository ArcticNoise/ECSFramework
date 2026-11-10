#include <ecs/OnRelationAdded.hpp>
#include <ecs/OnRelationModified.hpp>
#include <ecs/OnRelationRemoved.hpp>
#include <ecs/OnRemoved.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <vector>

struct RelPos
{
    int value;
};
ECS_COMPONENT(RelPos);

struct Likes
{
};
ECS_RELATION(Likes);

struct ChildOf
{
};
ECS_RELATION_CHILD(ChildOf);

struct Follows
{
};
ECS_RELATION(Follows);

namespace
{
    ecs::World make_world(std::uint32_t threads = 1)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        ecs::World world{config};
        EXPECT_EQ(world.register_component<RelPos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<Likes>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<ChildOf>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<Follows>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        return world;
    }

    struct Pair
    {
        ecs::Entity source{};
        ecs::Entity target{};
    };

    std::vector<Pair> pairs_of(ecs::World& world)
    {
        std::vector<Pair> out;
        world.each_relation<Likes>(
            [&](ecs::Entity source, ecs::Entity target)
            {
                out.push_back(Pair{source, target});
            });
        world.each_relation<ChildOf>(
            [&](ecs::Entity source, ecs::Entity target)
            {
                out.push_back(Pair{source, target});
            });
        world.each_relation<Follows>(
            [&](ecs::Entity source, ecs::Entity target)
            {
                out.push_back(Pair{source, target});
            });
        return out;
    }

    struct RelSpawn
    {
        ECS_SYSTEM(RelSpawn, ecs::EPhase::Update);
        using Writes = ecs::Writes<ChildOf>;
        static ecs::Entity child;
        static ecs::Entity parent;
        static bool destroy_first;

        void update(ecs::SystemContext& ctx)
        {
            if (destroy_first)
            {
                static_cast<void>(ctx.destroy(parent));
                static_cast<void>(ctx.add_relation<ChildOf>(child, parent));
                return;
            }

            static_cast<void>(ctx.add_relation<ChildOf>(child, parent));
            static_cast<void>(ctx.destroy(parent));
        }
    };

    ecs::Entity RelSpawn::child{};
    ecs::Entity RelSpawn::parent{};
    bool RelSpawn::destroy_first = false;

    struct RelWaveA
    {
        ECS_SYSTEM_NAME(RelWaveA);
        using Writes = ecs::Writes<Likes>;
        static ecs::Entity left;
        static ecs::Entity right;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.add_relation<Likes>(left, right));
        }
    };

    struct RelWaveB
    {
        ECS_SYSTEM_NAME(RelWaveB);
        using Writes = ecs::Writes<Follows>;
        static ecs::Entity left;
        static ecs::Entity right;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.add_relation<Follows>(left, right));
        }
    };

    ecs::Entity RelWaveA::left{};
    ecs::Entity RelWaveA::right{};
    ecs::Entity RelWaveB::left{};
    ecs::Entity RelWaveB::right{};

    struct RelForeign
    {
        ECS_SYSTEM_NAME(RelForeign);
        static ecs::World* other;
        static ecs::Entity source;
        static ecs::Entity target;
        static int seen;
        static ecs::EStatus add_status;

        void update(ecs::SystemContext&)
        {
            if (other == nullptr)
            {
                return;
            }

            other->each_relation<Likes>(
                [&](ecs::Entity, ecs::Entity)
                {
                    ++seen;
                });
            add_status = other->add_relation<Likes>(source, target);
        }
    };

    ecs::World* RelForeign::other = nullptr;
    ecs::Entity RelForeign::source{};
    ecs::Entity RelForeign::target{};
    int RelForeign::seen = 0;
    ecs::EStatus RelForeign::add_status = ecs::EStatus::Ok;
} // namespace

TEST(Relations, EmptyAndUnregisteredAreNoops)
{
    ecs::World world;
    EXPECT_EQ(world.register_relation<Likes>(), ecs::EStatus::Ok);
    EXPECT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    EXPECT_FALSE(world.has_relation<Likes>(entity, entity));
    EXPECT_TRUE(world.relation_target<Likes>(entity).is_null());
    int visits = 0;
    world.each_relation<Likes>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++visits;
        });
    EXPECT_EQ(visits, 0);
    EXPECT_EQ(world.add_relation<ChildOf>(entity, entity), ecs::EStatus::InvalidComponent);
}

TEST(Relations, RegisterAfterBuildIsRejected)
{
    ecs::World world;
    EXPECT_EQ(world.build(), ecs::EStatus::Ok);
    EXPECT_EQ(world.register_relation<Likes>(), ecs::EStatus::WorldNotBuilt);
}

TEST(Relations, DuplicateNameRejected)
{
    ecs::World world;
    EXPECT_EQ(world.register_relation<Likes>(), ecs::EStatus::Ok);
    EXPECT_EQ(world.register_relation<Likes>(), ecs::EStatus::DuplicateRegistration);
}

TEST(Relations, PairsQueryInEntityOrder)
{
    ecs::World world = make_world();
    const ecs::Entity a = world.create();
    const ecs::Entity b = world.create();
    const ecs::Entity c = world.create();
    ASSERT_EQ(world.add_relation<Likes>(c, a), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<Likes>(a, c), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<Likes>(a, b), ecs::EStatus::Ok);
    EXPECT_EQ(world.add_relation<Likes>(a, b), ecs::EStatus::AlreadyExists);
    EXPECT_TRUE(world.has_relation<Likes>(a, b));
    EXPECT_EQ(world.relation_target<Likes>(a), b);

    std::vector<ecs::Entity> targets;
    world.each_relation_from<Likes>(a,
                                    [&](ecs::Entity target)
                                    {
                                        targets.push_back(target);
                                    });
    ASSERT_EQ(targets.size(), 2u);
    EXPECT_EQ(targets[0], b);
    EXPECT_EQ(targets[1], c);

    std::vector<ecs::Entity> sources;
    world.each_relation_to<Likes>(a,
                                  [&](ecs::Entity source)
                                  {
                                      sources.push_back(source);
                                  });
    ASSERT_EQ(sources.size(), 1u);
    EXPECT_EQ(sources[0], c);
    EXPECT_EQ(world.remove_relation<Likes>(a, b), ecs::EStatus::Ok);
    EXPECT_FALSE(world.has_relation<Likes>(a, b));
    EXPECT_EQ(world.remove_relation<Likes>(a, b), ecs::EStatus::NotFound);
}

TEST(Relations, StaleAndNullRejected)
{
    ecs::World world = make_world();
    const ecs::Entity live = world.create();
    ecs::Entity stale = world.create();
    ASSERT_EQ(world.destroy(stale), ecs::EStatus::Ok);
    EXPECT_EQ(world.add_relation<Likes>(stale, live), ecs::EStatus::InvalidEntity);
    EXPECT_EQ(world.add_relation<Likes>(live, ecs::kNullEntity), ecs::EStatus::InvalidEntity);
    EXPECT_FALSE(world.has_relation<Likes>(stale, live));
}

TEST(Relations, RemoveLinkDropsPairsWhenTargetDies)
{
    ecs::World world = make_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add<RelPos>(source, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<Likes>(source, target), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(target), ecs::EStatus::Ok);
    EXPECT_FALSE(world.alive(target));
    EXPECT_TRUE(world.alive(source));
    EXPECT_FALSE(world.has_relation<Likes>(source, target));
    int incoming = 0;
    world.each_relation_to<Likes>(target,
                                  [&](ecs::Entity)
                                  {
                                      ++incoming;
                                  });
    EXPECT_EQ(incoming, 0);
    EXPECT_EQ(world.get<RelPos>(source)->value, 1);
}

TEST(Relations, RecycledIndexDoesNotSeeOldPair)
{
    ecs::World world = make_world();
    const ecs::Entity keep = world.create();
    ecs::Entity recycled = world.create();
    ASSERT_EQ(world.add_relation<Likes>(recycled, keep), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(recycled), ecs::EStatus::Ok);
    const ecs::Entity again = world.create();
    EXPECT_EQ(again.index, recycled.index);
    EXPECT_FALSE(world.has_relation<Likes>(again, keep));
    int sources = 0;
    world.each_relation_to<Likes>(keep,
                                  [&](ecs::Entity)
                                  {
                                      ++sources;
                                  });
    EXPECT_EQ(sources, 0);
}

TEST(Relations, DestroySourceRemovesHierarchyAndCycles)
{
    ecs::World world = make_world();
    const ecs::Entity parent = world.create();
    const ecs::Entity child = world.create();
    const ecs::Entity grand = world.create();
    ASSERT_EQ(world.add_relation<ChildOf>(child, parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<ChildOf>(grand, child), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(parent), ecs::EStatus::Ok);
    EXPECT_FALSE(world.alive(parent));
    EXPECT_FALSE(world.alive(child));
    EXPECT_FALSE(world.alive(grand));
    EXPECT_TRUE(pairs_of(world).empty());

    ecs::World cycle = make_world();
    const ecs::Entity left = cycle.create();
    const ecs::Entity right = cycle.create();
    ASSERT_EQ(cycle.add_relation<ChildOf>(left, right), ecs::EStatus::Ok);
    ASSERT_EQ(cycle.add_relation<ChildOf>(right, left), ecs::EStatus::Ok);
    ASSERT_EQ(cycle.destroy(left), ecs::EStatus::Ok);
    EXPECT_FALSE(cycle.alive(left));
    EXPECT_FALSE(cycle.alive(right));
    EXPECT_TRUE(pairs_of(cycle).empty());
}

TEST(Relations, ChildrenDestroyedInEntityOrder)
{
    ecs::World world = make_world();
    const ecs::Entity parent = world.create();
    const ecs::Entity first = world.create();
    const ecs::Entity second = world.create();
    ASSERT_EQ(world.add<RelPos>(parent, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<RelPos>(first, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<RelPos>(second, {3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<ChildOf>(second, parent), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<ChildOf>(first, parent), ecs::EStatus::Ok);
    std::vector<ecs::Entity> removed;
    ASSERT_TRUE(world
                    .observer<ecs::OnRemoved<RelPos>>(
                        [&](ecs::Entity entity, const RelPos&)
                        {
                            removed.push_back(entity);
                        })
                    .has_value());
    ASSERT_EQ(world.destroy(parent), ecs::EStatus::Ok);
    ASSERT_EQ(removed.size(), 3u);
    EXPECT_EQ(removed[0], first);
    EXPECT_EQ(removed[1], second);
    EXPECT_EQ(removed[2], parent);
}

TEST(Relations, ExclusiveReplaceFiresRemovedThenModified)
{
    ecs::World world = make_world();
    const ecs::Entity child = world.create();
    const ecs::Entity first = world.create();
    const ecs::Entity second = world.create();
    std::vector<std::pair<char, ecs::Entity>> events;
    ASSERT_TRUE(world
                    .observer<ecs::OnRelationAdded<ChildOf>>(
                        [&](ecs::Entity, ecs::Entity target)
                        {
                            events.push_back({'A', target});
                        })
                    .has_value());
    ASSERT_TRUE(world
                    .observer<ecs::OnRelationRemoved<ChildOf>>(
                        [&](ecs::Entity, ecs::Entity target)
                        {
                            events.push_back({'R', target});
                        })
                    .has_value());
    ASSERT_TRUE(world
                    .observer<ecs::OnRelationModified<ChildOf>>(
                        [&](ecs::Entity, ecs::Entity target)
                        {
                            events.push_back({'M', target});
                        })
                    .has_value());
    ASSERT_EQ(world.add_relation<ChildOf>(child, first), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<ChildOf>(child, second), ecs::EStatus::Ok);
    EXPECT_FALSE(world.has_relation<ChildOf>(child, first));
    EXPECT_TRUE(world.has_relation<ChildOf>(child, second));
    EXPECT_EQ(world.relation_target<ChildOf>(child), second);
    ASSERT_EQ(events.size(), 3u);
    EXPECT_EQ(events[0].first, 'A');
    EXPECT_EQ(events[0].second, first);
    EXPECT_EQ(events[1].first, 'R');
    EXPECT_EQ(events[1].second, first);
    EXPECT_EQ(events[2].first, 'M');
    EXPECT_EQ(events[2].second, second);
}

TEST(Relations, AddedAndChangedClearOnSuccessfulUpdate)
{
    ecs::World world = make_world();
    const ecs::Entity source = world.create();
    const ecs::Entity first = world.create();
    const ecs::Entity second = world.create();
    ASSERT_EQ(world.add_relation<ChildOf>(source, first), ecs::EStatus::Ok);
    int added = 0;
    int changed = 0;
    world.each_relation_added<ChildOf>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++added;
        });
    world.each_relation_changed<ChildOf>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++changed;
        });
    EXPECT_EQ(added, 1);
    EXPECT_EQ(changed, 0);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    added = 0;
    world.each_relation_added<ChildOf>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++added;
        });
    EXPECT_EQ(added, 0);
    ASSERT_EQ(world.add_relation<ChildOf>(source, second), ecs::EStatus::Ok);
    added = 0;
    changed = 0;
    world.each_relation_added<ChildOf>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++added;
        });
    world.each_relation_changed<ChildOf>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++changed;
        });
    EXPECT_EQ(added, 0);
    EXPECT_EQ(changed, 1);
}

TEST(Relations, HashIgnoresEmptyRelationStore)
{
    ecs::WorldConfig config{};
    ecs::World plain{config};
    ecs::World linked{config};
    ASSERT_EQ(plain.register_component<RelPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(linked.register_component<RelPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(linked.register_relation<Likes>(), ecs::EStatus::Ok);
    ASSERT_EQ(plain.build(), ecs::EStatus::Ok);
    ASSERT_EQ(linked.build(), ecs::EStatus::Ok);
    const ecs::Entity a = plain.create();
    const ecs::Entity b = linked.create();
    ASSERT_EQ(plain.add<RelPos>(a, {4}), ecs::EStatus::Ok);
    ASSERT_EQ(linked.add<RelPos>(b, {4}), ecs::EStatus::Ok);
    EXPECT_EQ(plain.state_hash(), linked.state_hash());
    const ecs::Entity plain_other = plain.create();
    const ecs::Entity linked_other = linked.create();
    EXPECT_EQ(plain.state_hash(), linked.state_hash());
    ASSERT_EQ(linked.add_relation<Likes>(b, linked_other), ecs::EStatus::Ok);
    EXPECT_NE(plain.state_hash(), linked.state_hash());
    static_cast<void>(plain_other);
}

TEST(Relations, DeferredInsideEachAndCommandBuffer)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<RelPos>(entity, {1}), ecs::EStatus::Ok);
    world.query<RelPos>().each(
        [&](ecs::Entity current, RelPos&)
        {
            EXPECT_EQ(world.add_relation<Likes>(current, current), ecs::EStatus::Ok);
            EXPECT_FALSE(world.has_relation<Likes>(current, current));
        });
    EXPECT_TRUE(world.has_relation<Likes>(entity, entity));

    ecs::WorldConfig config{};
    config.thread_count = 1;
    ecs::World scheduled{config};
    ASSERT_EQ(scheduled.register_component<RelPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(scheduled.register_relation<ChildOf>(), ecs::EStatus::Ok);
    ASSERT_EQ(scheduled.register_system<RelSpawn>(), ecs::EStatus::Ok);
    ASSERT_EQ(scheduled.build(), ecs::EStatus::Ok);
    RelSpawn::destroy_first = false;
    RelSpawn::parent = scheduled.create();
    RelSpawn::child = scheduled.create();
    ASSERT_EQ(scheduled.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FALSE(scheduled.alive(RelSpawn::parent));
    EXPECT_FALSE(scheduled.alive(RelSpawn::child));
}

TEST(Relations, DestroyBeforeAddLeavesChildAlive)
{
    ecs::WorldConfig config{};
    config.thread_count = 1;
    ecs::World world{config};
    ASSERT_EQ(world.register_relation<ChildOf>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<RelSpawn>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    RelSpawn::destroy_first = true;
    RelSpawn::parent = world.create();
    RelSpawn::child = world.create();
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FALSE(world.alive(RelSpawn::parent));
    EXPECT_TRUE(world.alive(RelSpawn::child));
    EXPECT_FALSE(world.has_relation<ChildOf>(RelSpawn::child, RelSpawn::parent));
}

TEST(Relations, ParallelWavesMatchAcrossThreadCounts)
{
    auto run = [](std::uint32_t threads)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        ecs::World world{config};
        EXPECT_EQ(world.register_component<RelPos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<Likes>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<Follows>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<RelWaveA>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<RelWaveB>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        RelWaveA::left = world.create();
        RelWaveA::right = world.create();
        RelWaveB::left = world.create();
        RelWaveB::right = world.create();
        EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        return world.state_hash();
    };

    EXPECT_EQ(run(1), run(4));
}

TEST(Relations, CrossWorldMutationIsRejected)
{
    ecs::WorldConfig config{};
    config.thread_count = 1;
    ecs::World home{config};
    ecs::World other{config};
    ASSERT_EQ(home.register_relation<Likes>(), ecs::EStatus::Ok);
    ASSERT_EQ(other.register_relation<Likes>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.register_system<RelForeign>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.build(), ecs::EStatus::Ok);
    ASSERT_EQ(other.build(), ecs::EStatus::Ok);
    RelForeign::other = &other;
    RelForeign::source = other.create();
    RelForeign::target = other.create();
    ASSERT_EQ(other.add_relation<Likes>(RelForeign::source, RelForeign::target), ecs::EStatus::Ok);
    RelForeign::seen = 0;
    RelForeign::add_status = ecs::EStatus::Ok;
    EXPECT_EQ(home.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(RelForeign::seen, 1);
    EXPECT_EQ(RelForeign::add_status, ecs::EStatus::AccessConflict);
    int links = 0;
    other.each_relation<Likes>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++links;
        });
    EXPECT_EQ(links, 1);
}

TEST(Relations, DeepRelationObserversDoNotGrowTheStack)
{
    ecs::World world = make_world();
    constexpr int count = 40000;
    std::vector<ecs::Entity> targets;
    targets.reserve(static_cast<std::size_t>(count));

    for (int i = 0; i < count; ++i)
    {
        targets.push_back(world.create());
    }

    const ecs::Entity source = world.create();
    int depth = 0;
    ASSERT_TRUE(world
                    .observer<ecs::OnRelationAdded<Likes>>(
                        [&](ecs::Entity from, ecs::Entity)
                        {
                            if (depth + 1 < count)
                            {
                                const int next = ++depth;
                                EXPECT_EQ(world.add_relation<Likes>(
                                              from,
                                              targets[static_cast<std::size_t>(next)]),
                                          ecs::EStatus::Ok);
                            }
                        })
                    .has_value());
    EXPECT_EQ(world.add_relation<Likes>(source, targets.front()), ecs::EStatus::Ok);
    EXPECT_EQ(depth, count - 1);
    int seen = 0;
    world.each_relation_from<Likes>(source,
                                    [&](ecs::Entity)
                                    {
                                        ++seen;
                                    });
    EXPECT_EQ(seen, count);
}

TEST(Relations, SelfLinkIsReportedByBothWalks)
{
    ecs::World world = make_world();
    const ecs::Entity self = world.create();
    ASSERT_EQ(world.add_relation<Likes>(self, self), ecs::EStatus::Ok);
    EXPECT_TRUE(world.has_relation<Likes>(self, self));
    int from = 0;
    int to = 0;
    world.each_relation_from<Likes>(self,
                                    [&](ecs::Entity target)
                                    {
                                        ++from;
                                        EXPECT_EQ(target, self);
                                    });
    world.each_relation_to<Likes>(self,
                                  [&](ecs::Entity source)
                                  {
                                      ++to;
                                      EXPECT_EQ(source, self);
                                  });
    EXPECT_EQ(from, 1);
    EXPECT_EQ(to, 1);
}

TEST(Relations, FanOutRemoveKeepsRemainingTargets)
{
    ecs::World world = make_world();
    const ecs::Entity source = world.create();
    std::vector<ecs::Entity> targets;

    for (int i = 0; i < 5; ++i)
    {
        targets.push_back(world.create());
        ASSERT_EQ(world.add_relation<Likes>(source, targets.back()), ecs::EStatus::Ok);
    }

    ASSERT_EQ(world.remove_relation<Likes>(source, targets.front()), ecs::EStatus::Ok);
    EXPECT_FALSE(world.has_relation<Likes>(source, targets.front()));
    int seen = 0;
    world.each_relation_from<Likes>(source,
                                    [&](ecs::Entity)
                                    {
                                        ++seen;
                                    });
    EXPECT_EQ(seen, 4);

    for (std::size_t i = 1; i < targets.size(); ++i)
    {
        EXPECT_TRUE(world.has_relation<Likes>(source, targets[i]));
    }
}

TEST(Relations, QueuedCallbackRunsAfterEndpointDestroyed)
{
    ecs::World world = make_world();
    const ecs::Entity source = world.create();
    const ecs::Entity first = world.create();
    const ecs::Entity second = world.create();
    int calls = 0;
    bool saw_dead_target = false;
    ASSERT_TRUE(world
                    .observer<ecs::OnRelationAdded<Likes>>(
                        [&](ecs::Entity from, ecs::Entity target)
                        {
                            ++calls;

                            if (calls == 1)
                            {
                                EXPECT_EQ(world.add_relation<Likes>(from, second),
                                          ecs::EStatus::Ok);
                                EXPECT_EQ(world.destroy(second), ecs::EStatus::Ok);
                            }

                            if (target == second)
                            {
                                saw_dead_target = !world.alive(target);
                            }
                        })
                    .has_value());
    EXPECT_EQ(world.add_relation<Likes>(source, first), ecs::EStatus::Ok);
    EXPECT_EQ(calls, 2);
    EXPECT_TRUE(saw_dead_target);
    EXPECT_TRUE(world.alive(source));
    EXPECT_FALSE(world.alive(second));
}
