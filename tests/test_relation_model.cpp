#include <ecs/World.hpp>
#include <ecs/WorldConfig.hpp>
#include <ecs/macros.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

struct ModelLikes
{
};
ECS_RELATION(ModelLikes);

struct ModelChild
{
};
ECS_RELATION_CHILD(ModelChild);

namespace
{
    struct Link
    {
        int kind = 0;
        ecs::Entity source{};
        ecs::Entity target{};

        [[nodiscard]] bool operator<(const Link& other) const
        {
            if (kind != other.kind)
            {
                return kind < other.kind;
            }

            if (source != other.source)
            {
                return source < other.source;
            }

            return target < other.target;
        }

        [[nodiscard]] bool operator==(const Link& other) const
        {
            return kind == other.kind && source == other.source && target == other.target;
        }
    };

    class Oracle
    {
    public:
        std::vector<ecs::Entity> alive;
        std::vector<Link> links;

        [[nodiscard]] bool is_alive(ecs::Entity entity) const
        {
            return std::find(alive.begin(), alive.end(), entity) != alive.end();
        }

        void create(ecs::Entity entity)
        {
            alive.push_back(entity);
        }

        void destroy(ecs::Entity entity)
        {
            std::vector<ecs::EntityIndex> stack;
            destroy_one(entity, stack);
        }

        void add(int kind, ecs::Entity source, ecs::Entity target)
        {
            if (!is_alive(source) || !is_alive(target))
            {
                return;
            }

            if (kind == 1)
            {
                links.erase(std::remove_if(links.begin(),
                                           links.end(),
                                           [&](const Link& link)
                                           {
                                               return link.kind == 1 && link.source == source &&
                                                      link.target != target;
                                           }),
                            links.end());
            }

            Link link{kind, source, target};

            if (std::find(links.begin(), links.end(), link) == links.end())
            {
                links.push_back(link);
            }
        }

        void remove(int kind, ecs::Entity source, ecs::Entity target)
        {
            links.erase(std::remove_if(links.begin(),
                                       links.end(),
                                       [&](const Link& link)
                                       {
                                           return link.kind == kind && link.source == source &&
                                                  link.target == target;
                                       }),
                        links.end());
        }

        void sort()
        {
            std::sort(alive.begin(), alive.end());
            std::sort(links.begin(), links.end());
        }

    private:
        void destroy_one(ecs::Entity entity, std::vector<ecs::EntityIndex>& stack)
        {
            if (!is_alive(entity))
            {
                return;
            }

            if (std::find(stack.begin(), stack.end(), entity.index) != stack.end())
            {
                return;
            }

            stack.push_back(entity.index);
            std::vector<ecs::Entity> deps;

            for (const Link& link : links)
            {
                if (link.kind == 1 && link.target == entity)
                {
                    deps.push_back(link.source);
                }
            }

            std::sort(deps.begin(), deps.end());
            deps.erase(std::unique(deps.begin(), deps.end()), deps.end());

            for (ecs::Entity dep : deps)
            {
                destroy_one(dep, stack);
            }

            links.erase(std::remove_if(links.begin(),
                                       links.end(),
                                       [&](const Link& link)
                                       {
                                           return link.source == entity || link.target == entity;
                                       }),
                        links.end());
            alive.erase(std::remove(alive.begin(), alive.end(), entity), alive.end());
            stack.pop_back();
        }
    };

    struct Snapshot
    {
        std::vector<ecs::Entity> alive;
        std::vector<Link> links;
    };

    Snapshot capture(ecs::World& world)
    {
        Snapshot shot;
        const ecs::EntityIndex high = world.config().max_entities;

        for (ecs::EntityIndex index = 1; index < high && index < 64; ++index)
        {
            const ecs::Entity probe{index, 0};

            if (!world.alive(probe))
            {
                continue;
            }
        }

        world.each_relation<ModelLikes>(
            [&](ecs::Entity source, ecs::Entity target)
            {
                shot.links.push_back(Link{0, source, target});

                if (std::find(shot.alive.begin(), shot.alive.end(), source) == shot.alive.end())
                {
                    shot.alive.push_back(source);
                }

                if (std::find(shot.alive.begin(), shot.alive.end(), target) == shot.alive.end())
                {
                    shot.alive.push_back(target);
                }
            });
        world.each_relation<ModelChild>(
            [&](ecs::Entity source, ecs::Entity target)
            {
                shot.links.push_back(Link{1, source, target});

                if (std::find(shot.alive.begin(), shot.alive.end(), source) == shot.alive.end())
                {
                    shot.alive.push_back(source);
                }

                if (std::find(shot.alive.begin(), shot.alive.end(), target) == shot.alive.end())
                {
                    shot.alive.push_back(target);
                }
            });
        std::sort(shot.links.begin(), shot.links.end());
        std::sort(shot.alive.begin(), shot.alive.end());
        return shot;
    }

    void expect_match(ecs::World& world, Oracle& oracle)
    {
        oracle.sort();
        std::vector<ecs::Entity> living;

        for (ecs::Entity entity : oracle.alive)
        {
            EXPECT_TRUE(world.alive(entity)) << entity.index;
            living.push_back(entity);
        }

        EXPECT_EQ(world.living_count(), static_cast<ecs::EntityIndex>(living.size()));

        const Snapshot shot = capture(world);
        EXPECT_EQ(shot.links, oracle.links);

        for (const Link& link : shot.links)
        {
            EXPECT_TRUE(world.alive(link.source));
            EXPECT_TRUE(world.alive(link.target));
        }
    }

    struct Script
    {
        std::uint32_t seed = 1;
        int steps = 60;
    };

    void run_script(const Script& script, std::uint32_t threads)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        config.max_entities = 64;
        ecs::World world{config};
        ASSERT_EQ(world.register_relation<ModelLikes>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.register_relation<ModelChild>(), ecs::EStatus::Ok);
        ASSERT_EQ(world.build(), ecs::EStatus::Ok);
        Oracle oracle;
        std::uint32_t state = script.seed;
        std::vector<ecs::Entity> created;

        for (int step = 0; step < script.steps; ++step)
        {
            state = state * 1664525u + 1013904223u;
            const int op = static_cast<int>(state % 5u);

            if (op == 0 || created.empty())
            {
                const ecs::Entity entity = world.create();

                if (!entity.is_null())
                {
                    oracle.create(entity);
                    created.push_back(entity);
                }
            }
            else if (op == 1)
            {
                state = state * 1664525u + 1013904223u;
                const ecs::Entity entity = created[state % created.size()];

                if (world.alive(entity))
                {
                    ASSERT_EQ(world.destroy(entity), ecs::EStatus::Ok);
                    oracle.destroy(entity);
                }
            }
            else if (op == 2 || op == 3)
            {
                state = state * 1664525u + 1013904223u;
                const ecs::Entity source = created[state % created.size()];
                state = state * 1664525u + 1013904223u;
                const ecs::Entity target = created[state % created.size()];
                const int kind = op == 2 ? 0 : 1;

                if (world.alive(source) && world.alive(target))
                {
                    const ecs::EStatus status =
                        kind == 0 ? world.add_relation<ModelLikes>(source, target)
                                  : world.add_relation<ModelChild>(source, target);
                    EXPECT_TRUE(status == ecs::EStatus::Ok ||
                                status == ecs::EStatus::AlreadyExists);
                    oracle.add(kind, source, target);
                }
            }
            else
            {
                if (!oracle.links.empty())
                {
                    state = state * 1664525u + 1013904223u;
                    const Link link = oracle.links[state % oracle.links.size()];

                    if (link.kind == 0)
                    {
                        static_cast<void>(
                            world.remove_relation<ModelLikes>(link.source, link.target));
                    }
                    else
                    {
                        static_cast<void>(
                            world.remove_relation<ModelChild>(link.source, link.target));
                    }

                    oracle.remove(link.kind, link.source, link.target);
                }
            }

            expect_match(world, oracle);
        }
    }

    struct ModelSplitA
    {
        ECS_SYSTEM_NAME(ModelSplitA);
        using Writes = ecs::Writes<ModelChild, ModelLikes>;

        void update(ecs::SystemContext& ctx)
        {
            const ecs::Entity parent = ctx.create();
            const ecs::Entity child = ctx.create();
            static_cast<void>(ctx.add_relation<ModelChild>(child, parent));
            static_cast<void>(ctx.add_relation<ModelLikes>(parent, child));
        }
    };

    struct ModelSplitB
    {
        ECS_SYSTEM_NAME(ModelSplitB);
        using Writes = ecs::Writes<ModelChild>;

        void update(ecs::SystemContext& ctx)
        {
            const ecs::Entity parent = ctx.create();
            const ecs::Entity child = ctx.create();
            static_cast<void>(ctx.add_relation<ModelChild>(child, parent));
            static_cast<void>(ctx.destroy(parent));
        }
    };
} // namespace

TEST(RelationModel, CleanupMatchesOracleAcrossSeeds)
{
    const std::uint32_t seeds[] =
        {1, 2, 3, 7, 11, 19, 29, 42, 99, 123, 256, 1024, 4096, 9001, 65535};

    for (std::uint32_t seed : seeds)
    {
        run_script(Script{seed, 40}, 1);
    }
}

TEST(RelationModel, ThreadCountDoesNotChangeHash)
{
    auto run = [](std::uint32_t threads)
    {
        ecs::WorldConfig config{};
        config.thread_count = threads;
        ecs::World world{config};
        EXPECT_EQ(world.register_relation<ModelLikes>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_relation<ModelChild>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<ModelSplitA>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.register_system<ModelSplitB>(), ecs::EStatus::Ok);
        EXPECT_EQ(world.build(), ecs::EStatus::Ok);
        EXPECT_EQ(world.update(0.1f), ecs::EStatus::Ok);
        EXPECT_EQ(world.update(0.1f), ecs::EStatus::Ok);
        return world.state_hash();
    };

    const std::uint64_t one = run(1);
    EXPECT_EQ(one, run(2));
    EXPECT_EQ(one, run(8));
}
