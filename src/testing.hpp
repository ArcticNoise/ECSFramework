#pragma once

#include <ecs/component.hpp>
#include <ecs/status.hpp>
#include <ecs/world.hpp>

#include <cstdint>

namespace ecs {

struct ComponentDesc {
    const char* name = "";
    std::uint16_t size = 0;
    std::uint16_t align = 1;
    ComponentFlags flags = ComponentFlags::None;
};

namespace testing {

Status register_component_desc(World& world, ComponentDesc desc);

} // namespace testing
} // namespace ecs
