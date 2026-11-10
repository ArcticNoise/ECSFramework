#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

struct MsgHit
{
    int damage;
};
ECS_MESSAGE(MsgHit);

struct MsgPing
{
    int value;
};
ECS_MESSAGE(MsgPing);

struct MsgNote
{
    int value;
};
ECS_COMPONENT_ONEFRAME(MsgNote);

namespace
{
    std::vector<int> g_hits;
    std::uint32_t g_seen = 0;
    ecs::EStatus g_strip_emit = ecs::EStatus::Ok;

    ecs::World make_world(std::uint32_t threads = 1, bool strict = false)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        config.strict_unspecified_conflicts = strict;
        return ecs::World{config};
    }

    struct AMsgEmit
    {
        static constexpr const char* ecs_name = "AMsgEmit";
        using Writes = ecs::Writes<MsgHit>;

        void update(ecs::SystemContext& ctx)
        {
            ASSERT_EQ(ctx.emit<MsgHit>({1}), ecs::EStatus::Ok);
        }
    };

    struct BMsgEmit
    {
        static constexpr const char* ecs_name = "BMsgEmit";
        using Writes = ecs::Writes<MsgHit>;

        void update(ecs::SystemContext& ctx)
        {
            ASSERT_EQ(ctx.emit<MsgHit>({2}), ecs::EStatus::Ok);
        }
    };

    struct CMsgRead
    {
        static constexpr const char* ecs_name = "CMsgRead";
        using Reads = ecs::Reads<MsgHit>;

        void update(ecs::SystemContext& ctx)
        {
            g_hits.clear();
            ctx.each_message<MsgHit>(
                [&](const MsgHit& hit)
                {
                    g_hits.push_back(hit.damage);
                });
        }
    };

    struct AMsgEarlyRead
    {
        static constexpr const char* ecs_name = "AMsgEarlyRead";
        using Reads = ecs::Reads<MsgHit>;

        void update(ecs::SystemContext& ctx)
        {
            g_seen = ctx.message_count<MsgHit>();
        }
    };

    struct BMsgLaterEmit
    {
        static constexpr const char* ecs_name = "BMsgLaterEmit";
        using Writes = ecs::Writes<MsgHit>;

        void update(ecs::SystemContext& ctx)
        {
            ASSERT_EQ(ctx.emit<MsgHit>({9}), ecs::EStatus::Ok);
        }
    };

    struct MsgSelf
    {
        static constexpr const char* ecs_name = "MsgSelf";
        using Writes = ecs::Writes<MsgHit>;
        static std::uint32_t seen;

        void update(ecs::SystemContext& ctx)
        {
            ASSERT_EQ(ctx.emit<MsgHit>({4}), ecs::EStatus::Ok);
            seen = ctx.message_count<MsgHit>();
        }
    };

    std::uint32_t MsgSelf::seen = 0;

    struct MsgWriterRead
    {
        static constexpr const char* ecs_name = "MsgWriterRead";
        using Writes = ecs::Writes<MsgHit>;
        using DependsOn = ecs::DependsOn<AMsgEmit>;
        static std::uint32_t seen;

        void update(ecs::SystemContext& ctx)
        {
            seen = 0;
            ctx.each_message<MsgHit>(
                [&](const MsgHit&)
                {
                    ++seen;
                });
        }
    };

    std::uint32_t MsgWriterRead::seen = 0;

    struct MsgBadEmit
    {
        static constexpr const char* ecs_name = "MsgBadEmit";

        void update(ecs::SystemContext& ctx)
        {
            EXPECT_EQ(ctx.emit<MsgHit>({1}), ecs::EStatus::AccessConflict);
        }
    };

    struct MsgBadRead
    {
        static constexpr const char* ecs_name = "MsgBadRead";

        void update(ecs::SystemContext& ctx)
        {
            EXPECT_EQ(ctx.message_count<MsgHit>(), 0u);
            std::uint32_t n = 0;
            ctx.each_message<MsgHit>(
                [&](const MsgHit&)
                {
                    ++n;
                });
            EXPECT_EQ(n, 0u);
        }
    };

    struct MsgForeignEmit
    {
        static constexpr const char* ecs_name = "MsgForeignEmit";
        using Writes = ecs::Writes<MsgHit>;
        static ecs::World* other;

        void update(ecs::SystemContext&)
        {
            ASSERT_NE(other, nullptr);
            EXPECT_EQ(other->emit<MsgHit>({1}), ecs::EStatus::AccessConflict);
        }
    };

    ecs::World* MsgForeignEmit::other = nullptr;
} // namespace

TEST(Messages, EmitAndReadOutsideUpdate)
{
    ecs::World world;
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.emit<MsgHit>({7}), ecs::EStatus::Ok);
    EXPECT_EQ(world.message_count<MsgHit>(), 1u);

    std::vector<int> hits;
    world.each_message<MsgHit>(
        [&](const MsgHit& hit)
        {
            hits.push_back(hit.damage);
        });
    ASSERT_EQ(hits.size(), 1u);
    EXPECT_EQ(hits[0], 7);
}

TEST(Messages, ClearedAfterSuccessfulUpdate)
{
    ecs::World world;
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.emit<MsgHit>({3}), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(world.message_count<MsgHit>(), 0u);
}

TEST(Messages, PersistWhenUpdateStopsBeforeClear)
{
    ecs::World world;
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<MsgBadEmit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.emit<MsgHit>({5}), ecs::EStatus::Ok);
    EXPECT_EQ(world.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(world.message_count<MsgHit>(), 1u);
}

TEST(Messages, LaterReaderSeesEarlierEmitters)
{
    g_hits.clear();
    ecs::World world = make_world(1);
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<AMsgEmit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<BMsgEmit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<CMsgRead>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    ASSERT_EQ(g_hits.size(), 2u);
    EXPECT_EQ(g_hits[0], 1);
    EXPECT_EQ(g_hits[1], 2);
}

TEST(Messages, ParallelEmittersMergeInSystemIdOrder)
{
    std::vector<int> one_thread;
    {
        g_hits.clear();
        ecs::World world = make_world(1);
        ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_system<AMsgEmit>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_system<BMsgEmit>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_system<CMsgRead>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
        ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        one_thread = g_hits;
    }

    g_hits.clear();
    ecs::World world = make_world(2);
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<AMsgEmit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<BMsgEmit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<CMsgRead>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    ASSERT_EQ(g_hits, one_thread);
    ASSERT_EQ(g_hits.size(), 2u);
    EXPECT_EQ(g_hits[0], 1);
    EXPECT_EQ(g_hits[1], 2);
}

TEST(Messages, EmittersDoNotConflictInStrictMode)
{
    ecs::World world = make_world(2, true);
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<AMsgEmit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<BMsgEmit>(), ecs::EStatus::Ok);
    EXPECT_EQ(world.build(), ecs::EStatus::Ok);
}

TEST(Messages, EmitterAndReaderConflictInStrictMode)
{
    ecs::World world = make_world(1, true);
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<AMsgEmit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<CMsgRead>(), ecs::EStatus::Ok);
    EXPECT_EQ(world.build(), ecs::EStatus::AccessConflict);
    EXPECT_NE(std::string(world.last_error()).find("MsgHit"), std::string::npos);
}

TEST(Messages, EarlierReaderMissesThisFrame)
{
    g_seen = 99;
    ecs::World world = make_world(1);
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<AMsgEarlyRead>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<BMsgLaterEmit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(g_seen, 0u);
    EXPECT_EQ(world.message_count<MsgHit>(), 0u);
}

TEST(Messages, SameSystemDoesNotSeeItsPendingEmit)
{
    MsgSelf::seen = 99;
    ecs::World world;
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<MsgSelf>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(MsgSelf::seen, 0u);
}

TEST(Messages, WriterMayReadCommittedMessages)
{
    MsgWriterRead::seen = 0;
    ecs::World world;
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<AMsgEmit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<MsgWriterRead>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(MsgWriterRead::seen, 1u);
}

TEST(Messages, UndeclaredEmitIsAccessConflict)
{
    ecs::World world;
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<MsgBadEmit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    EXPECT_EQ(world.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_STREQ(world.last_error(), "MsgBadEmit write MsgHit");
}

TEST(Messages, UndeclaredReadIsAccessConflict)
{
    ecs::World world;
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<MsgBadRead>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    EXPECT_EQ(world.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_STREQ(world.last_error(), "MsgBadRead read MsgHit");
}

TEST(Messages, ResetClearsQueueAndKeepsRegistration)
{
    ecs::World world;
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.emit<MsgHit>({8}), ecs::EStatus::Ok);
    ASSERT_EQ(world.reset(), ecs::EStatus::Ok);
    EXPECT_EQ(world.message_count<MsgHit>(), 0u);
    ASSERT_EQ(world.emit<MsgHit>({8}), ecs::EStatus::Ok);
    EXPECT_EQ(world.message_count<MsgHit>(), 1u);
}

TEST(Messages, RegisterAfterBuildIsRejected)
{
    ecs::World world;
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    EXPECT_EQ(world.register_message<MsgPing>(), ecs::EStatus::WorldNotBuilt);
}

TEST(Messages, EmitUnregisteredIsInvalidComponent)
{
    ecs::World world;
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    EXPECT_EQ(world.emit<MsgHit>({1}), ecs::EStatus::InvalidComponent);
}

TEST(Messages, EmitBeforeBuildIsWorldNotBuilt)
{
    ecs::World world;
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    EXPECT_EQ(world.emit<MsgHit>({1}), ecs::EStatus::WorldNotBuilt);
}

TEST(Messages, CrossWorldEmitIsAccessConflict)
{
    ecs::World home;
    ecs::World other;
    ASSERT_EQ(home.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(other.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(other.build(), ecs::EStatus::Ok);
    MsgForeignEmit::other = &other;
    ASSERT_EQ(home.register_system<MsgForeignEmit>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.build(), ecs::EStatus::Ok);
    EXPECT_EQ(home.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_STREQ(home.last_error(), "MsgForeignEmit cross-world");
    EXPECT_EQ(other.message_count<MsgHit>(), 0u);
    MsgForeignEmit::other = nullptr;
}

TEST(Messages, EachMessageDoesNotVisitCallbackEmits)
{
    ecs::World world;
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_EQ(world.emit<MsgHit>({1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.emit<MsgHit>({2}), ecs::EStatus::Ok);

    std::vector<int> hits;
    world.each_message<MsgHit>(
        [&](const MsgHit& hit)
        {
            hits.push_back(hit.damage);

            if (hits.size() == 1)
            {
                ASSERT_EQ(world.emit<MsgHit>({10}), ecs::EStatus::Ok);
            }
        });

    ASSERT_EQ(hits.size(), 2u);
    EXPECT_EQ(hits[0], 1);
    EXPECT_EQ(hits[1], 2);
    EXPECT_EQ(world.message_count<MsgHit>(), 3u);
}

TEST(Messages, EmitDuringOneFrameStripIsInternal)
{
    g_strip_emit = ecs::EStatus::Ok;
    ecs::World world;
    ASSERT_EQ(world.register_component<MsgNote>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_message<MsgHit>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<MsgNote>(entity, {1}), ecs::EStatus::Ok);
    const auto observed = world.observer<ecs::OnRemoved<MsgNote>>(
        [&](ecs::Entity, const MsgNote&)
        {
            g_strip_emit = world.emit<MsgHit>({1});
        });
    ASSERT_TRUE(observed.has_value());
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(g_strip_emit, ecs::EStatus::Internal);
    EXPECT_EQ(world.message_count<MsgHit>(), 0u);
}
