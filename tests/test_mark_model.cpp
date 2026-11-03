#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

struct ModelC0
{
    int v;
};
ECS_COMPONENT(ModelC0);

struct ModelC1
{
    int v;
};
ECS_COMPONENT(ModelC1);

struct ModelC2
{
    int v;
};
ECS_COMPONENT(ModelC2);

struct ModelO1
{
    int v;
};
ECS_COMPONENT_ONEFRAME(ModelO1);

struct ModelO2
{
    int v;
};
ECS_COMPONENT_ONEFRAME(ModelO2);

struct ModelU
{
    int v;
};
ECS_COMPONENT(ModelU);

namespace
{
    constexpr int kComponentCount = 5;

    struct MarkModel
    {
        bool has[kComponentCount]{};
        bool changed[kComponentCount]{};
        bool added[kComponentCount]{};
    };

    struct RunState
    {
        std::map<ecs::Entity, MarkModel> model;
        ecs::World* world = nullptr;
        std::uint64_t seed = 0;
        int frame = 0;
        long fails = 0;
        bool in_update = false;
        bool in_strip = false;
        int strip_snaps = 0;
        bool system_on = false;
        std::string first;
    };

    RunState* g_state = nullptr;

    struct ModelWriter
    {
        static constexpr const char* ecs_name = "ModelWriter";
        using Writes = ecs::Writes<ModelC2>;

        void update(ecs::SystemContext& ctx)
        {
            if (g_state == nullptr || !g_state->system_on)
            {
                return;
            }

            ctx.each(
                [](ModelC2& value)
                {
                    value.v += 1;
                });
        }
    };

    template <int Index>
    struct ModelType;

    template <>
    struct ModelType<0>
    {
        using Type = ModelC0;
    };

    template <>
    struct ModelType<1>
    {
        using Type = ModelC1;
    };

    template <>
    struct ModelType<2>
    {
        using Type = ModelC2;
    };

    template <>
    struct ModelType<3>
    {
        using Type = ModelO1;
    };

    template <>
    struct ModelType<4>
    {
        using Type = ModelO2;
    };

    template <int Index>
    std::set<ecs::Entity> query_changed(ecs::World& world)
    {
        std::set<ecs::Entity> seen;
        world.query<ecs::Changed<const typename ModelType<Index>::Type>>().each(
            [&](ecs::Entity entity, const typename ModelType<Index>::Type&)
            {
                seen.insert(entity);
            });
        return seen;
    }

    template <int Index>
    std::set<ecs::Entity> query_added(ecs::World& world)
    {
        std::set<ecs::Entity> seen;
        world.query<ecs::Added<const typename ModelType<Index>::Type>>().each(
            [&](ecs::Entity entity, const typename ModelType<Index>::Type&)
            {
                seen.insert(entity);
            });
        return seen;
    }

    void note(RunState& state, const std::string& text)
    {
        ++state.fails;

        if (state.first.empty())
        {
            state.first = text;
        }
    }

    template <int Index>
    void verify_component(RunState& state, const char* where)
    {
        std::set<ecs::Entity> expect_changed;
        std::set<ecs::Entity> expect_added;

        for (const auto& entry : state.model)
        {
            const MarkModel& row = entry.second;

            if (row.has[Index] && row.changed[Index])
            {
                expect_changed.insert(entry.first);
            }

            if (row.has[Index] && row.added[Index])
            {
                expect_added.insert(entry.first);
            }
        }

        const std::set<ecs::Entity> got_changed = query_changed<Index>(*state.world);
        const std::set<ecs::Entity> got_added = query_added<Index>(*state.world);
        const std::size_t changed_count =
            state.world->query<ecs::Changed<const typename ModelType<Index>::Type>>().count();
        const std::size_t added_count =
            state.world->query<ecs::Added<const typename ModelType<Index>::Type>>().count();

        if (got_changed != expect_changed || got_added != expect_added ||
            changed_count != expect_changed.size() || added_count != expect_added.size())
        {
            note(state,
                 std::string(where) + " frame " + std::to_string(state.frame) + " component " +
                     std::to_string(Index));
        }
    }

    void verify(RunState& state, const char* where)
    {
        verify_component<0>(state, where);
        verify_component<1>(state, where);
        verify_component<2>(state, where);

        if (!state.in_strip)
        {
            verify_component<3>(state, where);
            verify_component<4>(state, where);
        }

        const int limit = state.in_strip ? 3 : kComponentCount;

        for (const auto& entry : state.model)
        {
            const ecs::Entity entity = entry.first;
            const bool present[kComponentCount] = {
                state.world->has<ModelC0>(entity),
                state.world->has<ModelC1>(entity),
                state.world->has<ModelC2>(entity),
                state.world->has<ModelO1>(entity),
                state.world->has<ModelO2>(entity),
            };

            for (int index = 0; index < limit; ++index)
            {
                if (present[index] != entry.second.has[index])
                {
                    note(state,
                         std::string(where) + " membership frame " + std::to_string(state.frame) +
                             " component " + std::to_string(index));
                }
            }
        }
    }

    template <int Index>
    ecs::EStatus add_index(ecs::World& world, ecs::Entity entity)
    {
        return world.add<typename ModelType<Index>::Type>(entity, {1});
    }

    template <int Index>
    ecs::EStatus remove_index(ecs::World& world, ecs::Entity entity)
    {
        return world.remove<typename ModelType<Index>::Type>(entity);
    }

    ecs::EStatus add_component(ecs::World& world, ecs::Entity entity, int component)
    {
        switch (component)
        {
        case 0:
            return add_index<0>(world, entity);
        case 1:
            return add_index<1>(world, entity);
        case 2:
            return add_index<2>(world, entity);
        case 3:
            return add_index<3>(world, entity);
        default:
            return add_index<4>(world, entity);
        }
    }

    ecs::EStatus remove_component(ecs::World& world, ecs::Entity entity, int component)
    {
        switch (component)
        {
        case 0:
            return remove_index<0>(world, entity);
        case 1:
            return remove_index<1>(world, entity);
        case 2:
            return remove_index<2>(world, entity);
        case 3:
            return remove_index<3>(world, entity);
        default:
            return remove_index<4>(world, entity);
        }
    }

    void* mutate(ecs::World& world, ecs::Entity entity, int component)
    {
        switch (component)
        {
        case 0:
            return world.get_mut<ModelC0>(entity);
        case 1:
            return world.get_mut<ModelC1>(entity);
        default:
            return world.get_mut<ModelC2>(entity);
        }
    }

    ecs::EStatus assign(ecs::World& world, ecs::Entity entity, int component)
    {
        switch (component)
        {
        case 0:
            return world.set<ModelC0>(entity, {5});
        case 1:
            return world.set<ModelC1>(entity, {5});
        default:
            return world.set<ModelC2>(entity, {5});
        }
    }

    template <typename OneFrame>
    void on_strip(ecs::Entity, const OneFrame&)
    {
        if (g_state == nullptr || !g_state->in_update || g_state->strip_snaps++ != 0)
        {
            return;
        }

        g_state->in_strip = true;
        verify(*g_state, "strip");
        g_state->in_strip = false;
    }

    void run_model(std::uint64_t seed, std::uint32_t threads, int frames, int max_entities)
    {
        RunState state;
        state.seed = seed;
        g_state = &state;
        std::mt19937_64 random(seed);
        ecs::WorldConfig config{};
        config.thread_count = threads;
        ecs::World world(config);
        state.world = &world;
        world.register_component<ModelC0>();
        world.register_component<ModelC1>();
        world.register_component<ModelC2>();
        world.register_component<ModelO1>();
        world.register_component<ModelO2>();
        world.register_component<ModelU>();
        world.register_system<ModelWriter>();
        ASSERT_TRUE(world.observer<ecs::OnRemoved<ModelO1>>(&on_strip<ModelO1>).has_value());
        ASSERT_TRUE(world.observer<ecs::OnRemoved<ModelO2>>(&on_strip<ModelO2>).has_value());
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
        static_cast<void>(world.query<ecs::Changed<const ModelC0>>().count());
        static_cast<void>(world.query<ecs::Added<const ModelC0>>().count());
        static_cast<void>(world.query<ecs::Changed<const ModelC1>>().count());
        static_cast<void>(world.query<ecs::Added<const ModelC1>>().count());
        static_cast<void>(world.query<ecs::Changed<const ModelC2>>().count());
        static_cast<void>(world.query<ecs::Added<const ModelC2>>().count());
        static_cast<void>(world.query<ecs::Changed<const ModelO1>>().count());
        static_cast<void>(world.query<ecs::Added<const ModelO1>>().count());
        static_cast<void>(world.query<ecs::Changed<const ModelO2>>().count());
        static_cast<void>(world.query<ecs::Added<const ModelO2>>().count());
        std::vector<ecs::Entity> live;

        for (state.frame = 0; state.frame < frames && state.fails == 0; ++state.frame)
        {
            const int ops = static_cast<int>(random() % 400) + 1;

            for (int step = 0; step < ops && state.fails == 0; ++step)
            {
                const int op = static_cast<int>(random() % 100);

                if (op < 25 || live.empty())
                {
                    if (static_cast<int>(live.size()) >= max_entities)
                    {
                        continue;
                    }

                    const ecs::Entity entity = world.create();
                    live.push_back(entity);
                    MarkModel row{};

                    for (int component = 0; component < kComponentCount; ++component)
                    {
                        if ((random() % 2) == 0)
                        {
                            continue;
                        }

                        if (add_component(world, entity, component) == ecs::EStatus::Ok)
                        {
                            row.has[component] = true;
                            row.added[component] = true;
                        }
                    }

                    if ((entity.index % 2u) == 0u)
                    {
                        ASSERT_EQ(world.add<ModelU>(entity, {1}), ecs::EStatus::Ok);
                    }

                    state.model[entity] = row;
                    verify(state, "create");
                    continue;
                }

                const std::size_t index = static_cast<std::size_t>(random() % live.size());
                const ecs::Entity entity = live[index];
                MarkModel& row = state.model[entity];
                int component =
                    static_cast<int>(random() % static_cast<std::uint64_t>(kComponentCount));

                if (op < 32)
                {
                    ASSERT_EQ(world.destroy(entity), ecs::EStatus::Ok);
                    state.model.erase(entity);
                    live[index] = live.back();
                    live.pop_back();
                }
                else if (op < 50)
                {
                    const ecs::EStatus status = add_component(world, entity, component);

                    if (!row.has[component])
                    {
                        ASSERT_EQ(status, ecs::EStatus::Ok);
                        row.has[component] = true;
                        row.added[component] = true;
                        row.changed[component] = false;
                    }
                }
                else if (op < 64)
                {
                    static_cast<void>(remove_component(world, entity, component));
                    row.has[component] = false;
                    row.changed[component] = false;
                    row.added[component] = false;
                }
                else if (op < 82)
                {
                    component %= 3;
                    void* pointer = mutate(world, entity, component);

                    if (row.has[component])
                    {
                        ASSERT_NE(pointer, nullptr);
                        row.changed[component] = true;
                    }
                }
                else if (op < 94)
                {
                    component %= 3;

                    if (row.has[component])
                    {
                        ASSERT_EQ(assign(world, entity, component), ecs::EStatus::Ok);
                        row.changed[component] = true;
                    }
                }
                else if (op < 96)
                {
                    component %= 3;

                    if (component == 0)
                    {
                        world.query<ModelC0>().each(
                            [](ecs::Entity, ModelC0&)
                            {
                            });
                    }
                    else if (component == 1)
                    {
                        world.query<ModelC1>().each(
                            [](ecs::Entity, ModelC1&)
                            {
                            });
                    }
                    else
                    {
                        world.query<ModelC2>().each(
                            [](ecs::Entity, ModelC2&)
                            {
                            });
                    }

                    for (auto& entry : state.model)
                    {
                        if (entry.second.has[component])
                        {
                            entry.second.changed[component] = true;
                        }
                    }
                }
                else if (op < 98)
                {
                    world.query<ModelC0, ecs::Optional<ModelC1>>().each(
                        [](ecs::Entity, ModelC0&, ModelC1*)
                        {
                        });

                    for (auto& entry : state.model)
                    {
                        if (entry.second.has[0])
                        {
                            entry.second.changed[0] = true;

                            if (entry.second.has[1])
                            {
                                entry.second.changed[1] = true;
                            }
                        }
                    }
                }
                else
                {
                    world.query<ecs::Changed<ModelC1>>().each(
                        [](ecs::Entity, ModelC1&)
                        {
                        });
                }

                verify(state, "step");
            }

            if (state.fails != 0)
            {
                break;
            }

            verify(state, "pre-update");
            state.system_on = (random() % 3) == 0;

            if (state.system_on)
            {
                for (auto& entry : state.model)
                {
                    if (entry.second.has[2])
                    {
                        entry.second.changed[2] = true;
                    }
                }
            }

            bool any_one_frame = false;

            for (const auto& entry : state.model)
            {
                if (entry.second.has[3] || entry.second.has[4])
                {
                    any_one_frame = true;
                }
            }

            state.strip_snaps = 0;
            state.in_update = true;
            const ecs::EStatus status = world.update(0.016f);
            state.in_update = false;
            ASSERT_EQ(status, ecs::EStatus::Ok);

            if (any_one_frame)
            {
                EXPECT_GT(state.strip_snaps, 0);
            }

            for (auto& entry : state.model)
            {
                entry.second.has[3] = false;
                entry.second.has[4] = false;

                for (int component = 0; component < kComponentCount; ++component)
                {
                    entry.second.changed[component] = false;
                    entry.second.added[component] = false;
                }
            }

            verify(state, "post-update");
        }

        g_state = nullptr;
        EXPECT_EQ(state.fails, 0) << "seed " << seed << " threads " << threads << " "
                                  << state.first;
    }
} // namespace

TEST(MarkModel, Seed1MatchesReference)
{
    run_model(1, 1, 3, 600);
    run_model(1, 4, 3, 200);
}

TEST(MarkModel, MoreSeedsMatchReference)
{
    run_model(2, 1, 2, 80);
    run_model(2, 4, 2, 80);
    run_model(3, 1, 2, 80);
}

TEST(MarkModel, UntrackedColumnKeepsTrackedMarks)
{
    ecs::World world;
    world.register_component<ModelU>();
    world.register_component<ModelC0>();
    world.register_component<ModelC1>();
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);
    const ecs::Entity first = world.create();
    const ecs::Entity second = world.create();
    ASSERT_EQ(world.add<ModelC0>(first, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<ModelU>(first, {1}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<ModelC1>(first, {1}), ecs::EStatus::Ok);
    ASSERT_NE(world.get_mut<ModelC0>(first), nullptr);
    ASSERT_EQ(world.add<ModelC0>(second, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<ModelU>(second, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.add<ModelC1>(second, {2}), ecs::EStatus::Ok);
    ASSERT_EQ(world.remove<ModelC0>(first), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Added<const ModelC0>>().count(), 1u);
    EXPECT_EQ(world.query<ecs::Changed<const ModelC0>>().count(), 0u);
    EXPECT_EQ(world.query<ecs::Added<const ModelC1>>().count(), 2u);
    EXPECT_EQ(world.query<ecs::Changed<const ModelC1>>().count(), 0u);
    int changed_hits = 0;
    world.query<ecs::Changed<const ModelC0>>().each(
        [&](ecs::Entity, const ModelC0&)
        {
            ++changed_hits;
        });
    EXPECT_EQ(changed_hits, 0);
    ASSERT_EQ(world.remove<ModelU>(second), ecs::EStatus::Ok);
    EXPECT_EQ(world.query<ecs::Added<const ModelC0>>().count(), 1u);
    EXPECT_EQ(world.query<ecs::Added<const ModelC1>>().count(), 2u);
    world.query<ecs::Added<const ModelC0>>().each(
        [&](ecs::Entity entity, const ModelC0&)
        {
            EXPECT_EQ(entity, second);
        });
}
