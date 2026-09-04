#pragma once

#include <ecs/component.hpp>
#include <ecs/status.hpp>

#include <cstddef>
#include <cstdint>

namespace ecs {

class World;

struct ComponentDesc {
    const char* name = "";
    std::uint16_t size = 0;
    std::uint16_t align = 1;
    ComponentFlags flags = ComponentFlags::None;
};

Status ecs_testing_register_component_desc(World& world,
                                           const char* name,
                                           std::uint32_t size,
                                           std::uint32_t align,
                                           ComponentFlags flags);
void ecs_testing_fill_component_registry(World& world, std::size_t count);

namespace testing {

inline Status register_component_desc(World& world, ComponentDesc desc) {
    return ecs_testing_register_component_desc(world, desc.name, desc.size, desc.align, desc.flags);
}

inline void fill_component_registry(World& world, std::size_t count) {
    ecs_testing_fill_component_registry(world, count);
}

} // namespace testing
} // namespace ecs
