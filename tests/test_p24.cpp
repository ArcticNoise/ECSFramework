#include <ecs/OnRelationModified.hpp>
#include <ecs/Reads.hpp>
#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/Writes.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <vector>

struct P24Weight
{
    int value;
};
ECS_RELATION(P24Weight);

struct P24Tag
{
};
ECS_RELATION(P24Tag);

struct P24Child
{
};
ECS_RELATION_CHILD(P24Child);

struct P24Bond
{
    int strength;
};
ECS_RELATION_EX(P24Bond, ecs::ERelationCleanup::DestroySource, ecs::ERelationFlags::Exclusive);

struct alignas(16) P24Aligned
{
    float value[4];
};
ECS_RELATION(P24Aligned);

namespace
{
    ecs::WorldConfig cfg()
    {
        ecs::WorldConfig config;
        config.thread_count = 1;
        return config;
    }

    void register_payload_relations(ecs::World& world)
    {
        EXPECT_EQ(world.register_relation<P24Weight>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<P24Tag>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<P24Child>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<P24Bond>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<P24Aligned>(), ecs::EStatus::Ok);
    }

    ecs::World make_weight_world()
    {
        ecs::World world(cfg());
        register_payload_relations(world);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        return world;
    }

    std::uint32_t read_u32(const std::vector<std::byte>& bytes, std::size_t at)
    {
        std::uint32_t value = 0;
        std::memcpy(&value, bytes.data() + at, sizeof(value));
        return value;
    }

    void write_u32(std::vector<std::byte>& bytes, std::size_t at, std::uint32_t value)
    {
        std::memcpy(bytes.data() + at, &value, sizeof(value));
    }

    bool skip_u16_name(const std::vector<std::byte>& in, std::size_t& at)
    {
        if (at + 2 > in.size())
        {
            return false;
        }

        const std::uint16_t length = static_cast<std::uint16_t>(
            static_cast<unsigned>(in[at]) | (static_cast<unsigned>(in[at + 1]) << 8));
        at += 2;

        if (at + length > in.size())
        {
            return false;
        }

        at += length;
        return true;
    }

    std::vector<std::byte> strip_relation_payloads(const std::vector<std::byte>& in)
    {
        if (in.size() < 40)
        {
            return {};
        }

        std::vector<std::byte> out;
        const std::uint32_t flags = read_u32(in, 8);
        const std::uint32_t component_count = read_u32(in, 12);
        const std::uint32_t slot_count = read_u32(in, 16);
        const std::uint32_t free_count = read_u32(in, 20);
        const std::uint32_t alive_count = read_u32(in, 24);
        const std::uint32_t singleton_count = read_u32(in, 28);
        const std::uint32_t relation_count = read_u32(in, 32);
        std::size_t at = 40;

        for (std::uint32_t i = 0; i < component_count; ++i)
        {
            if (!skip_u16_name(in, at) || at + 9 > in.size())
            {
                return {};
            }

            at += 9;
        }

        if ((flags & 1u) != 0)
        {
            if (at + 4 > in.size())
            {
                return {};
            }

            at += 4;
            at += static_cast<std::size_t>(slot_count) * 9u;
            at += static_cast<std::size_t>(free_count) * 4u;
        }

        for (std::uint32_t i = 0; i < alive_count; ++i)
        {
            if (at + 10 > in.size())
            {
                return {};
            }

            at += 8;
            std::uint16_t fields = 0;
            std::memcpy(&fields, in.data() + at, sizeof(fields));
            at += 2;

            for (std::uint16_t f = 0; f < fields; ++f)
            {
                if (at + 6 > in.size())
                {
                    return {};
                }

                at += 2;
                const std::uint32_t nbytes = read_u32(in, at);
                at += 4 + nbytes;
            }
        }

        for (std::uint32_t i = 0; i < singleton_count; ++i)
        {
            if (at + 6 > in.size())
            {
                return {};
            }

            at += 2;
            const std::uint32_t nbytes = read_u32(in, at);
            at += 4 + nbytes;
        }

        out.insert(out.end(), in.begin(), in.begin() + static_cast<std::ptrdiff_t>(at));
        write_u32(out, 4, 1);

        for (std::uint32_t i = 0; i < relation_count; ++i)
        {
            const std::size_t name_at = at;

            if (!skip_u16_name(in, at) || at + 16 > in.size())
            {
                return {};
            }

            at += 16;
            out.insert(out.end(),
                       in.begin() + static_cast<std::ptrdiff_t>(name_at),
                       in.begin() + static_cast<std::ptrdiff_t>(at));

            if (at + 4 > in.size())
            {
                return {};
            }

            const std::uint32_t size = read_u32(in, at);
            at += 4 + size;
        }

        if (at > in.size())
        {
            return {};
        }

        out.insert(out.end(), in.begin() + static_cast<std::ptrdiff_t>(at), in.end());
        return out;
    }

    struct SetWriter
    {
        static constexpr const char* ecs_name = "P24SetWriter";
        using Writes = ecs::Writes<P24Weight>;
        static ecs::Entity source;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            ASSERT_EQ(ctx.set_relation<P24Weight>(source, target, P24Weight{9}), ecs::EStatus::Ok);
            const P24Weight* payload = ctx.world().get_relation<P24Weight>(source, target);
            ASSERT_NE(payload, nullptr);
            EXPECT_EQ(payload->value, 9);
        }
    };

    ecs::Entity SetWriter::source{};
    ecs::Entity SetWriter::target{};

    struct AddWriter
    {
        static constexpr const char* ecs_name = "P24AddWriter";
        using Writes = ecs::Writes<P24Weight>;
        static ecs::Entity source;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            EXPECT_EQ(ctx.add_relation<P24Weight>(source, target, P24Weight{4}), ecs::EStatus::Ok);
            EXPECT_EQ(ctx.world().get_relation<P24Weight>(source, target), nullptr);
        }
    };

    ecs::Entity AddWriter::source{};
    ecs::Entity AddWriter::target{};

    struct UndeclaredReader
    {
        static constexpr const char* ecs_name = "P24UndeclaredReader";
        static ecs::Entity source;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            EXPECT_EQ(ctx.world().get_relation<P24Weight>(source, target), nullptr);
        }
    };

    ecs::Entity UndeclaredReader::source{};
    ecs::Entity UndeclaredReader::target{};

    struct UndeclaredWriter
    {
        static constexpr const char* ecs_name = "P24UndeclaredWriter";
        static ecs::Entity source;
        static ecs::Entity target;

        void update(ecs::SystemContext& ctx)
        {
            EXPECT_EQ(ctx.set_relation<P24Weight>(source, target, P24Weight{1}),
                      ecs::EStatus::AccessConflict);
        }
    };

    ecs::Entity UndeclaredWriter::source{};
    ecs::Entity UndeclaredWriter::target{};

    std::size_t first_relation_payload_size_at(const std::vector<std::byte>& in)
    {
        if (in.size() < 40)
        {
            return static_cast<std::size_t>(-1);
        }

        const std::uint32_t flags = read_u32(in, 8);
        const std::uint32_t component_count = read_u32(in, 12);
        const std::uint32_t slot_count = read_u32(in, 16);
        const std::uint32_t free_count = read_u32(in, 20);
        const std::uint32_t alive_count = read_u32(in, 24);
        const std::uint32_t singleton_count = read_u32(in, 28);
        std::size_t at = 40;

        for (std::uint32_t i = 0; i < component_count; ++i)
        {
            if (!skip_u16_name(in, at) || at + 9 > in.size())
            {
                return static_cast<std::size_t>(-1);
            }

            at += 9;
        }

        if ((flags & 1u) != 0)
        {
            if (at + 4 > in.size())
            {
                return static_cast<std::size_t>(-1);
            }

            at += 4;
            at += static_cast<std::size_t>(slot_count) * 9u;
            at += static_cast<std::size_t>(free_count) * 4u;
        }

        for (std::uint32_t i = 0; i < alive_count; ++i)
        {
            if (at + 10 > in.size())
            {
                return static_cast<std::size_t>(-1);
            }

            at += 8;
            std::uint16_t fields = 0;
            std::memcpy(&fields, in.data() + at, sizeof(fields));
            at += 2;

            for (std::uint16_t f = 0; f < fields; ++f)
            {
                if (at + 6 > in.size())
                {
                    return static_cast<std::size_t>(-1);
                }

                at += 2;
                const std::uint32_t nbytes = read_u32(in, at);
                at += 4 + nbytes;
            }
        }

        for (std::uint32_t i = 0; i < singleton_count; ++i)
        {
            if (at + 6 > in.size())
            {
                return static_cast<std::size_t>(-1);
            }

            at += 2;
            const std::uint32_t nbytes = read_u32(in, at);
            at += 4 + nbytes;
        }

        if (!skip_u16_name(in, at) || at + 16 > in.size())
        {
            return static_cast<std::size_t>(-1);
        }

        at += 16;
        return at;
    }
} // namespace

TEST(P24Payload, AddGetSet)
{
    ecs::World world = make_weight_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add_relation<P24Weight>(source, target, P24Weight{7}), ecs::EStatus::Ok);
    const P24Weight* payload = world.get_relation<P24Weight>(source, target);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload->value, 7);
    ASSERT_EQ(world.set_relation<P24Weight>(source, target, P24Weight{11}), ecs::EStatus::Ok);
    payload = world.get_relation<P24Weight>(source, target);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload->value, 11);
}

TEST(P24Payload, DefaultIsZeroAndMissingIsNull)
{
    ecs::World world = make_weight_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add_relation<P24Weight>(source, target), ecs::EStatus::Ok);
    const P24Weight* payload = world.get_relation<P24Weight>(source, target);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload->value, 0);
    const ecs::Entity other = world.create();
    EXPECT_EQ(world.get_relation<P24Weight>(source, other), nullptr);
    EXPECT_EQ(world.set_relation<P24Weight>(source, other, P24Weight{1}), ecs::EStatus::NotFound);
}

TEST(P24Payload, DuplicateKeepsExistingPayload)
{
    ecs::World world = make_weight_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add_relation<P24Weight>(source, target, P24Weight{3}), ecs::EStatus::Ok);
    EXPECT_EQ(world.add_relation<P24Weight>(source, target, P24Weight{99}),
              ecs::EStatus::AlreadyExists);
    const P24Weight* payload = world.get_relation<P24Weight>(source, target);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload->value, 3);
}

TEST(P24Payload, MultipleTargetsKeepPayloads)
{
    ecs::World world = make_weight_world();
    const ecs::Entity source = world.create();
    std::vector<ecs::Entity> targets;
    targets.reserve(8);

    for (int i = 0; i < 8; ++i)
    {
        const ecs::Entity target = world.create();
        ASSERT_FALSE(target.is_null());
        targets.push_back(target);
        ASSERT_EQ(world.add_relation<P24Weight>(source, target, P24Weight{i + 1}),
                  ecs::EStatus::Ok);
    }

    for (int i = 0; i < 8; ++i)
    {
        const P24Weight* payload =
            world.get_relation<P24Weight>(source, targets[static_cast<std::size_t>(i)]);
        ASSERT_NE(payload, nullptr);
        EXPECT_EQ(payload->value, i + 1);
    }

    ASSERT_EQ(world.set_relation<P24Weight>(source, targets[3], P24Weight{40}), ecs::EStatus::Ok);
    EXPECT_EQ(world.get_relation<P24Weight>(source, targets[0])->value, 1);
    EXPECT_EQ(world.get_relation<P24Weight>(source, targets[3])->value, 40);
    EXPECT_EQ(world.get_relation<P24Weight>(source, targets[7])->value, 8);
}

TEST(P24Payload, EmptyRelationHasNoStoredBytes)
{
    ecs::World world = make_weight_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add_relation<P24Tag>(source, target), ecs::EStatus::Ok);
    const P24Tag* payload = world.get_relation<P24Tag>(source, target);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(world.set_relation<P24Tag>(source, target, P24Tag{}), ecs::EStatus::Ok);
    EXPECT_NE(world.get_relation<P24Tag>(source, target), nullptr);
}

TEST(P24Payload, ExclusiveReplaceUsesNewPayload)
{
    ecs::World world = make_weight_world();
    const ecs::Entity child = world.create();
    const ecs::Entity first = world.create();
    const ecs::Entity second = world.create();
    ASSERT_EQ(world.add_relation<P24Bond>(child, first, P24Bond{1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<P24Bond>(child, second, P24Bond{2}), ecs::EStatus::Ok);
    EXPECT_FALSE(world.has_relation<P24Bond>(child, first));
    EXPECT_TRUE(world.has_relation<P24Bond>(child, second));
    const P24Bond* payload = world.get_relation<P24Bond>(child, second);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload->strength, 2);
}

TEST(P24Payload, SetMarksChangedAndFiresModified)
{
    ecs::World world = make_weight_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    int modified = 0;
    ASSERT_TRUE(world
                    .observer<ecs::OnRelationModified<P24Weight>>(
                        [&](ecs::Entity, ecs::Entity)
                        {
                            ++modified;
                        })
                    .has_value());
    ASSERT_EQ(world.add_relation<P24Weight>(source, target, P24Weight{1}), ecs::EStatus::Ok);
    EXPECT_EQ(modified, 0);
    int added = 0;
    int changed = 0;
    world.each_relation_added<P24Weight>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++added;
        });
    world.each_relation_changed<P24Weight>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++changed;
        });
    EXPECT_EQ(added, 1);
    EXPECT_EQ(changed, 0);
    ASSERT_EQ(world.set_relation<P24Weight>(source, target, P24Weight{2}), ecs::EStatus::Ok);
    EXPECT_EQ(modified, 1);
    changed = 0;
    world.each_relation_changed<P24Weight>(
        [&](ecs::Entity, ecs::Entity)
        {
            ++changed;
        });
    EXPECT_EQ(changed, 1);
}

TEST(P24Payload, CloneCopiesPayloadAndResetDropsIt)
{
    ecs::World world = make_weight_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add_relation<P24Weight>(source, target, P24Weight{21}), ecs::EStatus::Ok);
    const ecs::Entity cloned = world.clone(source);
    ASSERT_FALSE(cloned.is_null());
    const P24Weight* payload = world.get_relation<P24Weight>(cloned, target);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload->value, 21);
    ASSERT_EQ(world.reset(), ecs::EStatus::Ok);
    EXPECT_FALSE(world.alive(source));
    EXPECT_EQ(world.get_relation<P24Weight>(cloned, target), nullptr);
}

TEST(P24Payload, StateHashIncludesPayload)
{
    ecs::World left = make_weight_world();
    ecs::World right = make_weight_world();
    const ecs::Entity ls = left.create();
    const ecs::Entity lt = left.create();
    const ecs::Entity rs = right.create();
    const ecs::Entity rt = right.create();
    ASSERT_EQ(left.add_relation<P24Weight>(ls, lt, P24Weight{1}), ecs::EStatus::Ok);
    ASSERT_EQ(right.add_relation<P24Weight>(rs, rt, P24Weight{1}), ecs::EStatus::Ok);
    EXPECT_EQ(left.state_hash(), right.state_hash());
    ASSERT_EQ(right.set_relation<P24Weight>(rs, rt, P24Weight{2}), ecs::EStatus::Ok);
    EXPECT_NE(left.state_hash(), right.state_hash());
}

TEST(P24Payload, SaveLoadRoundTripAndOldBlobZeroes)
{
    ecs::World world = make_weight_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add_relation<P24Weight>(source, target, P24Weight{15}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());
    EXPECT_EQ(read_u32(saved.value(), 4), 2u);

    ecs::World loaded = make_weight_world();
    ASSERT_EQ(loaded.load(saved.value()), ecs::EStatus::Ok);
    const ecs::Entity loaded_source{source.index, source.generation};
    const ecs::Entity loaded_target{target.index, target.generation};
    const P24Weight* payload = loaded.get_relation<P24Weight>(loaded_source, loaded_target);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload->value, 15);

    const std::vector<std::byte> old_blob = strip_relation_payloads(saved.value());
    ASSERT_FALSE(old_blob.empty());
    EXPECT_EQ(read_u32(old_blob, 4), 1u);
    ecs::World from_old = make_weight_world();
    ASSERT_EQ(from_old.load(old_blob), ecs::EStatus::Ok);
    payload = from_old.get_relation<P24Weight>(loaded_source, loaded_target);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload->value, 0);
}

TEST(P24Payload, AppendLoadKeepsPayload)
{
    ecs::World world = make_weight_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add_relation<P24Weight>(source, target, P24Weight{6}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());
    ecs::World loaded = make_weight_world();
    const ecs::Entity prior = loaded.create();
    ASSERT_FALSE(prior.is_null());
    ASSERT_EQ(loaded.load(saved.value(), ecs::ELoadMode::Append), ecs::EStatus::Ok);
    int found = 0;
    loaded.each_relation<P24Weight>(
        [&](ecs::Entity src, ecs::Entity dst)
        {
            const P24Weight* payload = loaded.get_relation<P24Weight>(src, dst);
            ASSERT_NE(payload, nullptr);
            EXPECT_EQ(payload->value, 6);
            EXPECT_NE(src, source);
            EXPECT_NE(src, prior);
            ++found;
        });
    EXPECT_EQ(found, 1);
}

TEST(P24Payload, EmptyRelationSaveStaysVersion1)
{
    ecs::World world = make_weight_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add_relation<P24Tag>(source, target), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());
    EXPECT_EQ(read_u32(saved.value(), 4), 1u);
    ecs::World loaded = make_weight_world();
    ASSERT_EQ(loaded.load(saved.value()), ecs::EStatus::Ok);
    EXPECT_TRUE(loaded.has_relation<P24Tag>(ecs::Entity{source.index, source.generation},
                                            ecs::Entity{target.index, target.generation}));
}

TEST(P24Walk, DescendantsAndAncestorsAreOrdered)
{
    ecs::World world = make_weight_world();
    const ecs::Entity root = world.create();
    const ecs::Entity left = world.create();
    const ecs::Entity right = world.create();
    const ecs::Entity grand = world.create();
    ASSERT_EQ(world.add_relation<P24Child>(left, root), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<P24Child>(right, root), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<P24Child>(grand, left), ecs::EStatus::Ok);
    std::vector<ecs::Entity> down;
    world.each_descendants<P24Child>(root,
                                     [&](ecs::Entity child)
                                     {
                                         down.push_back(child);
                                     });
    ASSERT_EQ(down.size(), 3u);
    EXPECT_EQ(down[0], left);
    EXPECT_EQ(down[1], right);
    EXPECT_EQ(down[2], grand);
    std::vector<ecs::Entity> up;
    world.each_ancestors<P24Child>(grand,
                                   [&](ecs::Entity parent)
                                   {
                                       up.push_back(parent);
                                   });
    ASSERT_EQ(up.size(), 2u);
    EXPECT_EQ(up[0], left);
    EXPECT_EQ(up[1], root);
}

TEST(P24Walk, CycleStopsAndSkipsDestroyed)
{
    ecs::World world = make_weight_world();
    const ecs::Entity a = world.create();
    const ecs::Entity b = world.create();
    const ecs::Entity c = world.create();
    ASSERT_EQ(world.add_relation<P24Child>(a, b), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<P24Child>(b, c), ecs::EStatus::Ok);
    ASSERT_EQ(world.add_relation<P24Child>(c, a), ecs::EStatus::Ok);
    std::vector<ecs::Entity> down;
    world.each_descendants<P24Child>(a,
                                     [&](ecs::Entity child)
                                     {
                                         down.push_back(child);
                                     });
    ASSERT_EQ(down.size(), 2u);
    EXPECT_EQ(down[0], c);
    EXPECT_EQ(down[1], b);
    std::vector<ecs::Entity> up;
    world.each_ancestors<P24Child>(a,
                                   [&](ecs::Entity parent)
                                   {
                                       up.push_back(parent);
                                   });
    ASSERT_EQ(up.size(), 2u);
    EXPECT_EQ(up[0], b);
    EXPECT_EQ(up[1], c);

    ecs::World tree = make_weight_world();
    const ecs::Entity root = tree.create();
    const ecs::Entity first = tree.create();
    const ecs::Entity second = tree.create();
    ASSERT_EQ(tree.add_relation<P24Child>(first, root), ecs::EStatus::Ok);
    ASSERT_EQ(tree.add_relation<P24Child>(second, root), ecs::EStatus::Ok);
    std::vector<ecs::Entity> seen;
    tree.each_descendants<P24Child>(root,
                                    [&](ecs::Entity child)
                                    {
                                        seen.push_back(child);

                                        if (child == first)
                                        {
                                            EXPECT_EQ(tree.destroy(first), ecs::EStatus::Ok);
                                        }
                                    });
    ASSERT_EQ(seen.size(), 2u);
    EXPECT_EQ(seen[0], first);
    EXPECT_EQ(seen[1], second);
    EXPECT_FALSE(tree.alive(first));
    EXPECT_TRUE(tree.alive(second));
}

TEST(P24Payload, AlignmentIsHonored)
{
    ecs::World world = make_weight_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    P24Aligned value{};
    value.value[0] = 1.f;
    ASSERT_EQ(world.add_relation<P24Aligned>(source, target, value), ecs::EStatus::Ok);
    const P24Aligned* payload = world.get_relation<P24Aligned>(source, target);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(payload) % 16u, 0u);
    EXPECT_EQ(payload->value[0], 1.f);
}

TEST(P24Payload, SystemAccessAndTiming)
{
    ecs::World world(cfg());
    register_payload_relations(world);
    ASSERT_EQ(world.register_system<SetWriter>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add_relation<P24Weight>(source, target, P24Weight{1}), ecs::EStatus::Ok);
    SetWriter::source = source;
    SetWriter::target = target;
    ASSERT_EQ(world.update(0.f), ecs::EStatus::Ok);
    const P24Weight* payload = world.get_relation<P24Weight>(source, target);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload->value, 9);

    ecs::World deferred(cfg());
    register_payload_relations(deferred);
    ASSERT_EQ(deferred.register_system<AddWriter>(), ecs::EStatus::Ok);
    ASSERT_EQ(deferred.build(), ecs::EStatus::Ok);
    AddWriter::source = deferred.create();
    AddWriter::target = deferred.create();
    ASSERT_EQ(deferred.update(0.f), ecs::EStatus::Ok);
    payload = deferred.get_relation<P24Weight>(AddWriter::source, AddWriter::target);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload->value, 4);

    ecs::World denied(cfg());
    register_payload_relations(denied);
    ASSERT_EQ(denied.register_system<UndeclaredReader>(), ecs::EStatus::Ok);
    ASSERT_EQ(denied.build(), ecs::EStatus::Ok);
    const ecs::Entity ds = denied.create();
    const ecs::Entity dt = denied.create();
    ASSERT_EQ(denied.add_relation<P24Weight>(ds, dt, P24Weight{5}), ecs::EStatus::Ok);
    UndeclaredReader::source = ds;
    UndeclaredReader::target = dt;
    EXPECT_EQ(denied.update(0.f), ecs::EStatus::AccessConflict);

    ecs::World denied_write(cfg());
    register_payload_relations(denied_write);
    ASSERT_EQ(denied_write.register_system<UndeclaredWriter>(), ecs::EStatus::Ok);
    ASSERT_EQ(denied_write.build(), ecs::EStatus::Ok);
    const ecs::Entity ws = denied_write.create();
    const ecs::Entity wt = denied_write.create();
    ASSERT_EQ(denied_write.add_relation<P24Weight>(ws, wt, P24Weight{5}), ecs::EStatus::Ok);
    UndeclaredWriter::source = ws;
    UndeclaredWriter::target = wt;
    EXPECT_EQ(denied_write.update(0.f), ecs::EStatus::AccessConflict);
    payload = denied_write.get_relation<P24Weight>(ws, wt);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload->value, 5);
}

TEST(P24Payload, RemoveAndDestroyDropPayload)
{
    ecs::World world = make_weight_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add_relation<P24Weight>(source, target, P24Weight{8}), ecs::EStatus::Ok);
    ASSERT_EQ(world.remove_relation<P24Weight>(source, target), ecs::EStatus::Ok);
    EXPECT_EQ(world.get_relation<P24Weight>(source, target), nullptr);
    ASSERT_EQ(world.add_relation<P24Weight>(source, target), ecs::EStatus::Ok);
    ASSERT_NE(world.get_relation<P24Weight>(source, target), nullptr);
    EXPECT_EQ(world.get_relation<P24Weight>(source, target)->value, 0);
    ASSERT_EQ(world.set_relation<P24Weight>(source, target, P24Weight{8}), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(source), ecs::EStatus::Ok);
    EXPECT_EQ(world.get_relation<P24Weight>(source, target), nullptr);
    const ecs::Entity source2 = world.create();
    ASSERT_EQ(world.add_relation<P24Weight>(source2, target, P24Weight{5}), ecs::EStatus::Ok);
    ASSERT_EQ(world.destroy(target), ecs::EStatus::Ok);
    EXPECT_FALSE(world.has_relation<P24Weight>(source2, target));
    EXPECT_EQ(world.get_relation<P24Weight>(source2, target), nullptr);
}

TEST(P24Payload, MalformedV2PayloadIsCorrupt)
{
    ecs::World world = make_weight_world();
    const ecs::Entity source = world.create();
    const ecs::Entity target = world.create();
    ASSERT_EQ(world.add_relation<P24Weight>(source, target, P24Weight{15}), ecs::EStatus::Ok);
    const auto saved = world.save();
    ASSERT_TRUE(saved.has_value());
    EXPECT_EQ(read_u32(saved.value(), 4), 2u);
    const std::size_t size_at = first_relation_payload_size_at(saved.value());
    ASSERT_NE(size_at, static_cast<std::size_t>(-1));
    ASSERT_EQ(read_u32(saved.value(), size_at), static_cast<std::uint32_t>(sizeof(P24Weight)));

    std::vector<std::byte> mismatched = saved.value();
    write_u32(mismatched, size_at, static_cast<std::uint32_t>(sizeof(P24Weight) + 1));
    ecs::World bad_size = make_weight_world();
    const std::uint64_t before = bad_size.state_hash();
    EXPECT_EQ(bad_size.load(mismatched), ecs::EStatus::CorruptData);
    EXPECT_EQ(bad_size.state_hash(), before);

    std::vector<std::byte> truncated = saved.value();
    truncated.pop_back();
    ecs::World short_blob = make_weight_world();
    const std::uint64_t short_before = short_blob.state_hash();
    EXPECT_EQ(short_blob.load(truncated), ecs::EStatus::CorruptData);
    EXPECT_EQ(short_blob.state_hash(), short_before);
}

TEST(P24Payload, PrefabInstantiateZeroInitializesPayload)
{
    ecs::World world = make_weight_world();
    const ecs::PrefabId root = world.create_prefab();
    const ecs::Result<ecs::PrefabId> child = world.prefab_add_node(root);
    ASSERT_TRUE(child.has_value());
    ASSERT_EQ(world.prefab_relate<P24Weight>(child.value(), root), ecs::EStatus::Ok);
    const ecs::Entity entity = world.instantiate(root);
    ASSERT_FALSE(entity.is_null());
    ecs::Entity spawned{};
    world.each_relation_to<P24Weight>(entity,
                                      [&](ecs::Entity source)
                                      {
                                          spawned = source;
                                      });
    ASSERT_FALSE(spawned.is_null());
    const P24Weight* payload = world.get_relation<P24Weight>(spawned, entity);
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(payload->value, 0);
}
