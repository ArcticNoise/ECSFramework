#pragma once

#include <ecs/Entity.hpp>

#include <cstdint>

namespace ecs
{
    struct SaveSelection
    {
        const Entity* entities = nullptr;
        std::uint32_t entity_count = 0;
        const char* const* components = nullptr;
        std::uint32_t component_count = 0;
        bool singletons = true;
        bool relations = true;
    };
} // namespace ecs
