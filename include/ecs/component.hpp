#pragma once

#include <cstdint>
#include <type_traits>

namespace ecs {

enum class ComponentFlags : std::uint8_t {
    None = 0,
    OneFrame = 1 << 0,
    Singleton = 1 << 1,
};

[[nodiscard]] constexpr bool has_flag(ComponentFlags value, ComponentFlags flag) {
    return (static_cast<std::uint8_t>(value) & static_cast<std::uint8_t>(flag)) != 0;
}

template <typename T>
struct ComponentTraits {
    static constexpr const char* name() { return "UNREGISTERED"; }
    static constexpr ComponentFlags flags() { return ComponentFlags::None; }
};

} // namespace ecs

#define ECS_COMPONENT_EX(Type, FlagsExpr)                                                          \
    template <>                                                                                    \
    struct ecs::ComponentTraits<Type> {                                                            \
        static constexpr const char* name() {                                                      \
            return #Type;                                                                          \
        }                                                                                          \
        static constexpr ecs::ComponentFlags flags() {                                             \
            return (FlagsExpr);                                                                    \
        }                                                                                          \
    };                                                                                             \
    static_assert(std::is_trivially_copyable_v<Type>);                                             \
    static_assert(std::is_trivially_destructible_v<Type>)

#define ECS_COMPONENT(Type) ECS_COMPONENT_EX(Type, ecs::ComponentFlags::None)

#define ECS_COMPONENT_ONEFRAME(Type) ECS_COMPONENT_EX(Type, ecs::ComponentFlags::OneFrame)

#define ECS_COMPONENT_SINGLETON(Type) ECS_COMPONENT_EX(Type, ecs::ComponentFlags::Singleton)

#define ECS_COMPONENT_ONEFRAME_SINGLETON(Type)                                                     \
    ECS_COMPONENT_EX(Type,                                                                         \
                     static_cast<ecs::ComponentFlags>(                                             \
                         static_cast<std::uint8_t>(ecs::ComponentFlags::OneFrame) |                \
                         static_cast<std::uint8_t>(ecs::ComponentFlags::Singleton)))
