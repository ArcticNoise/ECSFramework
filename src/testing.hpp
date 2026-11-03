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

class World::TestAccess {
public:
    static Status register_component_desc(World& world, ComponentDesc desc) {
        return world.register_component_desc(desc.name, desc.size, desc.align, desc.flags);
    }
};

namespace testing {

inline Status register_component_desc(World& world, ComponentDesc desc) {
    return World::TestAccess::register_component_desc(world, desc);
}

} // namespace testing
} // namespace ecs
