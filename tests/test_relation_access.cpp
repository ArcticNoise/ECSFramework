#include <ecs/Reads.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>

#if defined(ECS_RELATION_TRACK_PLUGIN)
#include "cold_link.hpp"

#include <dlfcn.h>

using ColdTouch = void (*)(ecs::World&, int*);
#endif

struct RelSchedPos
{
    int value;
};
ECS_COMPONENT(RelSchedPos);

struct RelSchedLink
{
};
ECS_RELATION(RelSchedLink);

struct RelSchedOther
{
};
ECS_RELATION(RelSchedOther);

struct RelSchedChild
{
};
ECS_RELATION_CHILD(RelSchedChild);

namespace
{
    ecs::World make_world(std::uint32_t threads, bool strict = false)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        config.strict_unspecified_conflicts = strict;
        return ecs::World{config};
    }

    struct EarlierWriter
    {
        static constexpr const char* ecs_name = "ARelWriter";
        using Writes = ecs::Writes<RelSchedLink>;
        static ecs::Entity source;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.add_relation<RelSchedLink>(source, target));
        }
    };

    struct LaterReader
    {
        static constexpr const char* ecs_name = "BRelReader";
        using Reads = ecs::Reads<RelSchedLink>;
        static ecs::Entity source;
        static ecs::Entity target;
        static bool saw;

        void update(ecs::SystemContext& ctx)
        {
            saw = ctx.world().has_relation<RelSchedLink>(source, target);
        }
    };

    struct EarlyReader
    {
        static constexpr const char* ecs_name = "ARelEarlyRead";
        using Reads = ecs::Reads<RelSchedLink>;
        static ecs::Entity source;
        static ecs::Entity target;
        static bool saw_during;

        void update(ecs::SystemContext& ctx)
        {
            saw_during = ctx.world().has_relation<RelSchedLink>(source, target);
        }
    };

    struct LaterWriter
    {
        static constexpr const char* ecs_name = "BRelLaterWrite";
        using Writes = ecs::Writes<RelSchedLink>;
        static ecs::Entity source;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.add_relation<RelSchedLink>(source, target));
        }
    };

    struct StrictLow
    {
        static constexpr const char* ecs_name = "ARelStrict";
        using Writes = ecs::Writes<RelSchedLink>;

        void update(ecs::SystemContext&)
        {
        }
    };

    struct StrictHigh
    {
        static constexpr const char* ecs_name = "BRelStrict";
        using Reads = ecs::Reads<RelSchedLink>;

        void update(ecs::SystemContext&)
        {
        }
    };

    struct UndeclaredWrite
    {
        static constexpr const char* ecs_name = "RelUndeclaredWrite";
        static ecs::Entity source;
        static ecs::Entity target;
        static ecs::EStatus status;

        void update(ecs::SystemContext& ctx)
        {
            status = ctx.add_relation<RelSchedLink>(source, target);
        }
    };

    struct UndeclaredRemove
    {
        static constexpr const char* ecs_name = "RelUndeclaredRemove";
        static ecs::Entity source;
        static ecs::Entity target;
        static ecs::EStatus status;

        void update(ecs::SystemContext& ctx)
        {
            status = ctx.remove_relation<RelSchedLink>(source, target);
        }
    };

    struct UndeclaredRead
    {
        static constexpr const char* ecs_name = "RelUndeclaredRead";
        static ecs::Entity source;
        static ecs::Entity target;
        static bool saw;
        static int visits;
        static ecs::Entity found;

        void update(ecs::SystemContext& ctx)
        {
            saw = ctx.world().has_relation<RelSchedLink>(source, target);
            found = ctx.world().relation_target<RelSchedLink>(source);
            ctx.world().each_relation<RelSchedLink>(
                [](ecs::Entity, ecs::Entity)
                {
                    ++visits;
                });
        }
    };

    struct ReadOnly
    {
        static constexpr const char* ecs_name = "RelReadOnly";
        using Reads = ecs::Reads<RelSchedLink>;
        static ecs::Entity source;
        static ecs::Entity target;
        static ecs::EStatus status;
        static bool saw;

        void update(ecs::SystemContext& ctx)
        {
            saw = ctx.world().has_relation<RelSchedLink>(source, target);
            status = ctx.add_relation<RelSchedLink>(source, target);
        }
    };

    struct WriteAllowsRead
    {
        static constexpr const char* ecs_name = "RelWriteAllowsRead";
        using Writes = ecs::Writes<RelSchedLink>;
        static ecs::Entity source;
        static ecs::Entity target;
        static int visits;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.add_relation<RelSchedLink>(source, target));
            ctx.world().each_relation_from<RelSchedLink>(source,
                                                         [](ecs::Entity)
                                                         {
                                                             ++visits;
                                                         });
        }
    };

    struct DisjointLikes
    {
        static constexpr const char* ecs_name = "ADisjointLikes";
        using Writes = ecs::Writes<RelSchedLink>;
        static ecs::Entity source;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.create());
            static_cast<void>(ctx.add_relation<RelSchedLink>(source, target));
        }
    };

    struct DisjointFollows
    {
        static constexpr const char* ecs_name = "BDisjointFollows";
        using Writes = ecs::Writes<RelSchedOther>;
        static ecs::Entity source;
        static ecs::Entity target;
        static ecs::EntityIndex living;

        void update(ecs::SystemContext& ctx)
        {
            living = ctx.world().living_count();
            static_cast<void>(ctx.add_relation<RelSchedOther>(source, target));
        }
    };

    struct PosTouch
    {
        static constexpr const char* ecs_name = "APosTouch";
        using Writes = ecs::Writes<RelSchedPos>;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.create());
            ctx.each(
                [](RelSchedPos& pos)
                {
                    pos.value += 1;
                });
        }
    };

    struct LinkTouch
    {
        static constexpr const char* ecs_name = "BLinkTouch";
        using Writes = ecs::Writes<RelSchedLink>;
        static ecs::Entity source;
        static ecs::Entity target;
        static ecs::EntityIndex living;

        void update(ecs::SystemContext& ctx)
        {
            living = ctx.world().living_count();
            static_cast<void>(ctx.add_relation<RelSchedLink>(source, target));
        }
    };

    std::atomic<int> g_arrived{0};
    std::atomic<int> g_timed_out{0};

    void wait_for_peer()
    {
        g_arrived.fetch_add(1);

        const auto start = std::chrono::steady_clock::now();

        while (g_arrived.load() < 2)
        {
            if (std::chrono::steady_clock::now() - start > std::chrono::seconds(5))
            {
                g_timed_out.store(1);
                return;
            }
        }
    }

    struct PoolLikes
    {
        static constexpr const char* ecs_name = "APoolLikes";
        using Writes = ecs::Writes<RelSchedLink>;
        static ecs::Entity source;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            wait_for_peer();
            static_cast<void>(ctx.add_relation<RelSchedLink>(source, target));
        }
    };

    struct PoolFollows
    {
        static constexpr const char* ecs_name = "BPoolFollows";
        using Writes = ecs::Writes<RelSchedOther>;
        static ecs::Entity source;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            wait_for_peer();
            static_cast<void>(ctx.add_relation<RelSchedOther>(source, target));
        }
    };

    struct HashFirst
    {
        static constexpr const char* ecs_name = "AHashChild";
        using Writes = ecs::Writes<RelSchedChild>;
        static ecs::Entity child;
        static ecs::Entity parent;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.add_relation<RelSchedChild>(child, parent));
        }
    };

    struct HashSecond
    {
        static constexpr const char* ecs_name = "BHashChild";
        using Writes = ecs::Writes<RelSchedChild>;
        static ecs::Entity child;
        static ecs::Entity parent;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.add_relation<RelSchedChild>(child, parent));
        }
    };

#if defined(ECS_RELATION_TRACK_PLUGIN)
    struct ColdSameA
    {
        static constexpr const char* ecs_name = "AColdSame";
        using Reads = ecs::Reads<ColdLink>;
        static ColdTouch added;
        static ColdTouch changed;

        void update(ecs::SystemContext& ctx)
        {
            wait_for_peer();
            added(ctx.world(), nullptr);
            changed(ctx.world(), nullptr);
        }
    };

    struct ColdSameB
    {
        static constexpr const char* ecs_name = "BColdSame";
        using Reads = ecs::Reads<ColdLink>;
        static ColdTouch added;
        static ColdTouch changed;

        void update(ecs::SystemContext& ctx)
        {
            wait_for_peer();
            added(ctx.world(), nullptr);
            changed(ctx.world(), nullptr);
        }
    };

    struct ColdForeignA
    {
        static constexpr const char* ecs_name = "AColdForeign";
        using Reads = ecs::Reads<ColdLink>;
        static ecs::World* other;
        static ColdTouch added;
        static ColdTouch changed;

        void update(ecs::SystemContext&)
        {
            wait_for_peer();
            added(*other, nullptr);
            changed(*other, nullptr);
        }
    };

    struct ColdForeignB
    {
        static constexpr const char* ecs_name = "BColdForeign";
        using Reads = ecs::Reads<ColdLink>;
        static ecs::World* other;
        static ColdTouch added;
        static ColdTouch changed;

        void update(ecs::SystemContext&)
        {
            wait_for_peer();
            added(*other, nullptr);
            changed(*other, nullptr);
        }
    };

    struct ColdKill
    {
        static constexpr const char* ecs_name = "AColdKill";
        using Reads = ecs::Reads<ColdLink>;
        static ecs::World* other;
        static ColdTouch added;

        void update(ecs::SystemContext&)
        {
            added(*other, nullptr);
            *other = ecs::World{ecs::WorldConfig{}};
        }
    };
#endif

    struct HashOther
    {
        static constexpr const char* ecs_name = "CHashOther";
        using Writes = ecs::Writes<RelSchedOther>;
        static ecs::Entity source;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            static_cast<void>(ctx.add_relation<RelSchedOther>(source, target));
        }
    };

    ecs::Entity EarlierWriter::source{};
    ecs::Entity EarlierWriter::target{};
    ecs::Entity LaterReader::source{};
    ecs::Entity LaterReader::target{};
    bool LaterReader::saw = false;
    ecs::Entity EarlyReader::source{};
    ecs::Entity EarlyReader::target{};
    bool EarlyReader::saw_during = false;
    ecs::Entity LaterWriter::source{};
    ecs::Entity LaterWriter::target{};
    ecs::Entity UndeclaredWrite::source{};
    ecs::Entity UndeclaredWrite::target{};
    ecs::EStatus UndeclaredWrite::status = ecs::EStatus::Ok;
    ecs::Entity UndeclaredRemove::source{};
    ecs::Entity UndeclaredRemove::target{};
    ecs::EStatus UndeclaredRemove::status = ecs::EStatus::Ok;
    ecs::Entity UndeclaredRead::source{};
    ecs::Entity UndeclaredRead::target{};
    bool UndeclaredRead::saw = true;
    int UndeclaredRead::visits = 0;
    ecs::Entity UndeclaredRead::found{};
    ecs::Entity ReadOnly::source{};
    ecs::Entity ReadOnly::target{};
    ecs::EStatus ReadOnly::status = ecs::EStatus::Ok;
    bool ReadOnly::saw = false;
    ecs::Entity WriteAllowsRead::source{};
    ecs::Entity WriteAllowsRead::target{};
    int WriteAllowsRead::visits = 0;
    ecs::Entity DisjointLikes::source{};
    ecs::Entity DisjointLikes::target{};
    ecs::Entity DisjointFollows::source{};
    ecs::Entity DisjointFollows::target{};
    ecs::EntityIndex DisjointFollows::living = 0;
    ecs::Entity LinkTouch::source{};
    ecs::Entity LinkTouch::target{};
    ecs::EntityIndex LinkTouch::living = 0;
    ecs::Entity PoolLikes::source{};
    ecs::Entity PoolLikes::target{};
    ecs::Entity PoolFollows::source{};
    ecs::Entity PoolFollows::target{};
    ecs::Entity HashFirst::child{};
    ecs::Entity HashFirst::parent{};
    ecs::Entity HashSecond::child{};
    ecs::Entity HashSecond::parent{};
    ecs::Entity HashOther::source{};
    ecs::Entity HashOther::target{};
#if defined(ECS_RELATION_TRACK_PLUGIN)
    ColdTouch ColdSameA::added = nullptr;
    ColdTouch ColdSameA::changed = nullptr;
    ColdTouch ColdSameB::added = nullptr;
    ColdTouch ColdSameB::changed = nullptr;
    ecs::World* ColdForeignA::other = nullptr;
    ColdTouch ColdForeignA::added = nullptr;
    ColdTouch ColdForeignA::changed = nullptr;
    ecs::World* ColdForeignB::other = nullptr;
    ColdTouch ColdForeignB::added = nullptr;
    ColdTouch ColdForeignB::changed = nullptr;
    ecs::World* ColdKill::other = nullptr;
    ColdTouch ColdKill::added = nullptr;
#endif

    std::uint64_t hash_ordered(std::uint32_t threads)
    {
        ecs::World world = make_world(threads);
        EXPECT_EQ(world.register_relation<RelSchedChild>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<RelSchedOther>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<HashSecond>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<HashOther>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<HashFirst>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);

        HashFirst::child = world.create();
        HashFirst::parent = world.create();
        HashSecond::child = HashFirst::child;
        HashSecond::parent = world.create();
        HashOther::source = HashFirst::parent;
        HashOther::target = HashSecond::parent;
        EXPECT_EQ(world.update(0.016f), ecs::EStatus::Ok);
        EXPECT_EQ(world.relation_target<RelSchedChild>(HashFirst::child), HashSecond::parent);
        EXPECT_TRUE(world.has_relation<RelSchedOther>(HashOther::source, HashOther::target));
        return world.state_hash();
    }
} // namespace

TEST(RelationAccess, LaterReaderSeesEarlierWriter)
{
    LaterReader::saw = false;
    ecs::World world = make_world(4);
    ASSERT_EQ(world.register_relation<RelSchedLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<LaterReader>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<EarlierWriter>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_LT(world.system_id<EarlierWriter>().value(), world.system_id<LaterReader>().value());

    EarlierWriter::source = world.create();
    EarlierWriter::target = world.create();
    LaterReader::source = EarlierWriter::source;
    LaterReader::target = EarlierWriter::target;

    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_TRUE(LaterReader::saw);
    EXPECT_TRUE(world.has_relation<RelSchedLink>(EarlierWriter::source, EarlierWriter::target));
}

TEST(RelationAccess, EarlierReaderDoesNotSeeLaterWriter)
{
    EarlyReader::saw_during = true;
    ecs::World world = make_world(4);
    ASSERT_EQ(world.register_relation<RelSchedLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<LaterWriter>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<EarlyReader>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ASSERT_LT(world.system_id<EarlyReader>().value(), world.system_id<LaterWriter>().value());

    LaterWriter::source = world.create();
    LaterWriter::target = world.create();
    EarlyReader::source = LaterWriter::source;
    EarlyReader::target = LaterWriter::target;

    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_FALSE(EarlyReader::saw_during);
    EXPECT_TRUE(world.has_relation<RelSchedLink>(LaterWriter::source, LaterWriter::target));
}

TEST(RelationAccess, StrictConflictNamesTheRelation)
{
    ecs::World world = make_world(1, true);
    ASSERT_EQ(world.register_relation<RelSchedLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<StrictHigh>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<StrictLow>(), ecs::EStatus::Ok);
    EXPECT_EQ(world.build(), ecs::EStatus::AccessConflict);
    ASSERT_NE(world.last_error(), nullptr);
    const std::string msg{world.last_error()};
    EXPECT_NE(msg.find("ARelStrict"), std::string::npos);
    EXPECT_NE(msg.find("BRelStrict"), std::string::npos);
    EXPECT_NE(msg.find("RelSchedLink"), std::string::npos);
}

TEST(RelationAccess, UndeclaredWriteDoesNotLink)
{
    UndeclaredWrite::status = ecs::EStatus::Ok;
    ecs::World world = make_world(2);
    ASSERT_EQ(world.register_relation<RelSchedLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<UndeclaredWrite>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    UndeclaredWrite::source = world.create();
    UndeclaredWrite::target = world.create();

    EXPECT_EQ(world.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(UndeclaredWrite::status, ecs::EStatus::AccessConflict);
    EXPECT_FALSE(
        world.has_relation<RelSchedLink>(UndeclaredWrite::source, UndeclaredWrite::target));
    const std::string msg = world.last_error() != nullptr ? world.last_error() : "";
    EXPECT_NE(msg.find("RelUndeclaredWrite"), std::string::npos);
    EXPECT_NE(msg.find("write"), std::string::npos);
    EXPECT_NE(msg.find("RelSchedLink"), std::string::npos);
}

TEST(RelationAccess, UndeclaredRemoveLeavesThePair)
{
    UndeclaredRemove::status = ecs::EStatus::Ok;
    ecs::World world = make_world(1);
    ASSERT_EQ(world.register_relation<RelSchedLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<UndeclaredRemove>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    UndeclaredRemove::source = world.create();
    UndeclaredRemove::target = world.create();
    ASSERT_EQ(world.add_relation<RelSchedLink>(UndeclaredRemove::source, UndeclaredRemove::target),
              ecs::EStatus::Ok);

    EXPECT_EQ(world.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(UndeclaredRemove::status, ecs::EStatus::AccessConflict);
    EXPECT_TRUE(
        world.has_relation<RelSchedLink>(UndeclaredRemove::source, UndeclaredRemove::target));
}

TEST(RelationAccess, UndeclaredReadDoesNotWalk)
{
    UndeclaredRead::saw = true;
    UndeclaredRead::visits = 0;
    UndeclaredRead::found = ecs::Entity{9, 9};
    ecs::World world = make_world(1);
    ASSERT_EQ(world.register_relation<RelSchedLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<UndeclaredRead>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    UndeclaredRead::source = world.create();
    UndeclaredRead::target = world.create();
    ASSERT_EQ(world.add_relation<RelSchedLink>(UndeclaredRead::source, UndeclaredRead::target),
              ecs::EStatus::Ok);

    EXPECT_EQ(world.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_FALSE(UndeclaredRead::saw);
    EXPECT_EQ(UndeclaredRead::visits, 0);
    EXPECT_TRUE(UndeclaredRead::found.is_null());
    EXPECT_TRUE(world.has_relation<RelSchedLink>(UndeclaredRead::source, UndeclaredRead::target));
    const std::string msg = world.last_error() != nullptr ? world.last_error() : "";
    EXPECT_NE(msg.find("read"), std::string::npos);
    EXPECT_NE(msg.find("RelSchedLink"), std::string::npos);
}

TEST(RelationAccess, ReadDeclarationDoesNotAllowWrite)
{
    ReadOnly::status = ecs::EStatus::Ok;
    ReadOnly::saw = false;
    ecs::World world = make_world(1);
    ASSERT_EQ(world.register_relation<RelSchedLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<ReadOnly>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    ReadOnly::source = world.create();
    ReadOnly::target = world.create();
    ASSERT_EQ(world.add_relation<RelSchedLink>(ReadOnly::source, ReadOnly::target),
              ecs::EStatus::Ok);

    EXPECT_EQ(world.update(0.016f), ecs::EStatus::AccessConflict);
    EXPECT_TRUE(ReadOnly::saw);
    EXPECT_EQ(ReadOnly::status, ecs::EStatus::AccessConflict);
    EXPECT_TRUE(world.has_relation<RelSchedLink>(ReadOnly::source, ReadOnly::target));
}

TEST(RelationAccess, WriteDeclarationAllowsTheReadApis)
{
    WriteAllowsRead::visits = 0;
    ecs::World world = make_world(1);
    ASSERT_EQ(world.register_relation<RelSchedLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<WriteAllowsRead>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    WriteAllowsRead::source = world.create();
    WriteAllowsRead::target = world.create();
    const ecs::Entity existing = world.create();
    ASSERT_EQ(world.add_relation<RelSchedLink>(WriteAllowsRead::source, existing),
              ecs::EStatus::Ok);

    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(WriteAllowsRead::visits, 1);
    EXPECT_TRUE(world.has_relation<RelSchedLink>(WriteAllowsRead::source, WriteAllowsRead::target));
    EXPECT_TRUE(world.has_relation<RelSchedLink>(WriteAllowsRead::source, existing));
}

TEST(RelationAccess, DisjointRelationsShareAWave)
{
    DisjointFollows::living = 99;
    ecs::World world = make_world(4);
    ASSERT_EQ(world.register_relation<RelSchedLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_relation<RelSchedOther>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<DisjointFollows>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<DisjointLikes>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    DisjointLikes::source = world.create();
    DisjointLikes::target = world.create();
    DisjointFollows::source = DisjointLikes::source;
    DisjointFollows::target = DisjointLikes::target;
    const ecs::EntityIndex before = world.living_count();

    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(DisjointFollows::living, before);
    EXPECT_EQ(world.living_count(), before + 1);
    EXPECT_TRUE(world.has_relation<RelSchedLink>(DisjointLikes::source, DisjointLikes::target));
    EXPECT_TRUE(
        world.has_relation<RelSchedOther>(DisjointFollows::source, DisjointFollows::target));
}

TEST(RelationAccess, ComponentIdDoesNotAliasRelationId)
{
    LinkTouch::living = 99;
    ecs::World world = make_world(4);
    ASSERT_EQ(world.register_component<RelSchedPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_relation<RelSchedLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<LinkTouch>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<PosTouch>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity tagged = world.create();
    ASSERT_EQ(world.add<RelSchedPos>(tagged, {1}), ecs::EStatus::Ok);
    LinkTouch::source = tagged;
    LinkTouch::target = world.create();
    const ecs::EntityIndex before = world.living_count();

    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(LinkTouch::living, before);
    EXPECT_EQ(world.living_count(), before + 1);
    ASSERT_NE(world.get<RelSchedPos>(tagged), nullptr);
    EXPECT_EQ(world.get<RelSchedPos>(tagged)->value, 2);
    EXPECT_TRUE(world.has_relation<RelSchedLink>(LinkTouch::source, LinkTouch::target));
}

TEST(RelationAccess, RelationOnlySystemsRunTogether)
{
    g_arrived.store(0);
    g_timed_out.store(0);
    ecs::World world = make_world(4);
    ASSERT_EQ(world.register_relation<RelSchedLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_relation<RelSchedOther>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<PoolFollows>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<PoolLikes>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    PoolLikes::source = world.create();
    PoolLikes::target = world.create();
    PoolFollows::source = world.create();
    PoolFollows::target = world.create();

    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(g_timed_out.load(), 0);
    EXPECT_EQ(g_arrived.load(), 2);
    EXPECT_TRUE(world.has_relation<RelSchedLink>(PoolLikes::source, PoolLikes::target));
    EXPECT_TRUE(world.has_relation<RelSchedOther>(PoolFollows::source, PoolFollows::target));
}

#if defined(ECS_RELATION_TRACK_PLUGIN)
int count_added_after(ecs::World& world, ColdTouch touch)
{
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    EXPECT_EQ(world.add_relation<ColdLink>(source, target), ecs::EStatus::Ok);
    int added = 0;
    touch(world, &added);
    EXPECT_TRUE(world.has_relation<ColdLink>(source, target));
    return added;
}
#endif

#if defined(ECS_RELATION_TRACK_PLUGIN)
TEST(RelationAccess, ReadersSetMarksBeforeInterestAndDoNotKeepTheStore)
{
    ecs::World home = make_world(4);
    ASSERT_EQ(home.register_relation<ColdLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.register_system<ColdSameB>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.register_system<ColdSameA>(), ecs::EStatus::Ok);
    ASSERT_EQ(home.build(), ecs::EStatus::Ok);

    ecs::World other = make_world(1);
    ASSERT_EQ(other.register_relation<ColdLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(other.build(), ecs::EStatus::Ok);

    ecs::World victim = make_world(1);
    ASSERT_EQ(victim.register_relation<ColdLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(victim.build(), ecs::EStatus::Ok);

    ecs::World killer = make_world(1);
    ASSERT_EQ(killer.register_relation<ColdLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(killer.register_system<ColdKill>(), ecs::EStatus::Ok);
    ASSERT_EQ(killer.build(), ecs::EStatus::Ok);

    ecs::World foreign_home = make_world(4);
    ASSERT_EQ(foreign_home.register_relation<ColdLink>(), ecs::EStatus::Ok);
    ASSERT_EQ(foreign_home.register_system<ColdForeignB>(), ecs::EStatus::Ok);
    ASSERT_EQ(foreign_home.register_system<ColdForeignA>(), ecs::EStatus::Ok);
    ASSERT_EQ(foreign_home.build(), ecs::EStatus::Ok);

    void* library = dlopen(ECS_RELATION_TRACK_PLUGIN, RTLD_NOW);
    ASSERT_NE(library, nullptr) << dlerror();
    auto added = reinterpret_cast<ColdTouch>(dlsym(library, "ecs_cold_each_added"));
    auto changed = reinterpret_cast<ColdTouch>(dlsym(library, "ecs_cold_each_changed"));
    ASSERT_NE(added, nullptr);
    ASSERT_NE(changed, nullptr);
    ColdSameA::added = ColdSameB::added = added;
    ColdSameA::changed = ColdSameB::changed = changed;
    ColdForeignA::added = ColdForeignB::added = added;
    ColdForeignA::changed = ColdForeignB::changed = changed;
    ColdForeignA::other = ColdForeignB::other = &other;
    ColdKill::added = added;
    ColdKill::other = &victim;

    g_arrived.store(0);
    g_timed_out.store(0);
    ASSERT_EQ(home.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(g_timed_out.load(), 0);
    EXPECT_EQ(g_arrived.load(), 2);
    EXPECT_EQ(count_added_after(home, added), 1);

    g_arrived.store(0);
    g_timed_out.store(0);
    ASSERT_EQ(foreign_home.update(0.016f), ecs::EStatus::Ok);
    EXPECT_EQ(g_timed_out.load(), 0);
    EXPECT_EQ(g_arrived.load(), 2);
    EXPECT_EQ(count_added_after(other, added), 1);

    ASSERT_EQ(killer.update(0.016f), ecs::EStatus::Ok);
}
#endif

TEST(RelationAccess, ThreadCountDoesNotChangeHash)
{
    const std::uint64_t one = hash_ordered(1);
    const std::uint64_t many = hash_ordered(8);
    EXPECT_EQ(one, many);
    EXPECT_NE(one, 0u);
}
