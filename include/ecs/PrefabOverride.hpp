#pragma once

#include <ecs/PrefabId.hpp>

namespace ecs
{
    template <typename T>
    struct PrefabOverride
    {
        PrefabId node{};
        T value{};
    };
} // namespace ecs
