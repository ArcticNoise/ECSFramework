#include "archetype.hpp"

#include <ecs/ComponentTypeId.hpp>
#include <ecs/Entity.hpp>

#include <gtest/gtest.h>

#include <cstdint>

TEST(Archetype, EmptySignatureExists)
{
    ecs::detail::ComponentInfo infos[] = {
        {0, 4, 4},
        {1, 12, 4},
    };
    ecs::detail::ArchetypeStore store(16384, infos, 2);
    EXPECT_EQ(store.archetype_count(), 1u);
    EXPECT_EQ(store.entity_count(0), 0u);
}

TEST(Archetype, AddComponentMovesEntityAndBuildsEdge)
{
    ecs::detail::ComponentInfo infos[] = {
        {0, 4, 4},
        {1, 12, 4},
    };
    ecs::detail::ArchetypeStore store(16384, infos, 2);

    const ecs::Entity e{1, 0};
    const auto row0 = store.insert(0, e);
    EXPECT_EQ(store.entity_count(0), 1u);
    EXPECT_EQ(store.entity_at(0, row0), e);

    const auto arch0 = store.edge_add(0, 0);
    EXPECT_NE(arch0, 0u);
    store.erase_swap(0, row0);
    const auto row1 = store.insert(arch0, e);
    EXPECT_EQ(store.entity_count(0), 0u);
    EXPECT_EQ(store.entity_count(arch0), 1u);

    ecs::ComponentTypeId sig0[] = {0};
    EXPECT_EQ(store.create_or_get(sig0, 1), arch0);

    const auto arch01 = store.edge_add(arch0, 1);
    EXPECT_NE(arch01, arch0);
    store.erase_swap(arch0, row1);
    const auto row2 = store.insert(arch01, e);
    EXPECT_EQ(store.entity_count(arch0), 0u);
    EXPECT_EQ(store.entity_count(arch01), 1u);

    ecs::ComponentTypeId sig01[] = {0, 1};
    EXPECT_EQ(store.create_or_get(sig01, 2), arch01);

    const auto arch1 = store.edge_remove(arch01, 0);
    EXPECT_NE(arch1, arch01);
    EXPECT_NE(arch1, arch0);
    store.erase_swap(arch01, row2);
    store.insert(arch1, e);
    EXPECT_EQ(store.entity_count(arch01), 0u);
    EXPECT_EQ(store.entity_count(arch1), 1u);

    ecs::ComponentTypeId sig1[] = {1};
    EXPECT_EQ(store.create_or_get(sig1, 1), arch1);

    const auto archetypes_after_first = store.archetype_count();
    EXPECT_GE(archetypes_after_first, 4u);

    const ecs::Entity e2{2, 0};
    const auto r = store.insert(0, e2);
    const auto arch0_again = store.edge_add(0, 0);
    EXPECT_EQ(arch0_again, arch0);
    store.erase_swap(0, r);
    const auto r_a0 = store.insert(arch0, e2);
    const auto arch01_again = store.edge_add(arch0, 1);
    EXPECT_EQ(arch01_again, arch01);
    store.erase_swap(arch0, r_a0);
    store.insert(arch01, e2);
    const auto arch1_again = store.edge_remove(arch01, 0);
    EXPECT_EQ(arch1_again, arch1);

    EXPECT_EQ(store.archetype_count(), archetypes_after_first);
}

TEST(Archetype, ChunkCapacityAtLeastOne)
{
    const std::uint32_t chunk_bytes = 16384;
    ecs::detail::ComponentInfo infos[] = {
        {0, chunk_bytes / 2, 16},
    };
    ecs::detail::ArchetypeStore store(chunk_bytes, infos, 1);
    ecs::ComponentTypeId sig[] = {0};
    const auto id = store.create_or_get(sig, 1);
    EXPECT_GE(store.chunk_capacity(id), 1u);
    const ecs::Entity e{1, 0};
    const auto row = store.insert(id, e);
    EXPECT_EQ(store.entity_count(id), 1u);
    EXPECT_EQ(store.entity_at(id, row), e);
    ASSERT_NE(store.column(id, 0), nullptr);
}

TEST(Archetype, SwapRemoveKeepsPackedRows)
{
    ecs::detail::ComponentInfo infos[] = {
        {0, 4, 4},
    };
    ecs::detail::ArchetypeStore store(16384, infos, 1);
    ecs::ComponentTypeId sig[] = {0};
    const auto id = store.create_or_get(sig, 1);

    const ecs::Entity a{1, 0};
    const ecs::Entity b{2, 0};
    const ecs::Entity c{3, 0};
    const auto r0 = store.insert(id, a);
    const auto r1 = store.insert(id, b);
    const auto r2 = store.insert(id, c);
    EXPECT_EQ(r0, 0u);
    EXPECT_EQ(r1, 1u);
    EXPECT_EQ(r2, 2u);
    EXPECT_EQ(store.entity_count(id), 3u);
    EXPECT_EQ(store.entity_at(id, 0), a);
    EXPECT_EQ(store.entity_at(id, 1), b);
    EXPECT_EQ(store.entity_at(id, 2), c);

    store.erase_swap(id, 1);
    EXPECT_EQ(store.entity_count(id), 2u);
    EXPECT_EQ(store.entity_at(id, 0), a);
    EXPECT_EQ(store.entity_at(id, 1), c);
}

TEST(Archetype, SoAColumnsAligned16)
{
    ecs::detail::ComponentInfo infos[] = {
        {0, 1, 1},
        {1, 12, 4},
    };
    ecs::detail::ArchetypeStore store(16384, infos, 2);
    ecs::ComponentTypeId sig[] = {0, 1};
    const auto id = store.create_or_get(sig, 2);
    void* col0 = store.column(id, 0);
    void* col1 = store.column(id, 1);
    ASSERT_NE(col0, nullptr);
    ASSERT_NE(col1, nullptr);
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(col0) % 16u, 0u);
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(col1) % 16u, 0u);
}
