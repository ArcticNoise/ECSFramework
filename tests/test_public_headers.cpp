#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

struct PublicPos
{
    float x;
    float y;
};
ECS_COMPONENT(PublicPos);

struct PublicMoveSys
{
    ECS_SYSTEM(PublicMoveSys, ecs::EPhase::Update);
    using Writes = ecs::Writes<PublicPos>;
    void update(ecs::SystemContext& ctx)
    {
        ctx.each(
            [&](ecs::Entity, PublicPos& p)
            {
                p.x += 1.0f;
            });
    }
};

TEST(PublicHeaders, UmbrellaOnlyCreatesAndUpdatesWorld)
{
    ecs::World world;
    ASSERT_EQ(world.register_component<PublicPos>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.register_system<PublicMoveSys>(), ecs::EStatus::Ok);
    ASSERT_EQ(world.build(), ecs::EStatus::Ok);

    const ecs::Entity e = world.create();
    ASSERT_EQ(world.add<PublicPos>(e, {0.0f, 0.0f}), ecs::EStatus::Ok);
    ASSERT_EQ(world.update(0.016f), ecs::EStatus::Ok);

    ASSERT_NE(world.get<PublicPos>(e), nullptr);
    EXPECT_EQ(world.get<PublicPos>(e)->x, 1.0f);
    EXPECT_STREQ(ecs::kLibraryName, "ECSFramework");
}

template <typename T>
concept HasPublicRegisterComponentDesc = requires(T& world) {
    world.register_component_desc("Name",
                                  std::uint32_t{1},
                                  std::uint32_t{1},
                                  ecs::EComponentFlags::None);
};

static_assert(!HasPublicRegisterComponentDesc<ecs::World>);

TEST(PublicHeaders, HeadersDoNotNameDetail)
{
    const auto include_ecs =
        std::filesystem::path{__FILE__}.parent_path().parent_path() / "include" / "ecs";
    ASSERT_TRUE(std::filesystem::is_directory(include_ecs)) << include_ecs.string();
    int headers = 0;

    for (const auto& entry : std::filesystem::directory_iterator(include_ecs))
    {
        if (entry.path().extension() != ".hpp")
        {
            continue;
        }

        ++headers;
        std::ifstream in(entry.path());
        ASSERT_TRUE(in.good()) << entry.path().string();
        const std::string text((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
        EXPECT_EQ(text.find("namespace detail"), std::string::npos) << entry.path().string();
        EXPECT_EQ(text.find("detail::"), std::string::npos) << entry.path().string();
    }

    EXPECT_GT(headers, 0);
}
