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

namespace testing {

class WorldAccess {
public:
    static Status register_component_desc(World& world, ComponentDesc desc);
    static void fill_component_registry(World& world, std::size_t count);
};

inline Status register_component_desc(World& world, ComponentDesc desc) {
    return WorldAccess::register_component_desc(world, desc);
}

inline void fill_component_registry(World& world, std::size_t count) {
    WorldAccess::fill_component_registry(world, count);
}

} // namespace testing
} // namespace ecs
