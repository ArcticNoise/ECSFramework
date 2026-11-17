#include "testing.hpp"

#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <utility>
#include <vector>

struct WatchPos
{
    float x;
};
ECS_COMPONENT(WatchPos);

struct WatchVel
{
    float x;
};
ECS_COMPONENT(WatchVel);

struct WatchHit
{
    int dmg;
};
ECS_COMPONENT_ONEFRAME(WatchHit);

struct WatchClock
{
    float dt;
};
ECS_COMPONENT_SINGLETON(WatchClock);

struct WatchUnregistered
{
    int v;
};
ECS_COMPONENT(WatchUnregistered);

struct WatchTag
{
    int v;
};
ECS_COMPONENT(WatchTag);

struct WatchProbe
{
    int* destroyed = nullptr;

    WatchProbe() = default;
    explicit WatchProbe(int* counter)
        : destroyed(counter)
    {
    }

    WatchProbe(const WatchProbe&) = default;
    WatchProbe& operator=(const WatchProbe&) = default;

    ~WatchProbe()
    {
        if (destroyed != nullptr)
        {
            ++*destroyed;
        }
    }

    template <typename T>
    void operator()(ecs::Entity, const T&) const
    {
    }
};

static ecs::World make_world(std::uint32_t threads = 1,
                             std::uint32_t chunk_bytes = 16 * 1024,
                             bool build_now = true)
{
    ecs::WorldConfig config;
    config.thread_count = threads;
    config.chunk_bytes = chunk_bytes;
    ecs::World world(config);
    EXPECT_EQ(world.register_component<WatchPos>(), ecs::EStatus::Ok);
    EXPECT_EQ(world.register_component<WatchVel>(), ecs::EStatus::Ok);
    EXPECT_EQ(world.register_component<WatchHit>(), ecs::EStatus::Ok);
    EXPECT_EQ(world.register_component<WatchClock>(), ecs::EStatus::Ok);
    EXPECT_EQ(world.register_component<WatchTag>(), ecs::EStatus::Ok);

    if (build_now)
    {
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
    }

    return world;
}

namespace
{
    struct WatchTouch
    {
        static constexpr const char* ecs_name = "WatchTouch";
        using Writes = ecs::Writes<WatchPos>;
        static ecs::Entity entity;
        static int* fires;

        void update(ecs::SystemContext& ctx)
        {
            WatchPos& pos = *ctx.world().get_mut<WatchPos>(entity);
            pos.x = 4.f;
            const auto id = ctx.observe<ecs::OnModified<WatchPos>>(entity,
                                                                   [](ecs::Entity, const WatchPos&)
                                                                   {
                                                                       ++*WatchTouch::fires;
                                                                   });
            EXPECT_TRUE(id.has_value());
        }
    };

    struct WatchTouchWide
    {
        static constexpr const char* ecs_name = "WatchTouchWide";
        using Writes = ecs::Writes<WatchPos>;
        static ecs::Entity entity;
        static int* fires;

        void update(ecs::SystemContext& ctx)
        {
            WatchPos& pos = *ctx.world().get_mut<WatchPos>(entity);
            pos.x = 5.f;
            const auto id = ctx.observe<ecs::OnModified<WatchPos>>(entity,
                                                                   [](ecs::Entity, const WatchPos&)
                                                                   {
                                                                       ++*WatchTouchWide::fires;
                                                                   });
            EXPECT_TRUE(id.has_value());
        }
    };

    struct WatchSetAfter
    {
        static constexpr const char* ecs_name = "WatchSetAfter";
        using Writes = ecs::Writes<WatchPos>;
        static ecs::Entity entity;
        static int* fires;

        void update(ecs::SystemContext& ctx)
        {
            const auto id = ctx.observe<ecs::OnModified<WatchPos>>(entity,
                                                                   [](ecs::Entity, const WatchPos&)
                                                                   {
                                                                       ++*WatchSetAfter::fires;
                                                                   });
            EXPECT_TRUE(id.has_value());
            EXPECT_EQ(ctx.world().set<WatchPos>(entity, {6.f}), ecs::EStatus::Ok);
        }
    };

    struct WatchSpawn
    {
        static constexpr const char* ecs_name = "WatchSpawn";
        using Writes = ecs::Writes<WatchPos>;
        static int* fires;
        static ecs::Entity* seen;
        static ecs::EntityObserverId* id;

        void update(ecs::SystemContext& ctx)
        {
            const ecs::Entity created = ctx.create();
            const auto watch =
                ctx.observe<ecs::OnAdded<WatchPos>>(created,
                                                    [](ecs::Entity entity, const WatchPos& pos)
                                                    {
                                                        *WatchSpawn::seen = entity;
                                                        *WatchSpawn::fires +=
                                                            static_cast<int>(pos.x);
                                                    });
            ASSERT_TRUE(watch.has_value());
            *WatchSpawn::id = watch.value();
            EXPECT_EQ(ctx.add<WatchPos>(created, {6.f}), ecs::EStatus::Ok);
        }
    };

    struct WatchSpawnDestroy
    {
        static constexpr const char* ecs_name = "WatchSpawnDestroy";
        using Writes = ecs::Writes<WatchPos>;
        static int* destroyed;
        static ecs::EntityObserverId* id;

        void update(ecs::SystemContext& ctx)
        {
            const ecs::Entity created = ctx.create();
            EXPECT_EQ(ctx.destroy(created), ecs::EStatus::Ok);
            const int before = *destroyed;
            WatchProbe probe(destroyed);
            const auto watch = ctx.observe<ecs::OnAdded<WatchPos>>(created, probe);
            EXPECT_TRUE(watch.has_value());
            *id = watch.value();
            EXPECT_EQ(*destroyed, before);
        }
    };

    struct WatchLateAdd
    {
        static constexpr const char* ecs_name = "WatchLateAdd";
        using Writes = ecs::Writes<WatchTag, WatchPos>;
        static ecs::Entity entity;
        static int* fires;

        void update(ecs::SystemContext& ctx)
        {
            EXPECT_EQ(ctx.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
            const auto id = ctx.observe<ecs::OnAdded<WatchPos>>(entity,
                                                                [](ecs::Entity, const WatchPos&)
                                                                {
                                                                    ++*WatchLateAdd::fires;
                                                                });
            EXPECT_TRUE(id.has_value());
        }
    };

    struct WatchCross
    {
        static constexpr const char* ecs_name = "WatchCross";
        using Writes = ecs::Writes<WatchPos>;
        static ecs::World* other;
        static ecs::Entity foreign;
        static int* destroyed;
        static ecs::EStatus status;

        void update(ecs::SystemContext&)
        {
            const int before = *destroyed;
            WatchProbe probe(destroyed);
            const auto id = other->observe<ecs::OnAdded<WatchPos>>(foreign, probe);
            status = id.status();
            EXPECT_EQ(*destroyed, before + 1);
        }
    };

    struct WatchFanout
    {
        static constexpr const char* ecs_name = "WatchFanout";
        using Writes = ecs::Writes<WatchTag, WatchPos>;
        static std::vector<std::pair<int, ecs::EntityIndex>>* hits;

        void update(ecs::SystemContext& ctx)
        {
            ctx.parallel_each(
                [&](ecs::Entity entity, WatchTag&)
                {
                    const auto id = ctx.observe<ecs::OnAdded<WatchPos>>(
                        entity,
                        [](ecs::Entity watched, const WatchPos&)
                        {
                            WatchFanout::hits->emplace_back(1, watched.index);
                        });
                    EXPECT_TRUE(id.has_value());
                    const auto second = ctx.observe<ecs::OnAdded<WatchPos>>(
                        entity,
                        [](ecs::Entity watched, const WatchPos& pos)
                        {
                            WatchFanout::hits->emplace_back(2 + static_cast<int>(pos.x),
                                                            watched.index);
                        });
                    EXPECT_TRUE(second.has_value());

                    if ((entity.index % 2u) == 0u)
                    {
                        EXPECT_EQ(ctx.unobserve(id.value()), ecs::EStatus::Ok);
                    }
                    else
                    {
                        EXPECT_EQ(ctx.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
                    }
                });
        }
    };

    ecs::Entity WatchTouch::entity{};
    int* WatchTouch::fires = nullptr;
    ecs::Entity WatchSetAfter::entity{};
    int* WatchSetAfter::fires = nullptr;
    ecs::Entity WatchTouchWide::entity{};
    int* WatchTouchWide::fires = nullptr;
    int* WatchSpawn::fires = nullptr;
    ecs::Entity* WatchSpawn::seen = nullptr;
    ecs::EntityObserverId* WatchSpawn::id = nullptr;
    int* WatchSpawnDestroy::destroyed = nullptr;
    ecs::EntityObserverId* WatchSpawnDestroy::id = nullptr;
    ecs::Entity WatchLateAdd::entity{};
    int* WatchLateAdd::fires = nullptr;
    ecs::World* WatchCross::other = nullptr;
    ecs::Entity WatchCross::foreign{};
    int* WatchCross::destroyed = nullptr;
    ecs::EStatus WatchCross::status = ecs::EStatus::Ok;
    std::vector<std::pair<int, ecs::EntityIndex>>* WatchFanout::hits = nullptr;
} // namespace

TEST(EntityObserver, OnlyTheWatchedEntityAndKind)
{
    ecs::World world = make_world();
    const ecs::Entity watched = world.create();
    const ecs::Entity other = world.create();
    std::vector<ecs::Entity> added;
    std::vector<ecs::Entity> modified;
    std::vector<ecs::Entity> removed;

    ASSERT_TRUE(world
                    .observe<ecs::OnAdded<WatchPos>>(watched,
                                                     [&](ecs::Entity entity, const WatchPos&)
                                                     {
                                                         added.push_back(entity);
                                                     })
                    .has_value());
    ASSERT_TRUE(world
                    .observe<ecs::OnModified<WatchPos>>(watched,
                                                        [&](ecs::Entity entity, const WatchPos&)
                                                        {
                                                            modified.push_back(entity);
                                                        })
                    .has_value());
    ASSERT_TRUE(world
                    .observe<ecs::OnRemoved<WatchPos>>(watched,
                                                       [&](ecs::Entity entity, const WatchPos&)
                                                       {
                                                           removed.push_back(entity);
                                                       })
                    .has_value());

    ASSERT_EQ(world.add<WatchVel>(watched, {1.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<WatchPos>(other, {2.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<WatchPos>(watched, {3.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<WatchPos>(other, {4.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<WatchPos>(watched, {5.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.remove<WatchPos>(other), ecs::EStatus::Ok);
    ASSERT_EQ(world.remove<WatchPos>(watched), ecs::EStatus::Ok);

    ASSERT_EQ(added.size(), 1u);
    EXPECT_EQ(added[0], watched);
    ASSERT_EQ(modified.size(), 1u);
    EXPECT_EQ(modified[0], watched);
    ASSERT_EQ(removed.size(), 1u);
    EXPECT_EQ(removed[0], watched);
}

TEST(EntityObserver, TypeWideThenEntityInRegistrationOrder)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    std::vector<int> order;

    ASSERT_TRUE(world
                    .observer<ecs::OnAdded<WatchPos>>(
                        [&](ecs::Entity, const WatchPos&)
                        {
                            order.push_back(1);
                        })
                    .has_value());
    ASSERT_TRUE(world
                    .observer<ecs::OnAdded<WatchPos>>(
                        [&](ecs::Entity, const WatchPos&)
                        {
                            order.push_back(2);
                        })
                    .has_value());
    ASSERT_TRUE(world
                    .observe<ecs::OnAdded<WatchPos>>(entity,
                                                     [&](ecs::Entity, const WatchPos&)
                                                     {
                                                         order.push_back(3);
                                                     })
                    .has_value());
    ASSERT_TRUE(world
                    .observe<ecs::OnAdded<WatchPos>>(entity,
                                                     [&](ecs::Entity, const WatchPos&)
                                                     {
                                                         order.push_back(4);
                                                     })
                    .has_value());

    ASSERT_TRUE(world
                    .observer<ecs::OnAdded<WatchPos>>(
                        [&](ecs::Entity, const WatchPos&)
                        {
                            order.push_back(5);
                        })
                    .has_value());

    ASSERT_EQ(world.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
    EXPECT_EQ(order, (std::vector<int>{1, 2, 5, 3, 4}));
}

TEST(EntityObserver, RejectsNullUnregisteredAndSingleton)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    int destroyed = 0;
    {
        WatchProbe probe(&destroyed);
        const ecs::Result<ecs::EntityObserverId> null_id =
            world.observe<ecs::OnAdded<WatchPos>>(ecs::kNullEntity, probe);
        EXPECT_EQ(null_id.status(), ecs::EStatus::InvalidEntity);
        EXPECT_FALSE(null_id.has_value());
        EXPECT_EQ(destroyed, 1);
    }

    destroyed = 0;
    {
        WatchProbe probe(&destroyed);
        const ecs::Result<ecs::EntityObserverId> missing =
            world.observe<ecs::OnAdded<WatchUnregistered>>(entity, probe);
        EXPECT_EQ(missing.status(), ecs::EStatus::InvalidComponent);
        EXPECT_EQ(destroyed, 1);
    }

    destroyed = 0;
    {
        WatchProbe probe(&destroyed);
        const ecs::Result<ecs::EntityObserverId> singleton =
            world.observe<ecs::OnModified<WatchClock>>(entity, probe);
        EXPECT_EQ(singleton.status(), ecs::EStatus::IsSingleton);
        EXPECT_EQ(destroyed, 1);
    }

    EXPECT_EQ(world.unobserve(ecs::kNullEntityObserver), ecs::EStatus::NotFound);
    const ecs::EntityObserverId stale{9, 9};
    EXPECT_EQ(world.unobserve(stale), ecs::EStatus::NotFound);
}

TEST(EntityObserver, UnobserveStopsLaterEvents)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
    int fires = 0;
    const ecs::Result<ecs::EntityObserverId> id =
        world.observe<ecs::OnModified<WatchPos>>(entity,
                                                 [&](ecs::Entity, const WatchPos&)
                                                 {
                                                     ++fires;
                                                 });
    ASSERT_TRUE(id.has_value());
    ASSERT_EQ(world.set<WatchPos>(entity, {2.f}), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 1);
    EXPECT_EQ(world.unobserve(id.value()), ecs::EStatus::Ok);
    EXPECT_EQ(world.unobserve(id.value()), ecs::EStatus::NotFound);
    ASSERT_EQ(world.set<WatchPos>(entity, {3.f}), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 1);
}

TEST(EntityObserver, CallbackCanRemoveItselfAndALaterWatch)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
    int first = 0;
    int second = 0;
    int destroyed = 0;
    ecs::EntityObserverId self;
    ecs::EntityObserverId later;
    const ecs::Result<ecs::EntityObserverId> self_id = world.observe<ecs::OnModified<WatchPos>>(
        entity,
        [&](ecs::Entity, const WatchPos&)
        {
            ++first;
            EXPECT_EQ(world.unobserve(self), ecs::EStatus::Ok);
            EXPECT_EQ(world.unobserve(later), ecs::EStatus::Ok);
        });
    ASSERT_TRUE(self_id.has_value());
    self = self_id.value();
    const ecs::Result<ecs::EntityObserverId> later_id =
        world.observe<ecs::OnModified<WatchPos>>(entity, WatchProbe{&destroyed});
    ASSERT_TRUE(later_id.has_value());
    later = later_id.value();
    const int destroyed_before = destroyed;
    ASSERT_EQ(world.set<WatchPos>(entity, {2.f}), ecs::EStatus::Ok);
    EXPECT_EQ(first, 1);
    EXPECT_EQ(second, 0);
    EXPECT_EQ(destroyed, destroyed_before + 1);
    ASSERT_EQ(world.set<WatchPos>(entity, {3.f}), ecs::EStatus::Ok);
    EXPECT_EQ(first, 1);
    EXPECT_EQ(world.unobserve(self), ecs::EStatus::NotFound);
    EXPECT_EQ(world.unobserve(later), ecs::EStatus::NotFound);
}

TEST(EntityObserver, TypeWideCallbackRemovesEntityWatchBeforeItRuns)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
    int entity_fires = 0;
    ecs::EntityObserverId watch;
    ASSERT_TRUE(world
                    .observer<ecs::OnModified<WatchPos>>(
                        [&](ecs::Entity, const WatchPos&)
                        {
                            EXPECT_EQ(world.unobserve(watch), ecs::EStatus::Ok);
                        })
                    .has_value());
    const auto id = world.observe<ecs::OnModified<WatchPos>>(entity,
                                                             [&](ecs::Entity, const WatchPos&)
                                                             {
                                                                 ++entity_fires;
                                                             });
    ASSERT_TRUE(id.has_value());
    watch = id.value();
    ASSERT_EQ(world.set<WatchPos>(entity, {2.f}), ecs::EStatus::Ok);
    EXPECT_EQ(entity_fires, 0);
}

TEST(EntityObserver, RegisteredDuringCallbackMissesThatEvent)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    int late = 0;
    ASSERT_TRUE(world
                    .observe<ecs::OnAdded<WatchPos>>(entity,
                                                     [&](ecs::Entity watched, const WatchPos&)
                                                     {
                                                         const auto inner =
                                                             world.observe<ecs::OnAdded<WatchPos>>(
                                                                 watched,
                                                                 [&](ecs::Entity, const WatchPos&)
                                                                 {
                                                                     ++late;
                                                                 });
                                                         EXPECT_TRUE(inner.has_value());
                                                     })
                    .has_value());

    ASSERT_EQ(world.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
    EXPECT_EQ(late, 0);
    ASSERT_EQ(world.remove<WatchPos>(entity), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<WatchPos>(entity, {2.f}), ecs::EStatus::Ok);
    EXPECT_EQ(late, 1);
}

TEST(EntityObserver, SameBufferSeesTheAddInEitherOrder)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<WatchTag>(entity, {1}), ecs::EStatus::Ok);
    std::vector<int> seen;

    world.query<WatchTag>().each(
        [&](ecs::Entity watched, WatchTag&)
        {
            ASSERT_TRUE(world
                            .observe<ecs::OnAdded<WatchPos>>(watched,
                                                             [&](ecs::Entity, const WatchPos& pos)
                                                             {
                                                                 seen.push_back(
                                                                     static_cast<int>(pos.x));
                                                             })
                            .has_value());
            ASSERT_EQ(world.add<WatchPos>(watched, {7.f}), ecs::EStatus::Ok);
        });

    EXPECT_EQ(seen, (std::vector<int>{7}));

    world.query<WatchTag>().each(
        [&](ecs::Entity watched, WatchTag&)
        {
            ASSERT_EQ(world.add<WatchVel>(watched, {1.f}), ecs::EStatus::Ok);
            ASSERT_TRUE(world
                            .observe<ecs::OnAdded<WatchVel>>(watched,
                                                             [&](ecs::Entity, const WatchVel&)
                                                             {
                                                                 seen.push_back(9);
                                                             })
                            .has_value());
        });

    EXPECT_EQ(seen, (std::vector<int>{7, 9}));
}

TEST(EntityObserver, DeferredModifiedMissesTheRegisteringSystem)
{
    ecs::World world = make_world(1, 16 * 1024, false);
    ASSERT_EQ(world.register_system<WatchTouch>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
    int fires = 0;
    WatchTouch::entity = entity;
    WatchTouch::fires = &fires;
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 0);
    ASSERT_EQ(world.set<WatchPos>(entity, {8.f}), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 1);
}

TEST(EntityObserver, DeferredModifiedWaitsForTheNextStepEvenWithTypeWide)
{
    ecs::World world = make_world(1, 16 * 1024, false);
    ASSERT_EQ(world.register_system<WatchTouchWide>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
    int type_fires = 0;
    int watch_fires = 0;
    ASSERT_TRUE(world
                    .observer<ecs::OnModified<WatchPos>>(
                        [&](ecs::Entity, const WatchPos&)
                        {
                            ++type_fires;
                        })
                    .has_value());

    WatchTouchWide::entity = entity;
    WatchTouchWide::fires = &watch_fires;
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(type_fires, 1);
    EXPECT_EQ(watch_fires, 0);
    ASSERT_EQ(world.set<WatchPos>(entity, {8.f}), ecs::EStatus::Ok);
    EXPECT_EQ(type_fires, 2);
    EXPECT_EQ(watch_fires, 1);
}

TEST(EntityObserver, DeferredModifiedSkipsCommandWritesOfItsStep)
{
    ecs::World world = make_world(1, 16 * 1024, false);
    ASSERT_EQ(world.register_system<WatchSetAfter>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
    int fires = 0;
    WatchSetAfter::entity = entity;
    WatchSetAfter::fires = &fires;
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.get<WatchPos>(entity)->x, 6.f);
    EXPECT_EQ(fires, 0);
    ASSERT_EQ(world.set<WatchPos>(entity, {8.f}), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 1);
}

TEST(EntityObserver, PendingEntityObserveThenAdd)
{
    ecs::World world = make_world(1, 16 * 1024, false);
    int fires = 0;
    ecs::Entity seen{};
    ecs::EntityObserverId id{};

    WatchSpawn::fires = &fires;
    WatchSpawn::seen = &seen;
    WatchSpawn::id = &id;
    ASSERT_EQ(world.register_system<WatchSpawn>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 6);
    EXPECT_TRUE(world.alive(seen));
    EXPECT_EQ(world.unobserve(id), ecs::EStatus::Ok);
    EXPECT_EQ(world.unobserve(id), ecs::EStatus::NotFound);
}

TEST(EntityObserver, DestroyThenObserveDoesNotSurviveReuse)
{
    ecs::World world = make_world(1, 16 * 1024, false);
    int fires = 0;
    int destroyed = 0;
    ecs::EntityObserverId id{};

    WatchSpawnDestroy::destroyed = &destroyed;
    WatchSpawnDestroy::id = &id;
    ASSERT_EQ(world.register_system<WatchSpawnDestroy>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_GT(destroyed, 0);
    EXPECT_EQ(fires, 0);
    EXPECT_EQ(world.unobserve(id), ecs::EStatus::NotFound);

    const ecs::Entity reused = world.create();
    ASSERT_EQ(world.add<WatchPos>(reused, {1.f}), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 0);
}

TEST(EntityObserver, DestroyDropsWatchesAfterOnRemoved)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<WatchPos>(entity, {4.f}), ecs::EStatus::Ok);
    int removed = 0;
    bool alive_during = false;
    const auto id =
        world.observe<ecs::OnRemoved<WatchPos>>(entity,
                                                [&](ecs::Entity watched, const WatchPos& pos)
                                                {
                                                    ++removed;
                                                    alive_during = world.alive(watched);
                                                    EXPECT_EQ(pos.x, 4.f);
                                                });
    ASSERT_TRUE(id.has_value());
    ASSERT_EQ(world.destroy(entity), ecs::EStatus::Ok);
    EXPECT_EQ(removed, 1);
    EXPECT_TRUE(alive_during);
    EXPECT_EQ(world.unobserve(id.value()), ecs::EStatus::NotFound);

    const ecs::Entity reused = world.create();
    EXPECT_EQ(reused.index, entity.index);
    ASSERT_EQ(world.add<WatchPos>(reused, {9.f}), ecs::EStatus::Ok);
    EXPECT_EQ(removed, 1);
}

TEST(EntityObserver, OnAddedWatchIsDroppedWithoutFiringOnDestroy)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    int fires = 0;
    const auto id = world.observe<ecs::OnAdded<WatchPos>>(entity,
                                                          [&](ecs::Entity, const WatchPos&)
                                                          {
                                                              ++fires;
                                                          });
    ASSERT_TRUE(id.has_value());
    ASSERT_EQ(world.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 1);
    ASSERT_EQ(world.destroy(entity), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 1);
    const ecs::Entity reused = world.create();
    ASSERT_EQ(world.add<WatchPos>(reused, {2.f}), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 1);
    EXPECT_EQ(world.unobserve(id.value()), ecs::EStatus::NotFound);
}

TEST(EntityObserver, OneFrameStripFiresOnlyTheWatchedEntity)
{
    ecs::World world = make_world();
    const ecs::Entity watched = world.create();
    const ecs::Entity other = world.create();
    std::vector<ecs::Entity> removed;
    ASSERT_TRUE(world
                    .observe<ecs::OnRemoved<WatchHit>>(watched,
                                                       [&](ecs::Entity entity, const WatchHit&)
                                                       {
                                                           removed.push_back(entity);
                                                           EXPECT_TRUE(world.alive(entity));
                                                       })
                    .has_value());
    ASSERT_EQ(world.add<WatchHit>(watched, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<WatchHit>(other, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    ASSERT_EQ(removed.size(), 1u);
    EXPECT_EQ(removed[0], watched);
    EXPECT_FALSE(world.has<WatchHit>(watched));
    EXPECT_TRUE(world.alive(watched));
    ASSERT_EQ(world.add<WatchHit>(watched, {3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(removed.size(), 2u);
}

TEST(EntityObserver, EnableBitDoesNotFireAndDisabledSetDoes)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
    int added = 0;
    int removed = 0;
    int modified = 0;
    ASSERT_TRUE(world
                    .observe<ecs::OnAdded<WatchPos>>(entity,
                                                     [&](ecs::Entity, const WatchPos&)
                                                     {
                                                         ++added;
                                                     })
                    .has_value());
    ASSERT_TRUE(world
                    .observe<ecs::OnRemoved<WatchPos>>(entity,
                                                       [&](ecs::Entity, const WatchPos&)
                                                       {
                                                           ++removed;
                                                       })
                    .has_value());
    ASSERT_TRUE(world
                    .observe<ecs::OnModified<WatchPos>>(entity,
                                                        [&](ecs::Entity, const WatchPos&)
                                                        {
                                                            ++modified;
                                                        })
                    .has_value());

    ASSERT_EQ(world.set_enabled(entity, false), ecs::EStatus::Ok);
    EXPECT_FALSE(world.is_enabled(entity));
    ASSERT_EQ(world.set_enabled(entity, true), ecs::EStatus::Ok);
    EXPECT_EQ(added, 0);
    EXPECT_EQ(removed, 0);
    EXPECT_EQ(modified, 0);

    ASSERT_EQ(world.set_enabled(entity, false), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<WatchPos>(entity, {3.f}), ecs::EStatus::Ok);
    EXPECT_EQ(modified, 1);
    EXPECT_EQ(added, 0);
    EXPECT_EQ(removed, 0);
}

TEST(EntityObserver, CloneAndPrefabDoNotCopyWatches)
{
    ecs::World world = make_world();
    const ecs::Entity source = world.create();
    ASSERT_EQ(world.add<WatchPos>(source, {2.f}), ecs::EStatus::Ok);
    int fires = 0;
    ASSERT_TRUE(world
                    .observe<ecs::OnAdded<WatchPos>>(source,
                                                     [&](ecs::Entity entity, const WatchPos&)
                                                     {
                                                         EXPECT_EQ(entity, source);
                                                         ++fires;
                                                     })
                    .has_value());

    const ecs::Entity cloned = world.clone(source);
    EXPECT_TRUE(world.alive(cloned));
    EXPECT_TRUE(world.has<WatchPos>(cloned));
    EXPECT_EQ(fires, 0);

    const ecs::PrefabId prefab = world.create_prefab();
    ASSERT_FALSE(prefab.is_null());
    ASSERT_EQ(world.prefab_set<WatchPos>(prefab, {5.f}), ecs::EStatus::Ok);
    const ecs::Entity spawned = world.instantiate(prefab);
    EXPECT_TRUE(world.has<WatchPos>(spawned));
    EXPECT_EQ(fires, 0);

    ASSERT_EQ(world.remove<WatchPos>(source), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<WatchPos>(source, {6.f}), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 1);
    ASSERT_EQ(world.remove<WatchPos>(cloned), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<WatchPos>(cloned, {7.f}), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 1);
}

TEST(EntityObserver, ResetDropsWatchesAndKeepsTypeWide)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    int type_fires = 0;
    int watch_fires = 0;
    ASSERT_TRUE(world
                    .observer<ecs::OnAdded<WatchPos>>(
                        [&](ecs::Entity, const WatchPos&)
                        {
                            ++type_fires;
                        })
                    .has_value());
    const auto id = world.observe<ecs::OnAdded<WatchPos>>(entity,
                                                          [&](ecs::Entity, const WatchPos&)
                                                          {
                                                              ++watch_fires;
                                                          });
    ASSERT_TRUE(id.has_value());
    ASSERT_EQ(world.reset(), ecs::EStatus::Ok);
    EXPECT_EQ(world.unobserve(id.value()), ecs::EStatus::NotFound);
    const ecs::Entity fresh = world.create();
    ASSERT_EQ(world.add<WatchPos>(fresh, {1.f}), ecs::EStatus::Ok);
    EXPECT_EQ(type_fires, 1);
    EXPECT_EQ(watch_fires, 0);
}

TEST(EntityObserver, MoveKeepsTheWatch)
{
    ecs::World source = make_world();
    const ecs::Entity entity = source.create();
    ASSERT_EQ(source.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
    int fires = 0;
    ASSERT_TRUE(source
                    .observe<ecs::OnModified<WatchPos>>(entity,
                                                        [&](ecs::Entity, const WatchPos&)
                                                        {
                                                            ++fires;
                                                        })
                    .has_value());
    ecs::World dest(std::move(source));
    ASSERT_EQ(dest.set<WatchPos>(entity, {2.f}), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 1);
}

TEST(EntityObserver, StateHashIgnoresWatches)
{
    ecs::World plain = make_world();
    ecs::World watched = make_world();
    const ecs::Entity left = plain.create();
    const ecs::Entity right = watched.create();
    ASSERT_EQ(plain.add<WatchPos>(left, {3.f}), ecs::EStatus::Ok);
    ASSERT_EQ(watched.add<WatchPos>(right, {3.f}), ecs::EStatus::Ok);
    const std::uint64_t before = plain.state_hash();
    EXPECT_EQ(watched.state_hash(), before);
    ASSERT_TRUE(watched
                    .observe<ecs::OnModified<WatchPos>>(right,
                                                        [](ecs::Entity, const WatchPos&)
                                                        {
                                                        })
                    .has_value());
    EXPECT_EQ(watched.state_hash(), before);
    ASSERT_EQ(plain.set<WatchPos>(left, {4.f}), ecs::EStatus::Ok);
    ASSERT_EQ(watched.set<WatchPos>(right, {4.f}), ecs::EStatus::Ok);
    EXPECT_EQ(watched.state_hash(), plain.state_hash());
}

TEST(EntityObserver, LoadKeepsWatchesAndDoesNotReviveADestroyedHandle)
{
    ecs::World source = make_world();
    const ecs::Entity saved_entity = source.create();
    ASSERT_EQ(source.add<WatchPos>(saved_entity, {1.f}), ecs::EStatus::Ok);
    ecs::SaveSelection selection;
    selection.entities = &saved_entity;
    selection.entity_count = 1;
    const auto saved = source.save(selection);
    ASSERT_TRUE(saved.has_value());

    for (const ecs::ELoadMode mode : {ecs::ELoadMode::RestoreIds, ecs::ELoadMode::Append})
    {
        ecs::World world = make_world();
        const ecs::Entity blocker = world.create();
        const ecs::Entity watched = world.create();
        ASSERT_EQ(blocker, saved_entity);
        ASSERT_EQ(world.add<WatchPos>(watched, {3.f}), ecs::EStatus::Ok);
        int watch_fires = 0;
        int stale_fires = 0;
        const auto id = world.observe<ecs::OnModified<WatchPos>>(watched,
                                                                 [&](ecs::Entity, const WatchPos&)
                                                                 {
                                                                     ++watch_fires;
                                                                 });
        const auto stale = world.observe<ecs::OnAdded<WatchPos>>(blocker,
                                                                 [&](ecs::Entity, const WatchPos&)
                                                                 {
                                                                     ++stale_fires;
                                                                 });
        ASSERT_TRUE(id.has_value());
        ASSERT_TRUE(stale.has_value());
        ASSERT_EQ(world.destroy(blocker), ecs::EStatus::Ok);
        EXPECT_EQ(world.unobserve(stale.value()), ecs::EStatus::NotFound);

        // RestoreIds puts the saved entity back at the blocker's index; neither mode may let
        // the blocker's dropped watch see it.
        ASSERT_EQ(world.load(saved.value(), mode), ecs::EStatus::Ok);
        EXPECT_EQ(stale_fires, 0);
        ASSERT_TRUE(world.alive(watched));
        EXPECT_EQ(watch_fires, 0);
        ASSERT_EQ(world.set<WatchPos>(watched, {8.f}), ecs::EStatus::Ok);
        EXPECT_EQ(watch_fires, 1);
        EXPECT_EQ(world.unobserve(id.value()), ecs::EStatus::Ok);
    }
}

TEST(EntityObserver, FailedLoadKeepsWatches)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
    int fires = 0;
    const auto id = world.observe<ecs::OnModified<WatchPos>>(entity,
                                                             [&](ecs::Entity, const WatchPos&)
                                                             {
                                                                 ++fires;
                                                             });
    ASSERT_TRUE(id.has_value());
    EXPECT_EQ(world.load({}), ecs::EStatus::CorruptData);
    ASSERT_EQ(world.set<WatchPos>(entity, {2.f}), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 1);
    EXPECT_EQ(world.unobserve(id.value()), ecs::EStatus::Ok);
}

TEST(EntityObserver, AddDuringCallbackThenRemoveIsNotTheSameEvent)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    int vel_fires = 0;
    ASSERT_TRUE(world
                    .observe<ecs::OnAdded<WatchPos>>(
                        entity,
                        [&](ecs::Entity watched, const WatchPos&)
                        {
                            const auto inner = world.observe<ecs::OnAdded<WatchVel>>(
                                watched,
                                [&](ecs::Entity, const WatchVel&)
                                {
                                    ++vel_fires;
                                });
                            EXPECT_TRUE(inner.has_value());
                            EXPECT_EQ(world.add<WatchVel>(watched, {1.f}), ecs::EStatus::Ok);
                        })
                    .has_value());
    ASSERT_EQ(world.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
    EXPECT_EQ(vel_fires, 1);
    EXPECT_TRUE(world.has<WatchVel>(entity));
}

TEST(EntityObserver, SystemWatchSeesItsEarlierAddWithOrWithoutTypeWide)
{
    for (const bool type_wide : {false, true})
    {
        ecs::World world = make_world(1, 16 * 1024, false);
        ASSERT_EQ(world.register_system<WatchLateAdd>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
        const ecs::Entity entity = world.create();
        ASSERT_EQ(world.add<WatchTag>(entity, {1}), ecs::EStatus::Ok);
        int type_fires = 0;
        int watch_fires = 0;

        if (type_wide)
        {
            ASSERT_TRUE(world
                            .observer<ecs::OnAdded<WatchPos>>(
                                [&](ecs::Entity, const WatchPos&)
                                {
                                    ++type_fires;
                                })
                            .has_value());
        }

        WatchLateAdd::entity = entity;
        WatchLateAdd::fires = &watch_fires;
        ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        EXPECT_EQ(type_fires, type_wide ? 1 : 0);
        EXPECT_EQ(watch_fires, 1);
    }
}

TEST(EntityObserver, LastWatchTakesItsHookAlong)
{
    ecs::World world = make_world();
    const ecs::Entity first = world.create();
    const ecs::Entity second = world.create();
    ASSERT_EQ(world.add<WatchPos>(first, {1.f}), ecs::EStatus::Ok);
    EXPECT_FALSE(ecs::testing::records_modified(world));
    const auto a = world.observe<ecs::OnModified<WatchPos>>(first, WatchProbe{});
    const auto b = world.observe<ecs::OnModified<WatchPos>>(second, WatchProbe{});
    ASSERT_TRUE(a.has_value());
    ASSERT_TRUE(b.has_value());
    EXPECT_TRUE(ecs::testing::records_modified(world));
    EXPECT_EQ(world.unobserve(a.value()), ecs::EStatus::Ok);
    EXPECT_TRUE(ecs::testing::records_modified(world));
    ASSERT_EQ(world.destroy(second), ecs::EStatus::Ok);
    EXPECT_FALSE(ecs::testing::records_modified(world));

    const auto c = world.observe<ecs::OnModified<WatchPos>>(first, WatchProbe{});
    ASSERT_TRUE(c.has_value());
    EXPECT_TRUE(ecs::testing::records_modified(world));
    world.reset();
    EXPECT_FALSE(ecs::testing::records_modified(world));
    EXPECT_EQ(world.unobserve(c.value()), ecs::EStatus::NotFound);
}

TEST(EntityObserver, ForeignWorldIsAccessConflict)
{
    ecs::World home = make_world(1, 16 * 1024, false);
    ecs::World other = make_world();
    const ecs::Entity foreign = other.create();
    int destroyed = 0;

    WatchCross::other = &other;
    WatchCross::foreign = foreign;
    WatchCross::destroyed = &destroyed;
    WatchCross::status = ecs::EStatus::Ok;
    ASSERT_EQ(home.register_system<WatchCross>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.build(), ecs::EStatus::Ok);
    ASSERT_EQ(home.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(WatchCross::status, ecs::EStatus::AccessConflict);
    EXPECT_EQ(other.unobserve(ecs::EntityObserverId{1, 1}), ecs::EStatus::NotFound);
}

TEST(EntityObserver, UnrelatedEntitiesDoNotFireTheWatch)
{
    ecs::World world = make_world();
    constexpr int count = 64;
    std::vector<ecs::Entity> entities;
    entities.reserve(static_cast<std::size_t>(count));

    for (int i = 0; i < count; ++i)
    {
        const ecs::Entity entity = world.create();
        ASSERT_EQ(world.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
        entities.push_back(entity);
    }

    int fires = 0;
    ASSERT_TRUE(world
                    .observe<ecs::OnModified<WatchPos>>(entities[0],
                                                        [&](ecs::Entity, const WatchPos&)
                                                        {
                                                            ++fires;
                                                        })
                    .has_value());

    for (ecs::Entity entity : entities)
    {
        ASSERT_EQ(world.set<WatchPos>(entity, {2.f}), ecs::EStatus::Ok);
    }

    EXPECT_EQ(fires, 1);
    EXPECT_EQ(world.last_status(), ecs::EStatus::Ok);
}

TEST(EntityObserver, ModifiedStormHitsTheSharedCeiling)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<WatchPos>(entity, {1.f}), ecs::EStatus::Ok);
    int fires = 0;
    ASSERT_TRUE(world
                    .observe<ecs::OnModified<WatchPos>>(entity,
                                                        [&](ecs::Entity, const WatchPos&)
                                                        {
                                                            ++fires;
                                                            static_cast<void>(
                                                                world.set<WatchPos>(entity, {2.f}));
                                                        })
                    .has_value());
    EXPECT_EQ(world.set<WatchPos>(entity, {3.f}), ecs::EStatus::Internal);
    EXPECT_EQ(fires, 1000000);
}

TEST(EntityObserver, FullCapacityReuseDoesNotReviveAStaleHandle)
{
    ecs::WorldConfig config;
    config.max_entities = 3;
    config.thread_count = 1;
    ecs::World world(config);
    ASSERT_EQ(world.register_component<WatchPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity first = world.create();
    const ecs::Entity second = world.create();
    ASSERT_FALSE(first.is_null());
    ASSERT_FALSE(second.is_null());
    EXPECT_TRUE(world.create().is_null());
    int fires = 0;
    const auto id = world.observe<ecs::OnAdded<WatchPos>>(first,
                                                          [&](ecs::Entity, const WatchPos&)
                                                          {
                                                              ++fires;
                                                          });
    ASSERT_TRUE(id.has_value());
    ASSERT_EQ(world.destroy(first), ecs::EStatus::Ok);
    EXPECT_EQ(world.unobserve(id.value()), ecs::EStatus::NotFound);
    const ecs::Entity reused = world.create();
    EXPECT_EQ(reused.index, first.index);
    EXPECT_NE(reused.generation, first.generation);
    ASSERT_EQ(world.add<WatchPos>(reused, {1.f}), ecs::EStatus::Ok);
    EXPECT_EQ(fires, 0);
}

TEST(EntityObserver, ParallelObserveIsDeterministicAcrossThreadCounts)
{
    constexpr int count = 256;

    auto run = [](std::uint32_t threads)
    {
        ecs::WorldConfig config;
        config.thread_count = threads;
        config.chunk_bytes = 256;
        ecs::World world(config);
        EXPECT_EQ(world.register_component<WatchTag>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_component<WatchPos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<WatchFanout>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        std::vector<ecs::Entity> entities;

        for (int i = 0; i < count; ++i)
        {
            const ecs::Entity entity = world.create();
            EXPECT_EQ(world.add<WatchTag>(entity, {1}), ecs::EStatus::Ok);
            entities.push_back(entity);
        }

        std::vector<std::pair<int, ecs::EntityIndex>> hits;
        WatchFanout::hits = &hits;
        EXPECT_TRUE(world
                        .observer<ecs::OnAdded<WatchPos>>(
                            [&](ecs::Entity entity, const WatchPos&)
                            {
                                hits.emplace_back(0, entity.index);
                            })
                        .has_value());
        EXPECT_LT(ecs::testing::chunk_capacity(world, entities.front()),
                  static_cast<std::uint32_t>(count));
        EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);

        // Every watch is live once and fires once more after a remove and re-add.
        for (const ecs::Entity entity : entities)
        {
            if ((entity.index % 2u) == 1u)
            {
                EXPECT_EQ(world.remove<WatchPos>(entity), ecs::EStatus::Ok);
                EXPECT_EQ(world.add<WatchPos>(entity, {2.f}), ecs::EStatus::Ok);
            }
        }

        return std::make_pair(hits, world.state_hash());
    };

    const auto one = run(1);
    const auto two = run(2);
    const auto eight = run(8);
    ASSERT_EQ(one.first.size(), static_cast<std::size_t>(count / 2) * 6u);
    EXPECT_EQ(two.first, one.first);
    EXPECT_EQ(eight.first, one.first);
    EXPECT_EQ(two.second, one.second);
    EXPECT_EQ(eight.second, one.second);

    // Type-wide first, then the two watches in observe order.
    for (std::size_t i = 0; i < one.first.size(); i += 3)
    {
        const ecs::EntityIndex index = one.first[i].second;
        EXPECT_EQ(index % 2u, 1u);
        EXPECT_EQ(one.first[i].first, 0);
        EXPECT_EQ(one.first[i + 1], std::make_pair(1, index));
        EXPECT_EQ(one.first[i + 2].first, i < one.first.size() / 2 ? 3 : 4);
        EXPECT_EQ(one.first[i + 2].second, index);
    }
}
