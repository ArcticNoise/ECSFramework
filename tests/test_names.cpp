#include "testing.hpp"

#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

struct NamePos
{
    int v;
};
ECS_COMPONENT(NamePos);

struct NameLink
{
    int w;
};
ECS_RELATION(NameLink);

struct NameItem
{
    int n;
};
ECS_ARRAY(NameItem);

namespace
{
    ecs::WorldConfig cfg(std::uint32_t threads = 1, std::uint32_t chunk_bytes = 16 * 1024)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        config.max_entities = 1024;
        config.chunk_bytes = chunk_bytes;
        return config;
    }

    ecs::World make_world(std::uint32_t threads = 1, std::uint32_t chunk_bytes = 16 * 1024)
    {
        ecs::World world(cfg(threads, chunk_bytes));
        EXPECT_EQ(world.register_component<NamePos>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        return world;
    }

    [[nodiscard]] std::uint32_t blob_version(const std::vector<std::byte>& bytes)
    {
        std::uint32_t version = 0;
        EXPECT_GE(bytes.size(), 8u);
        std::memcpy(&version, bytes.data() + 4, sizeof(version));
        return version;
    }

    int g_name_missed = 0;

    struct NameDefer
    {
        ECS_SYSTEM(NameDefer, ecs::EPhase::Update);
        using Reads = ecs::Reads<NamePos>;

        void update(ecs::SystemContext& ctx)
        {
            ctx.each(
                [&](ecs::Entity entity, const NamePos& pos)
                {
                    const std::string text = "s" + std::to_string(pos.v);
                    g_name_missed += ctx.name(entity).empty() ? 1 : 0;
                    g_name_missed += ctx.find_by_name(text).is_null() ? 1 : 0;
                    const ecs::EStatus status = ctx.set_name(entity, text);

                    if (status != ecs::EStatus::Ok)
                    {
                        g_name_missed += 100;
                    }
                });
        }
    };

    ecs::World* g_other = nullptr;
    ecs::Entity g_foreign{};
    ecs::EStatus g_cross = ecs::EStatus::Ok;

    struct NameCross
    {
        ECS_SYSTEM(NameCross, ecs::EPhase::Update);

        void update(ecs::SystemContext&)
        {
            g_cross = g_other->set_name(g_foreign, "foreign");
        }
    };
} // namespace

TEST(Names, SetGetFindClearAndUniqueness)
{
    ecs::World bare(cfg());
    const ecs::Entity early = bare.create();
    EXPECT_FALSE(ecs::testing::names_allocated(bare));
    EXPECT_EQ(bare.set_name(early, ""), ecs::EStatus::InvalidComponent);
    EXPECT_EQ(bare.set_name(early, std::string(ecs::kMaxEntityName + 1, 'x')),
              ecs::EStatus::CapacityExceeded);
    EXPECT_FALSE(ecs::testing::names_allocated(bare));
    EXPECT_EQ(bare.set_name(early, "early"), ecs::EStatus::Ok);
    EXPECT_TRUE(ecs::testing::names_allocated(bare));
    EXPECT_EQ(bare.name(early), "early");
    EXPECT_EQ(bare.find_by_name("early"), early);

    ecs::World world = make_world();
    ecs::World twin = make_world();
    const ecs::Entity alpha = world.create();
    const ecs::Entity beta = world.create();
    EXPECT_EQ(twin.create().index, alpha.index);
    EXPECT_EQ(twin.create().index, beta.index);
    EXPECT_EQ(world.state_hash(), twin.state_hash());
    EXPECT_TRUE(world.name(alpha).empty());
    EXPECT_TRUE(world.find_by_name("hero").is_null());
    EXPECT_EQ(world.clear_name(alpha), ecs::EStatus::Ok);
    EXPECT_FALSE(ecs::testing::names_allocated(world));

    ASSERT_EQ(world.set_name(alpha, "hero"), ecs::EStatus::Ok);
    EXPECT_EQ(world.name(alpha), "hero");
    EXPECT_EQ(world.find_by_name("hero"), alpha);
    const std::string_view held = world.name(alpha);
    EXPECT_EQ(world.set_name(alpha, "hero"), ecs::EStatus::Ok);
    EXPECT_EQ(held, "hero");
    EXPECT_EQ(world.set_name(beta, "hero"), ecs::EStatus::AlreadyExists);
    EXPECT_TRUE(world.name(beta).empty());
    EXPECT_EQ(world.name(alpha), "hero");
    EXPECT_NE(world.state_hash(), twin.state_hash());

    ASSERT_EQ(world.set_name(alpha, "renamed"), ecs::EStatus::Ok);
    EXPECT_TRUE(world.find_by_name("hero").is_null());
    EXPECT_EQ(world.find_by_name("renamed"), alpha);
    ASSERT_EQ(world.set_name(beta, "hero"), ecs::EStatus::Ok);
    EXPECT_EQ(world.clear_name(beta), ecs::EStatus::Ok);
    EXPECT_TRUE(world.name(beta).empty());
    EXPECT_TRUE(world.find_by_name("hero").is_null());
    EXPECT_EQ(world.find_by_name("renamed"), alpha);

    const std::string_view nulled("a\0b", 3);
    ASSERT_EQ(world.set_name(beta, nulled), ecs::EStatus::Ok);
    EXPECT_EQ(world.name(beta), nulled);
    EXPECT_EQ(world.find_by_name(nulled), beta);
    EXPECT_EQ(world.set_name(ecs::kNullEntity, "nope"), ecs::EStatus::InvalidEntity);
    EXPECT_EQ(world.clear_name(ecs::kNullEntity), ecs::EStatus::InvalidEntity);
    EXPECT_TRUE(world.name(ecs::kNullEntity).empty());
    EXPECT_TRUE(world.find_by_name("").is_null());

    const std::string full(ecs::kMaxEntityName, 'q');
    EXPECT_EQ(world.set_name(beta, full), ecs::EStatus::Ok);
    EXPECT_EQ(world.name(beta), full);
    EXPECT_EQ(world.set_name(beta, std::string(ecs::kMaxEntityName + 1, 'q')),
              ecs::EStatus::CapacityExceeded);
    EXPECT_EQ(world.name(beta), full);
}

TEST(Names, DestroyReuseStaleAndReset)
{
    ecs::World world = make_world();
    ecs::World twin = make_world();
    const ecs::Entity first = world.create();
    EXPECT_EQ(twin.create().index, first.index);
    ASSERT_EQ(world.add<NamePos>(first, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_name(first, "hero"), ecs::EStatus::Ok);
    bool saw_empty = false;
    bool saw_alive = false;
    ASSERT_EQ(world
                  .observer<ecs::OnRemoved<NamePos>>(
                      [&](ecs::Entity entity, const NamePos&)
                      {
                          saw_empty = world.name(entity).empty();
                          saw_alive = world.alive(entity);
                      })
                  .status(),
              ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(first), ecs::EStatus::Ok);
    EXPECT_TRUE(saw_empty);
    EXPECT_TRUE(saw_alive);
    EXPECT_TRUE(world.name(first).empty());
    EXPECT_TRUE(world.find_by_name("hero").is_null());

    const ecs::Entity reused = world.create();
    EXPECT_EQ(reused.index, first.index);
    EXPECT_NE(reused.generation, first.generation);
    EXPECT_TRUE(world.name(first).empty());
    EXPECT_TRUE(world.name(reused).empty());
    ASSERT_EQ(world.set_name(reused, "next"), ecs::EStatus::Ok);
    EXPECT_TRUE(world.name(first).empty());
    EXPECT_EQ(world.name(reused), "next");
    EXPECT_EQ(world.find_by_name("next"), reused);
    EXPECT_TRUE(world.find_by_name("hero").is_null());

    EXPECT_EQ(world.set_name(first, "ghost"), ecs::EStatus::InvalidEntity);
    EXPECT_EQ(world.set_name(reused, "next"), ecs::EStatus::Ok);
    ASSERT_EQ(world.reset(), ecs::EStatus::Ok);
    EXPECT_FALSE(ecs::testing::names_allocated(world));
    ecs::World fresh = make_world();
    EXPECT_EQ(world.state_hash(), fresh.state_hash());
    EXPECT_TRUE(world.find_by_name("next").is_null());
    EXPECT_EQ(twin.living_count(), 1u);
}

TEST(Names, DeferredEachUpdateAndPending)
{
    ecs::World world = make_world();
    const ecs::Entity row = world.create();
    ASSERT_EQ(world.add<NamePos>(row, {3}), ecs::EStatus::Ok);
    world.query<NamePos>().each(
        [&](ecs::Entity entity, NamePos&)
        {
            EXPECT_TRUE(world.name(entity).empty());
            EXPECT_EQ(world.set_name(entity, "later"), ecs::EStatus::Ok);
            EXPECT_TRUE(world.find_by_name("later").is_null());
            EXPECT_TRUE(world.name(entity).empty());
        });
    EXPECT_EQ(world.name(row), "later");
    EXPECT_EQ(world.find_by_name("later"), row);

    world.query<NamePos>().each(
        [&](ecs::Entity entity, NamePos&)
        {
            EXPECT_EQ(world.name(entity), "later");
            EXPECT_EQ(world.clear_name(entity), ecs::EStatus::Ok);
            EXPECT_EQ(world.name(entity), "later");
        });
    EXPECT_TRUE(world.name(row).empty());
    EXPECT_TRUE(world.find_by_name("later").is_null());

    ecs::Entity pending = ecs::kNullEntity;
    world.query<NamePos>().each(
        [&](ecs::Entity, NamePos&)
        {
            pending = world.create();
            EXPECT_EQ(world.set_name(pending, "pend"), ecs::EStatus::Ok);
            EXPECT_TRUE(world.find_by_name("pend").is_null());
        });
    const ecs::Entity realized = world.find_by_name("pend");
    EXPECT_FALSE(realized.is_null());
    EXPECT_NE(realized, pending);
    EXPECT_EQ(world.name(pending), "pend");
    EXPECT_EQ(world.name(realized), "pend");

    const ecs::Entity other = world.create();
    ASSERT_EQ(world.add<NamePos>(other, {4}), ecs::EStatus::Ok);
    world.query<NamePos>().each(
        [&](ecs::Entity entity, NamePos&)
        {
            static_cast<void>(world.set_name(entity, "shared"));
        });
    EXPECT_EQ(world.last_status(), ecs::EStatus::AlreadyExists);
    EXPECT_FALSE(world.find_by_name("shared").is_null());
    const int named = (world.name(row) == "shared" ? 1 : 0) +
                      (world.name(other) == "shared" ? 1 : 0) +
                      (world.name(realized) == "shared" ? 1 : 0);
    EXPECT_EQ(named, 1);

    const ecs::Entity dead = world.create();
    ASSERT_EQ(world.destroy(dead), ecs::EStatus::Ok);
    world.query<NamePos>().each(
        [&](ecs::Entity, NamePos&)
        {
            EXPECT_EQ(world.set_name(dead, "ghost"), ecs::EStatus::Ok);
        });
    EXPECT_EQ(world.last_status(), ecs::EStatus::InvalidEntity);
    EXPECT_TRUE(world.find_by_name("ghost").is_null());

    ecs::World updated(cfg());
    ASSERT_EQ(updated.register_component<NamePos>(), ecs::EStatus::Ok);
    ASSERT_EQ(updated.register_system<NameDefer>(), ecs::EStatus::Ok);
    ASSERT_EQ(updated.build(), ecs::EStatus::Ok);
    const ecs::Entity tagged = updated.create();
    ASSERT_EQ(updated.add<NamePos>(tagged, {9}), ecs::EStatus::Ok);
    g_name_missed = 0;
    ASSERT_EQ(updated.update(0.f), ecs::EStatus::Ok);
    EXPECT_EQ(g_name_missed, 2);
    EXPECT_EQ(updated.name(tagged), "s9");
    EXPECT_EQ(updated.find_by_name("s9"), tagged);

    ecs::World left(cfg());
    ecs::World right(cfg());
    ASSERT_EQ(left.register_system<NameCross>(), ecs::EStatus::Ok);
    ASSERT_EQ(left.build(), ecs::EStatus::Ok);
    const ecs::Entity home = left.create();
    const ecs::Entity away = right.create();
    ASSERT_EQ(left.set_name(home, "home"), ecs::EStatus::Ok);
    g_other = &right;
    g_foreign = away;
    g_cross = ecs::EStatus::Ok;
    ASSERT_EQ(left.update(0.f), ecs::EStatus::AccessConflict);
    EXPECT_EQ(g_cross, ecs::EStatus::AccessConflict);
    EXPECT_EQ(left.name(home), "home");
    EXPECT_TRUE(right.name(away).empty());
    EXPECT_FALSE(ecs::testing::names_allocated(right));
}

TEST(Names, ParallelEachIsDeterministic)
{
    constexpr int kCount = 64;
    const std::uint32_t threads[] = {1, 2, 8};
    std::uint64_t serial_hash = 0;
    std::vector<std::string> serial_names;
    std::string serial_winner;

    for (std::uint32_t thread_count : threads)
    {
        ecs::World world = make_world(thread_count, 64);
        std::vector<ecs::Entity> rows;
        rows.reserve(static_cast<std::size_t>(kCount));

        for (int i = 0; i < kCount; ++i)
        {
            const ecs::Entity entity = world.create();
            ASSERT_EQ(world.add<NamePos>(entity, {i}), ecs::EStatus::Ok);
            rows.push_back(entity);
        }

        ASSERT_GT(kCount, static_cast<int>(ecs::testing::chunk_capacity(world, rows.front())));
        std::atomic<int> errors{0};
        world.query<const NamePos>().parallel_each(
            [&](ecs::Entity entity, const NamePos& pos)
            {
                char buf[16]{};
                const int wrote = std::snprintf(buf, sizeof(buf), "n%d", pos.v);

                if (wrote <= 0 ||
                    world.set_name(entity,
                                   std::string_view(buf, static_cast<std::size_t>(wrote))) !=
                        ecs::EStatus::Ok ||
                    !world.find_by_name(std::string_view(buf, static_cast<std::size_t>(wrote)))
                         .is_null())
                {
                    errors.fetch_add(1);
                }
            });
        EXPECT_EQ(errors.load(), 0);

        std::vector<std::string> names;
        names.reserve(rows.size());

        for (ecs::Entity entity : rows)
        {
            names.emplace_back(world.name(entity));
            EXPECT_EQ(world.find_by_name(names.back()), entity);
        }

        world.query<const NamePos>().parallel_each(
            [&](ecs::Entity entity, const NamePos&)
            {
                static_cast<void>(world.set_name(entity, "same"));
            });
        const ecs::Entity winner = world.find_by_name("same");
        EXPECT_FALSE(winner.is_null());
        int holders = 0;

        for (ecs::Entity entity : rows)
        {
            if (world.name(entity) == "same")
            {
                ++holders;
            }
        }

        EXPECT_EQ(holders, 1);

        if (thread_count == 1)
        {
            serial_hash = world.state_hash();
            serial_names = names;
            serial_winner = std::string(world.name(winner));
        }
        else
        {
            EXPECT_EQ(names, serial_names);
            EXPECT_EQ(world.state_hash(), serial_hash);
            EXPECT_EQ(world.name(winner), serial_winner);
        }
    }
}

TEST(Names, EnableArraysCloneAndPrefabStayIndependent)
{
    ecs::World world(cfg());
    ASSERT_EQ(world.register_component<NamePos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_array<NameItem>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity entity = world.create();
    ASSERT_EQ(world.add<NamePos>(entity, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_name(entity, "kept"), ecs::EStatus::Ok);
    ASSERT_EQ(world.array_resize<NameItem>(entity, 2), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_enabled(entity, false), ecs::EStatus::Ok);
    EXPECT_EQ(world.name(entity), "kept");
    EXPECT_EQ(world.find_by_name("kept"), entity);
    EXPECT_EQ(world.array_count<NameItem>(entity), 2u);
    EXPECT_EQ(world.query<NamePos>().count(), 0u);
    ASSERT_EQ(world.array_resize<NameItem>(entity, 0), ecs::EStatus::Ok);
    EXPECT_EQ(world.name(entity), "kept");
    ASSERT_EQ(world.array_resize<NameItem>(entity, 1), ecs::EStatus::Ok);
    ASSERT_EQ(world.clear_name(entity), ecs::EStatus::Ok);
    EXPECT_EQ(world.array_count<NameItem>(entity), 1u);
    ASSERT_EQ(world.set_name(entity, "kept"), ecs::EStatus::Ok);

    const ecs::Entity copied = world.clone(entity);
    EXPECT_FALSE(copied.is_null());
    EXPECT_TRUE(world.name(copied).empty());
    EXPECT_EQ(world.find_by_name("kept"), entity);
    EXPECT_EQ(world.array_count<NameItem>(copied), 1u);
    EXPECT_FALSE(world.is_enabled(copied));

    const ecs::PrefabId prefab = world.create_prefab();
    ASSERT_EQ(world.prefab_set<NamePos>(prefab, {4}), ecs::EStatus::Ok);
    const ecs::Entity spawned = world.instantiate(prefab);
    EXPECT_FALSE(spawned.is_null());
    EXPECT_TRUE(world.name(spawned).empty());
    EXPECT_EQ(world.find_by_name("kept"), entity);
    EXPECT_EQ(world.get<NamePos>(spawned)->v, 4);

    ecs::World moved = std::move(world);
    EXPECT_EQ(moved.find_by_name("kept"), entity);
    EXPECT_EQ(moved.name(entity), "kept");
}

TEST(Names, SaveLoadVersionsAppendAndFailure)
{
    auto prepared = [](bool relation, bool array)
    {
        ecs::World world(cfg());
        EXPECT_EQ(world.register_component<NamePos>(), ecs::EStatus::Ok);

        if (relation)
        {
            EXPECT_EQ(world.register_relation<NameLink>(), ecs::EStatus::Ok);
        }

        if (array)
        {
            EXPECT_EQ(world.register_array<NameItem>(), ecs::EStatus::Ok);
        }

        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        return world;
    };
    auto load_old = [](const std::vector<std::byte>& bytes, bool disabled, bool array_present)
    {
        ecs::World loaded(cfg());
        EXPECT_EQ(loaded.register_component<NamePos>(), ecs::EStatus::Ok);
        EXPECT_EQ(loaded.register_relation<NameLink>(), ecs::EStatus::Ok);
        EXPECT_EQ(loaded.register_array<NameItem>(), ecs::EStatus::Ok);
        EXPECT_EQ(loaded.build(), ecs::EStatus::Ok);
        EXPECT_EQ(loaded.load(bytes), ecs::EStatus::Ok);
        const ecs::Entity entity{1, 0};
        EXPECT_TRUE(loaded.alive(entity));
        EXPECT_TRUE(loaded.name(entity).empty());
        EXPECT_TRUE(loaded.find_by_name("kept").is_null());
        EXPECT_FALSE(ecs::testing::names_allocated(loaded));
        EXPECT_EQ(loaded.is_enabled(entity), !disabled);
        EXPECT_EQ(loaded.array_count<NameItem>(entity), array_present ? 1u : 0u);
    };

    ecs::World version1_world = prepared(false, false);
    const ecs::Entity bare = version1_world.create();
    ASSERT_EQ(version1_world.add<NamePos>(bare, {2}), ecs::EStatus::Ok);
    const auto version1 = version1_world.save();
    ASSERT_TRUE(version1.has_value());
    EXPECT_EQ(blob_version(version1.value()), 1u);

    ecs::World version2_world = prepared(true, false);
    const ecs::Entity linked = version2_world.create();
    ASSERT_EQ(version2_world.add<NamePos>(linked, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(version2_world.add_relation<NameLink>(linked, linked, NameLink{3}), ecs::EStatus::Ok);
    const auto version2 = version2_world.save();
    ASSERT_TRUE(version2.has_value());
    EXPECT_EQ(blob_version(version2.value()), 2u);

    ASSERT_EQ(version2_world.set_enabled(linked, false), ecs::EStatus::Ok);
    const auto version3 = version2_world.save();
    ASSERT_TRUE(version3.has_value());
    EXPECT_EQ(blob_version(version3.value()), 3u);

    ecs::World plain = prepared(true, true);
    const ecs::Entity row = plain.create();
    ASSERT_EQ(plain.add<NamePos>(row, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(plain.add_relation<NameLink>(row, row, NameLink{3}), ecs::EStatus::Ok);
    ASSERT_EQ(plain.set_enabled(row, false), ecs::EStatus::Ok);
    ASSERT_EQ(plain.array_resize<NameItem>(row, 1), ecs::EStatus::Ok);
    const auto version4 = plain.save();
    ASSERT_TRUE(version4.has_value());
    EXPECT_EQ(blob_version(version4.value()), 4u);

    load_old(version1.value(), false, false);
    load_old(version2.value(), false, false);
    load_old(version3.value(), true, false);
    load_old(version4.value(), true, true);

    ecs::World solo = prepared(false, false);
    const ecs::Entity solo_row = solo.create();
    ASSERT_EQ(solo.add<NamePos>(solo_row, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(solo.set_name(solo_row, "solo"), ecs::EStatus::Ok);
    const auto solo_blob = solo.save();
    ASSERT_TRUE(solo_blob.has_value());
    EXPECT_EQ(blob_version(solo_blob.value()), 5u);
    ecs::World solo_loaded = prepared(false, false);
    ASSERT_EQ(solo_loaded.load(solo_blob.value()), ecs::EStatus::Ok);
    EXPECT_EQ(solo_loaded.find_by_name("solo"), (ecs::Entity{1, 0}));
    EXPECT_EQ(solo_loaded.state_hash(), solo.state_hash());

    ASSERT_EQ(plain.set_name(row, std::string_view("a\0b", 3)), ecs::EStatus::Ok);
    const std::uint64_t named_hash = plain.state_hash();
    const auto version5 = plain.save();
    ASSERT_TRUE(version5.has_value());
    EXPECT_EQ(blob_version(version5.value()), 5u);

    ecs::World restored = prepared(true, true);
    ASSERT_EQ(restored.load(version5.value()), ecs::EStatus::Ok);
    const ecs::Entity restored_row{1, 0};
    EXPECT_EQ(restored.name(restored_row), std::string_view("a\0b", 3));
    EXPECT_EQ(restored.find_by_name(std::string_view("a\0b", 3)), restored_row);
    EXPECT_EQ(restored.state_hash(), named_hash);
    EXPECT_FALSE(restored.is_enabled(restored_row));
    EXPECT_EQ(restored.array_count<NameItem>(restored_row), 1u);

    const std::uint64_t before = plain.state_hash();
    const ecs::EntityIndex living = plain.living_count();
    EXPECT_EQ(plain.load(version5.value(), ecs::ELoadMode::Append), ecs::EStatus::AlreadyExists);
    EXPECT_EQ(plain.state_hash(), before);
    EXPECT_EQ(plain.living_count(), living);
    EXPECT_EQ(plain.find_by_name(std::string_view("a\0b", 3)), row);

    ecs::World clash = prepared(false, false);
    const ecs::Entity host = clash.create();
    ASSERT_EQ(clash.add<NamePos>(host, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(clash.set_name(host, "solo"), ecs::EStatus::Ok);
    const std::uint64_t clash_hash = clash.state_hash();
    EXPECT_EQ(clash.load(solo_blob.value(), ecs::ELoadMode::Append), ecs::EStatus::AlreadyExists);
    EXPECT_EQ(clash.state_hash(), clash_hash);
    EXPECT_EQ(clash.living_count(), 1u);
    EXPECT_EQ(clash.find_by_name("solo"), host);

    ecs::World extra = prepared(false, false);
    const ecs::Entity fresh = extra.create();
    ASSERT_EQ(extra.add<NamePos>(fresh, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(extra.set_name(fresh, "other"), ecs::EStatus::Ok);
    const auto other_blob = extra.save();
    ASSERT_TRUE(other_blob.has_value());
    ASSERT_EQ(plain.load(other_blob.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    EXPECT_FALSE(plain.find_by_name("other").is_null());
    EXPECT_EQ(plain.find_by_name(std::string_view("a\0b", 3)), row);

    auto broken = version5.value();
    broken.pop_back();
    const std::uint64_t failed_hash = plain.state_hash();
    EXPECT_EQ(plain.load(broken), ecs::EStatus::CorruptData);
    EXPECT_EQ(plain.state_hash(), failed_hash);
    EXPECT_EQ(plain.name(row), std::string_view("a\0b", 3));
    EXPECT_FALSE(plain.find_by_name("other").is_null());
}

TEST(Names, DyingEntityCannotTakeAName)
{
    ecs::World world = make_world();
    const ecs::Entity dying = world.create();
    const ecs::Entity other = world.create();
    ASSERT_EQ(world.add<NamePos>(dying, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_name(dying, "old"), ecs::EStatus::Ok);
    ecs::EStatus during = ecs::EStatus::Ok;
    ASSERT_EQ(world
                  .observer<ecs::OnRemoved<NamePos>>(
                      [&](ecs::Entity entity, const NamePos&)
                      {
                          during = world.set_name(entity, "late");
                      })
                  .status(),
              ecs::EStatus::Ok);
    static_cast<void>(world.destroy(dying));
    EXPECT_TRUE(during == ecs::EStatus::Ok || during == ecs::EStatus::InvalidEntity);
    EXPECT_FALSE(world.alive(dying));
    EXPECT_TRUE(world.find_by_name("late").is_null());
    EXPECT_TRUE(world.find_by_name("old").is_null());
    EXPECT_EQ(world.set_name(other, "late"), ecs::EStatus::Ok);
    EXPECT_EQ(world.set_name(other, "old"), ecs::EStatus::Ok);
    EXPECT_EQ(world.find_by_name("old"), other);
    EXPECT_TRUE(world.find_by_name("late").is_null());
}

TEST(Names, OnePassResolvesInCommandOrder)
{
    ecs::World world = make_world();
    const ecs::Entity first = world.create();
    const ecs::Entity second = world.create();
    const ecs::Entity holder = world.create();
    ASSERT_EQ(world.add<NamePos>(first, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<NamePos>(second, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.set_name(holder, "taken"), ecs::EStatus::Ok);

    // Two entities ask for one name in the same pass: the first recorded wins.
    world.query<const NamePos>().each(
        [&](ecs::Entity entity, const NamePos&)
        {
            EXPECT_EQ(world.set_name(entity, "dup"), ecs::EStatus::Ok);
        });
    EXPECT_EQ(world.last_status(), ecs::EStatus::AlreadyExists);
    EXPECT_EQ(world.find_by_name("dup"), first);
    EXPECT_TRUE(world.name(second).empty());

    // Renaming to the current name is a no-op, deferred or not.
    world.query<const NamePos>().each(
        [&](ecs::Entity entity, const NamePos&)
        {
            if (entity == first)
            {
                EXPECT_EQ(world.set_name(entity, "dup"), ecs::EStatus::Ok);
            }
        });
    EXPECT_EQ(world.last_status(), ecs::EStatus::Ok);
    EXPECT_EQ(world.find_by_name("dup"), first);

    // The holder is still alive when the name is asked for, so the claim fails.
    world.query<const NamePos>().each(
        [&](ecs::Entity entity, const NamePos&)
        {
            if (entity == second)
            {
                EXPECT_EQ(world.set_name(entity, "taken"), ecs::EStatus::Ok);
                EXPECT_EQ(world.destroy(holder), ecs::EStatus::Ok);
            }
        });
    EXPECT_EQ(world.last_status(), ecs::EStatus::AlreadyExists);
    EXPECT_FALSE(world.alive(holder));
    EXPECT_TRUE(world.find_by_name("taken").is_null());

    // Destroyed first in the same pass, the name is free when the claim plays back.
    const ecs::Entity holder2 = world.create();
    ASSERT_EQ(world.set_name(holder2, "freed"), ecs::EStatus::Ok);
    world.query<const NamePos>().each(
        [&](ecs::Entity entity, const NamePos&)
        {
            if (entity == second)
            {
                EXPECT_EQ(world.destroy(holder2), ecs::EStatus::Ok);
                EXPECT_EQ(world.set_name(entity, "freed"), ecs::EStatus::Ok);
            }
        });
    EXPECT_EQ(world.last_status(), ecs::EStatus::Ok);
    EXPECT_EQ(world.find_by_name("freed"), second);
    EXPECT_TRUE(world.name(holder2).empty());
}

TEST(Names, CorruptNameSectionLeavesTheWorldUnchanged)
{
    ecs::World source = make_world();
    const ecs::Entity a = source.create();
    const ecs::Entity b = source.create();
    ASSERT_EQ(source.set_name(a, "aa"), ecs::EStatus::Ok);
    ASSERT_EQ(source.set_name(b, "bb"), ecs::EStatus::Ok);
    const auto blob = source.save();
    ASSERT_TRUE(blob.has_value());
    ASSERT_EQ(blob_version(blob.value()), 5u);

    // The name section is the tail: count, then {u16 len, bytes, u32 index, u32 gen} per name.
    const std::size_t record = 2 + 2 + 4 + 4;
    const std::size_t first = blob.value().size() - 2 * record;
    auto patched = [&](auto&& edit)
    {
        std::vector<std::byte> bytes = blob.value();
        edit(bytes);
        return bytes;
    };
    const std::vector<std::byte> same_text = patched(
        [&](std::vector<std::byte>& bytes)
        {
            bytes[first + record + 2] = static_cast<std::byte>('a');
            bytes[first + record + 3] = static_cast<std::byte>('a');
        });
    const std::vector<std::byte> out_of_order = patched(
        [&](std::vector<std::byte>& bytes)
        {
            std::swap_ranges(bytes.begin() + static_cast<std::ptrdiff_t>(first),
                             bytes.begin() + static_cast<std::ptrdiff_t>(first + record),
                             bytes.begin() + static_cast<std::ptrdiff_t>(first + record));
        });

    for (const std::vector<std::byte>* bytes : {&same_text, &out_of_order})
    {
        ecs::World target = make_world();
        const ecs::Entity kept = target.create();
        ASSERT_EQ(target.set_name(kept, "kept"), ecs::EStatus::Ok);
        const std::uint64_t hash = target.state_hash();
        EXPECT_EQ(target.load(*bytes, ecs::ELoadMode::Append), ecs::EStatus::CorruptData);
        EXPECT_EQ(target.state_hash(), hash);
        EXPECT_EQ(target.living_count(), 1u);
        EXPECT_EQ(target.find_by_name("kept"), kept);
    }

    ecs::World target = make_world();
    ASSERT_EQ(target.load(blob.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    EXPECT_EQ(target.name(target.find_by_name("aa")), "aa");
    EXPECT_EQ(target.name(target.find_by_name("bb")), "bb");
}
