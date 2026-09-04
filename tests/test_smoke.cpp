#include <ecs/ecs.hpp>

#include <gtest/gtest.h>

TEST(Smoke, LibraryLinksAndNamespaceExists) {
    EXPECT_STREQ(ecs::kLibraryName, "ECSFramework");
}
