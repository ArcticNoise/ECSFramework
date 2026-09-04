#pragma once

#include <ecs/component.hpp>
#include <ecs/entity.hpp>
#include <ecs/status.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ecs::detail {

inline constexpr std::size_t kMaxComponentTypes = 65535;

class ComponentRegistry {
public:
    struct TypeInfo {
        ComponentTypeId id = 0;
        ComponentFlags flags = ComponentFlags::None;
        std::uint32_t size = 0;
        std::uint32_t align = 0;
    };

    Status register_type(const void* type_key,
                         const char* name,
                         ComponentFlags flags,
                         std::uint32_t size,
                         std::uint32_t align);
    Status build();
    [[nodiscard]] Result<ComponentTypeId> id_of(const void* type_key) const;
    [[nodiscard]] Result<TypeInfo> type_info(const void* type_key) const;
    [[nodiscard]] std::size_t type_count() const;
    [[nodiscard]] TypeInfo type_at(std::size_t index) const;
    [[nodiscard]] const char* name_at(std::size_t index) const;
    void testing_pad_to(std::size_t count);

private:
    struct Entry {
        const void* key = nullptr;
        const char* name = "";
        ComponentFlags flags = ComponentFlags::None;
        ComponentTypeId id = 0;
        std::uint32_t size = 0;
        std::uint32_t align = 0;
    };

    std::vector<Entry> entries_;
    bool built_ = false;
};

} // namespace ecs::detail
