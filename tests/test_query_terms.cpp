#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

#include <string>
#include <vector>

struct TermPos
{
    float x;
    float y;
    float z;
};
ECS_COMPONENT(TermPos);

struct TermVel
{
    float x;
    float y;
    float z;
};
ECS_COMPONENT(TermVel);

struct TermTag
{
    int v;
};
ECS_COMPONENT(TermTag);

struct TermClock
{
    int n;
};
ECS_COMPONENT_SINGLETON(TermClock);

struct TermGhost
{
    int x;
};

namespace
{
    ecs::World make_world()
    {
        ecs::World world;
        world.register_component<TermPos>();
        world.register_component<TermVel>();
        world.register_component<TermTag>();
        world.build();
        return world;
    }

    struct EarlyWrite
    {
        static constexpr const char* ecs_name = "EarlyWrite";
        static constexpr ecs::EPhase phase = ecs::EPhase::Early;
        using Writes = ecs::Writes<TermPos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [](ecs::Entity, TermPos& position)
                {
                    position.x += 1.f;
                });
        }
    };

    struct UpdateReadChanged
    {
        static constexpr const char* ecs_name = "UpdateReadChanged";
        static constexpr ecs::EPhase phase = ecs::EPhase::Update;
        using Reads = ecs::Reads<TermPos>;
        using Writes = ecs::Writes<TermTag>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.world().query<ecs::Changed<const TermPos>>().each(
                [&](ecs::Entity entity, const TermPos& position)
                {
                    static_cast<void>(ctx.add<TermTag>(entity, {static_cast<int>(position.x)}));
                });
        }
    };

    struct AReader
    {
        static constexpr const char* ecs_name = "AReader";
        using Reads = ecs::Reads<TermPos>;
        using Writes = ecs::Writes<TermTag>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.world().query<ecs::Changed<const TermPos>>().each(
                [&](ecs::Entity entity, const TermPos&)
                {
                    static_cast<void>(ctx.add<TermTag>(entity, {1}));
                });
        }
    };

    struct ZWriter
    {
        static constexpr const char* ecs_name = "ZWriter";
        using Writes = ecs::Writes<TermPos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [](TermPos& position)
                {
                    position.x += 1.f;
                });
        }
    };

    struct MWriter
    {
        static constexpr const char* ecs_name = "MWriter";
        using Writes = ecs::Writes<TermPos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [](ecs::Entity, TermPos& position)
                {
                    position.x += 1.f;
                });
        }
    };

    struct YReader
    {
        static constexpr const char* ecs_name = "YReader";
        using Reads = ecs::Reads<TermPos>;
        using Writes = ecs::Writes<TermTag>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.world().query<ecs::Changed<const TermPos>>().each(
                [&](ecs::Entity entity, const TermPos&)
                {
                    static_cast<void>(ctx.add<TermTag>(entity, {1}));
                });
        }
    };

    struct ZReader
    {
        static constexpr const char* ecs_name = "ZReader";
        using Reads = ecs::Reads<TermPos>;
        using Writes = ecs::Writes<TermVel>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.world().query<ecs::Changed<const TermPos>>().each(
                [&](ecs::Entity entity, const TermPos&)
                {
                    static_cast<void>(ctx.add<TermVel>(entity, {1.f, 0.f, 0.f}));
                });
        }
    };

    struct SeeOwn
    {
        static constexpr const char* ecs_name = "SeeOwn";
        using Reads = ecs::Reads<TermPos>;
        using Writes = ecs::Writes<TermPos, TermTag>;
        static int seen;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [](ecs::Entity, TermPos& position)
                {
                    position.x += 1.f;
                });
            seen = 0;
            ctx.world().query<ecs::Changed<const TermPos>>().each(
                [&](const TermPos&)
                {
                    ++seen;
                });
        }
    };

    int SeeOwn::seen = 0;

    struct BadOptional
    {
        static constexpr const char* ecs_name = "BadOptional";
        using Writes = ecs::Writes<TermPos>;
        static int visits;

        void update(ecs::SystemContext& ctx)
        {
            visits = 0;
            ctx.world().query<ecs::Optional<TermVel>>().each(
                [&](TermVel*)
                {
                    ++visits;
                });
        }
    };

    int BadOptional::visits = 0;

    struct OptWrite
    {
        static constexpr const char* ecs_name = "OptWrite";
        using Writes = ecs::Writes<TermPos, TermVel>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [](TermPos& position, TermVel* velocity)
                {
                    if (velocity != nullptr)
                    {
                        position.x += velocity->x;
                    }
                });
        }
    };

    std::uint64_t hash_changed(std::uint32_t threads)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        ecs::World world{config};
        world.register_component<TermPos>();
        world.register_component<TermTag>();
        world.register_system<EarlyWrite>();
        world.register_system<UpdateReadChanged>();
        world.build();

        for (int i = 0; i < 32; ++i)
        {
            const ecs::Entity entity = world.create();
            world.add<TermPos>(entity, {static_cast<float>(i), 0.f, 0.f});
        }

        world.update(0.016f);
        return world.state_hash();
    }
} // namespace

TEST(QueryTerms, OptionalNullWhenColumnMissing)
{
    ecs::World world = make_world();
    const ecs::Entity bare = world.create();
    const ecs::Entity both = world.create();
    ASSERT_EQ(world.add<TermPos>(bare, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<TermPos>(both, {2.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<TermVel>(both, {3.f, 0.f, 0.f}), ecs::EStatus::Ok);
    int nulls = 0;
    int present = 0;
    world.query<TermPos, ecs::Optional<const TermVel>>().each(
        [&](ecs::Entity, TermPos& position, const TermVel* velocity)
        {
            if (velocity == nullptr)
            {
                ++nulls;
                EXPECT_EQ(position.x, 1.f);
            }
            else
            {
                ++present;
                EXPECT_EQ(velocity->x, 3.f);
            }
        });
    EXPECT_EQ(nulls, 1);
    EXPECT_EQ(present, 1);
    EXPECT_EQ((world.query<TermPos, ecs::Optional<const TermVel>>().count()), 2u);
    EXPECT_EQ(world.query<TermPos>().count(), 2u);
}

TEST(QueryTerms, EmptyWorldOptionalAndChanged)
{
    ecs::World world = make_world();
    EXPECT_EQ(world.query<ecs::Optional<TermPos>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Changed<TermPos>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Added<TermPos>>().count(), 0u);
    int visits = 0;
    world.query<ecs::Changed<TermPos>>().each(
        [&](ecs::Entity, TermPos&)
        {
            ++visits;
        });
    EXPECT_EQ(visits, 0);
}

TEST(QueryTerms, UnregisteredOptionalStaysNull)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<TermPos>(entity, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    int visits = 0;
    world.query<TermPos, ecs::Optional<TermGhost>>().each(
        [&](ecs::Entity, TermPos&, TermGhost* ghost)
        {
            ++visits;
            EXPECT_EQ(ghost, nullptr);
        });
    EXPECT_EQ(visits, 1);
    EXPECT_EQ(world.last_status(), ecs::EStatus::Ok);
}

TEST(QueryTerms, SingletonOptionalReportsIsSingleton)
{
    ecs::World world;
    world.register_component<TermPos>();
    world.register_component<TermClock>();
    world.build();
    ASSERT_EQ(world.set_singleton<TermClock>({1}), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Optional<TermClock>>().count(), 0u);
    EXPECT_EQ(world.last_status(), ecs::EStatus::IsSingleton);
    EXPECT_EQ(world.query<ecs::Changed<TermClock>>().count(), 0u);
    EXPECT_EQ(world.last_status(), ecs::EStatus::IsSingleton);
}

TEST(QueryTerms, OptionalMutableMarksOnlyPresentRows)
{
    ecs::World world = make_world();
    const ecs::Entity bare = world.create();
    const ecs::Entity both = world.create();
    world.add<TermPos>(bare, {1.f, 0.f, 0.f});
    world.add<TermPos>(both, {1.f, 0.f, 0.f});
    world.add<TermVel>(both, {1.f, 0.f, 0.f});
    int modified = 0;
    world.observer<ecs::OnModified<TermVel>>(
        [&](ecs::Entity entity, const TermVel&)
        {
            ++modified;
            EXPECT_EQ(entity, both);
        });
    world.query<ecs::Optional<TermVel>>().each(
        [](ecs::Entity, TermVel* velocity)
        {
            if (velocity != nullptr)
            {
                velocity->x = 9.f;
            }
        });
    EXPECT_EQ(modified, 1);
    EXPECT_FLOAT_EQ(world.get<TermVel>(both)->x, 9.f);
    world.query<ecs::Optional<const TermVel>>().each(
        [](ecs::Entity, const TermVel*)
        {
        });
    EXPECT_EQ(modified, 1);
}

TEST(QueryTerms, OptionalAccessConflictSkipsIteration)
{
    BadOptional::visits = -1;
    ecs::World world;
    world.register_component<TermPos>();
    world.register_component<TermVel>();
    world.register_system<BadOptional>();
    world.build();
    const ecs::Entity entity = world.create();
    world.add<TermPos>(entity, {1.f, 0.f, 0.f});
    world.add<TermVel>(entity, {4.f, 0.f, 0.f});
    EXPECT_EQ(world.update(0.016f), ecs::EStatus::AccessConflict);
    const std::string message = world.last_error() != nullptr ? world.last_error() : "";
    EXPECT_NE(message.find("BadOptional"), std::string::npos);
    EXPECT_NE(message.find("write"), std::string::npos);
    EXPECT_NE(message.find("TermVel"), std::string::npos);
    EXPECT_EQ(BadOptional::visits, 0);
    EXPECT_FLOAT_EQ(world.get<TermVel>(entity)->x, 4.f);
}

TEST(QueryTerms, EachWithoutEntityAndPointerOptional)
{
    ecs::World world;
    world.register_component<TermPos>();
    world.register_component<TermVel>();
    world.register_system<OptWrite>();
    world.build();
    const ecs::Entity bare = world.create();
    const ecs::Entity both = world.create();
    world.add<TermPos>(bare, {1.f, 0.f, 0.f});
    world.add<TermPos>(both, {1.f, 0.f, 0.f});
    world.add<TermVel>(both, {5.f, 0.f, 0.f});
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FLOAT_EQ(world.get<TermPos>(bare)->x, 1.f);
    EXPECT_FLOAT_EQ(world.get<TermPos>(both)->x, 6.f);

    int entities = 0;
    world.query<>().each(
        [&](ecs::Entity)
        {
            ++entities;
        });
    EXPECT_EQ(entities, 2);
    int bare_each = 0;
    world.query<>().each(
        [&]()
        {
            ++bare_each;
        });
    EXPECT_EQ(bare_each, 2);
}

TEST(QueryTerms, StaleEntityIsAbsentFromOptionalAndChanged)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<TermPos>(entity, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<TermPos>(entity, {2.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(entity), ecs::EStatus::Ok);
    EXPECT_EQ(world.get<TermPos>(entity), nullptr);
    EXPECT_EQ(world.query<ecs::Changed<TermPos>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Optional<TermPos>>().count(), 0u);
    int visits = 0;
    world.query<ecs::Changed<const TermPos>>().each(
        [&](const TermPos&)
        {
            ++visits;
        });
    EXPECT_EQ(visits, 0);
}

TEST(QueryTerms, AddedIsNotChangedAndSetIsNotAdded)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<TermPos>(entity, {1.f, 2.f, 3.f}), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Added<const TermPos>>().count(), 1u);
    EXPECT_EQ(world.query<ecs::Changed<const TermPos>>().count(), 0u);
    ASSERT_EQ(world.set<TermPos>(entity, {4.f, 2.f, 3.f}), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Added<const TermPos>>().count(), 1u);
    EXPECT_EQ(world.query<ecs::Changed<TermPos>>().count(), 1u);
    std::vector<float> values;
    world.query<ecs::Changed<TermPos>>().each(
        [&](TermPos& position)
        {
            values.push_back(position.x);
            position.y = 8.f;
        });
    ASSERT_EQ(values.size(), 1u);
    EXPECT_EQ(values[0], 4.f);
    EXPECT_FLOAT_EQ(world.get<TermPos>(entity)->y, 8.f);
}

TEST(QueryTerms, ManyChangedRowsStayOrdered)
{
    ecs::World world = make_world();
    std::vector<ecs::Entity> entities;

    for (int i = 0; i < 5; ++i)
    {
        const ecs::Entity entity = world.create();
        world.add<TermPos>(entity, {static_cast<float>(i), 0.f, 0.f});
        entities.push_back(entity);
    }

    ASSERT_EQ(world.set<TermPos>(entities[0], {10.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<TermPos>(entities[2], {12.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<TermPos>(entities[4], {14.f, 0.f, 0.f}), ecs::EStatus::Ok);
    std::vector<ecs::Entity> seen;
    world.query<ecs::Changed<const TermPos>>().each(
        [&](ecs::Entity entity, const TermPos&)
        {
            seen.push_back(entity);
        });
    ASSERT_EQ(seen.size(), 3u);
    EXPECT_EQ(seen[0], entities[0]);
    EXPECT_EQ(seen[1], entities[2]);
    EXPECT_EQ(seen[2], entities[4]);
}

TEST(QueryTerms, SwapRemoveDoesNotLeakChangedOntoInsertedEntity)
{
    ecs::World world = make_world();
    std::vector<ecs::Entity> entities;

    for (int i = 0; i < 24; ++i)
    {
        const ecs::Entity entity = world.create();
        ASSERT_EQ(world.add<TermPos>(entity, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
        ASSERT_EQ(world.set<TermPos>(entity, {2.f, 0.f, 0.f}), ecs::EStatus::Ok);
        entities.push_back(entity);
    }

    ASSERT_EQ(world.destroy(entities[0]), ecs::EStatus::Ok);
    const ecs::Entity fresh = world.create();
    ASSERT_EQ(world.add<TermPos>(fresh, {3.f, 0.f, 0.f}), ecs::EStatus::Ok);
    int fresh_changed = 0;
    int survivors = 0;
    world.query<ecs::Changed<const TermPos>>().each(
        [&](ecs::Entity entity, const TermPos&)
        {
            if (entity == fresh)
            {
                ++fresh_changed;
            }
            else
            {
                ++survivors;
            }
        });
    EXPECT_EQ(fresh_changed, 0);
    EXPECT_EQ(survivors, 23);
    EXPECT_EQ(world.query<ecs::Added<const TermPos>>().count(), 24u);
}

struct MarkA
{
    int v;
};
ECS_COMPONENT(MarkA);

struct MarkB
{
    int v;
};
ECS_COMPONENT(MarkB);

struct MarkC
{
    int v;
};
ECS_COMPONENT(MarkC);

TEST(QueryTerms, AddedSurvivesMoveOntoLowerColumn)
{
    ecs::World world;
    world.register_component<MarkA>();
    world.register_component<MarkB>();
    world.register_component<MarkC>();
    world.build();
    EXPECT_EQ(world.query<ecs::Added<const MarkA>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Added<const MarkB>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Added<const MarkC>>().count(), 0u);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<MarkB>(entity, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<MarkC>(entity, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<MarkA>(entity, {1}), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Added<const MarkB>>().count(), 1u);
    EXPECT_EQ(world.query<ecs::Added<const MarkC>>().count(), 1u);
    EXPECT_EQ(world.query<ecs::Added<const MarkA>>().count(), 1u);
}

TEST(QueryTerms, ChangedDoesNotLeakOntoSwappedRow)
{
    ecs::World world;
    world.register_component<MarkB>();
    world.register_component<MarkC>();
    world.build();
    EXPECT_EQ(world.query<ecs::Changed<const MarkC>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Added<const MarkB>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Added<const MarkC>>().count(), 0u);
    const ecs::Entity first = world.create();
    const ecs::Entity second = world.create();
    ASSERT_EQ(world.add<MarkB>(first, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<MarkC>(first, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<MarkB>(second, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<MarkC>(second, {1}), ecs::EStatus::Ok);
    ASSERT_NE(world.get_mut<MarkC>(first), nullptr);
    ASSERT_EQ(world.remove<MarkC>(first), ecs::EStatus::Ok);
    int hits = 0;
    int leaked = 0;
    world.query<ecs::Changed<const MarkC>>().each(
        [&](ecs::Entity entity, const MarkC&)
        {
            ++hits;

            if (entity == second)
            {
                ++leaked;
            }
        });
    EXPECT_EQ(hits, 0);
    EXPECT_EQ(leaked, 0);
    EXPECT_EQ(world.query<ecs::Added<const MarkB>>().count(), 2u);
    EXPECT_EQ(world.query<ecs::Added<const MarkC>>().count(), 1u);
}

TEST(QueryTerms, BitsSurviveMoveAndSwapRemove)
{
    ecs::World world = make_world();
    const ecs::Entity first = world.create();
    const ecs::Entity middle = world.create();
    const ecs::Entity last = world.create();
    world.add<TermPos>(first, {1.f, 0.f, 0.f});
    world.add<TermPos>(middle, {2.f, 0.f, 0.f});
    world.add<TermPos>(last, {3.f, 0.f, 0.f});
    world.set<TermPos>(first, {1.f, 1.f, 0.f});
    world.set<TermPos>(last, {3.f, 1.f, 0.f});
    ASSERT_EQ(world.destroy(first), ecs::EStatus::Ok);
    std::vector<ecs::Entity> changed;
    world.query<ecs::Changed<const TermPos>>().each(
        [&](ecs::Entity entity, const TermPos&)
        {
            changed.push_back(entity);
        });
    ASSERT_EQ(changed.size(), 1u);
    EXPECT_EQ(changed[0], last);
    ASSERT_EQ(world.add<TermVel>(last, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Changed<const TermPos>>().count(), 1u);
    EXPECT_EQ(world.query<ecs::Added<const TermVel>>().count(), 1u);
    EXPECT_EQ((world.query<ecs::Added<const TermPos>, ecs::Changed<const TermPos>>().count()), 1u);
    EXPECT_EQ(world.query<ecs::Changed<const TermVel>>().count(), 0u);
}

TEST(QueryTerms, ClearedWhenFrameIncrementsAndVisibleToLaterPhase)
{
    ecs::World world;
    world.register_component<TermPos>();
    world.register_component<TermTag>();
    world.register_system<EarlyWrite>();
    world.register_system<UpdateReadChanged>();
    world.build();
    const ecs::Entity entity = world.create();
    world.add<TermPos>(entity, {1.f, 0.f, 0.f});
    EXPECT_EQ(world.query<ecs::Added<const TermPos>>().count(), 1u);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    ASSERT_NE(world.get<TermTag>(entity), nullptr);
    EXPECT_EQ(world.get<TermTag>(entity)->v, 2);
    EXPECT_EQ(world.query<ecs::Changed<const TermPos>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Added<const TermPos>>().count(), 0u);
    EXPECT_TRUE(world.has<TermPos>(entity));
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.get<TermTag>(entity)->v, 2);
    EXPECT_FLOAT_EQ(world.get<TermPos>(entity)->x, 3.f);
}

TEST(QueryTerms, SameSystemSeesItsOwnChange)
{
    SeeOwn::seen = -1;
    ecs::World world;
    world.register_component<TermPos>();
    world.register_component<TermTag>();
    world.register_system<SeeOwn>();
    world.build();
    const ecs::Entity entity = world.create();
    world.add<TermPos>(entity, {0.f, 0.f, 0.f});
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(SeeOwn::seen, 1);
}

TEST(QueryTerms, LowerSystemIdMissesSameFrameChange)
{
    ecs::World world;
    world.register_component<TermPos>();
    world.register_component<TermTag>();
    world.register_system<AReader>();
    world.register_system<ZWriter>();
    world.build();
    const ecs::Entity entity = world.create();
    world.add<TermPos>(entity, {0.f, 0.f, 0.f});
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.get<TermTag>(entity), nullptr);
    EXPECT_FLOAT_EQ(world.get<TermPos>(entity)->x, 1.f);
    EXPECT_EQ(world.query<ecs::Changed<const TermPos>>().count(), 0u);
}

TEST(QueryTerms, TwoReadersSeeTheSameChange)
{
    ecs::World world;
    world.register_component<TermPos>();
    world.register_component<TermVel>();
    world.register_component<TermTag>();
    world.register_system<MWriter>();
    world.register_system<YReader>();
    world.register_system<ZReader>();
    world.build();

    for (int i = 0; i < 4; ++i)
    {
        const ecs::Entity entity = world.create();
        world.add<TermPos>(entity, {0.f, 0.f, 0.f});
    }

    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<TermTag>().count(), 4u);
    EXPECT_EQ(world.query<TermVel>().count(), 4u);
}

TEST(QueryTerms, ChangedHashMatchesAcrossThreadCounts)
{
    const std::uint64_t one = hash_changed(1);
    const std::uint64_t many = hash_changed(8);
    EXPECT_EQ(one, many);
}

TEST(QueryTerms, ConstEachDoesNotMarkChanged)
{
    ecs::World world = make_world();
    const ecs::Entity entity = world.create();
    world.add<TermPos>(entity, {1.f, 0.f, 0.f});
    world.update(0.016f);
    world.query<const TermPos>().each(
        [](ecs::Entity, const TermPos&)
        {
        });
    EXPECT_EQ(world.query<ecs::Changed<const TermPos>>().count(), 0u);
    *world.get_mut<TermPos>(entity) = {9.f, 0.f, 0.f};
    EXPECT_EQ(world.query<ecs::Changed<const TermPos>>().count(), 1u);
    EXPECT_EQ(world.query<ecs::Added<const TermPos>>().count(), 0u);
}

struct TermHit
{
    int damage;
};
ECS_COMPONENT_ONEFRAME(TermHit);

TEST(QueryTerms, ChangedBitsSurviveOneFrameRangeStrip)
{
    ecs::World world;
    world.register_component<TermPos>();
    world.register_component<TermHit>();
    world.build();
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<TermPos>(entity, {1.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set<TermPos>(entity, {4.f, 0.f, 0.f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<TermHit>(entity, {7}), ecs::EStatus::Ok);
    int seen = 0;
    const auto id = world.observer<ecs::OnRemoved<TermHit>>(
        [&](ecs::Entity removed, const TermHit&)
        {
            world.query<ecs::Changed<const TermPos>>().each(
                [&](ecs::Entity matched, const TermPos& position)
                {
                    if (matched == removed && position.x == 4.f)
                    {
                        ++seen;
                    }
                });
        });
    ASSERT_TRUE(id.has_value());
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(seen, 1);
    EXPECT_FALSE(world.has<TermHit>(entity));
    EXPECT_TRUE(world.has<TermPos>(entity));
    EXPECT_EQ(world.query<ecs::Changed<const TermPos>>().count(), 0u);
}

TEST(QueryTerms, OptionalIterationHashMatchesAcrossThreadCounts)
{
    auto run = [](std::uint32_t threads)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        ecs::World world{config};
        world.register_component<TermPos>();
        world.register_component<TermVel>();
        world.register_system<OptWrite>();
        world.build();

        for (int i = 0; i < 16; ++i)
        {
            const ecs::Entity entity = world.create();
            world.add<TermPos>(entity, {1.f, 0.f, 0.f});

            if (i % 2 == 0)
            {
                world.add<TermVel>(entity, {2.f, 0.f, 0.f});
            }
        }

        world.update(0.016f);
        return world.state_hash();
    };

    EXPECT_EQ(run(1), run(8));
}
