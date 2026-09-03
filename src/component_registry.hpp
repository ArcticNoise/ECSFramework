#pragma once

#include <ecs/component.hpp>
#include <ecs/entity.hpp>
#include <ecs/status.hpp>

#include <cstddef>
#include <vector>

namespace ecs::detail {

inline constexpr std::size_t kMaxComponentTypes = 65535;

class ComponentRegistry {
public:
    Status register_type(const void* type_key, const char* name, ComponentFlags flags);
    Status build();
    [[nodiscard]] Result<ComponentTypeId> id_of(const void* type_key) const;

private:
    struct Entry {
        const void* key = nullptr;
        const char* name = "";
        ComponentFlags flags = ComponentFlags::None;
        ComponentTypeId id = 0;
    };

    std::vector<Entry> entries_;
    bool built_ = false;
};

} // namespace ecs::detail
