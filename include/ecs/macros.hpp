#pragma once

#include <ecs/ArrayTraits.hpp>
#include <ecs/ComponentTraits.hpp>
#include <ecs/EComponentFlags.hpp>
#include <ecs/EPhase.hpp>
#include <ecs/ERelationCleanup.hpp>
#include <ecs/ERelationFlags.hpp>
#include <ecs/MessageTraits.hpp>
#include <ecs/RelationTraits.hpp>

#include <cstdint>
#include <type_traits>

// Member macros for system and component types. No static constructors / registration side effects.
#define ECS_COMPONENT_EX(Type, FlagsExpr)                                                          \
    template <>                                                                                    \
    struct ecs::ComponentTraits<Type>                                                              \
    {                                                                                              \
        static constexpr const char* name()                                                        \
        {                                                                                          \
            return #Type;                                                                          \
        }                                                                                          \
        static constexpr ecs::EComponentFlags flags()                                              \
        {                                                                                          \
            return (FlagsExpr);                                                                    \
        }                                                                                          \
    };                                                                                             \
    static_assert(std::is_trivially_copyable_v<Type>);                                             \
    static_assert(std::is_trivially_destructible_v<Type>)

#define ECS_COMPONENT(Type) ECS_COMPONENT_EX(Type, ecs::EComponentFlags::None)

#define ECS_COMPONENT_ONEFRAME(Type) ECS_COMPONENT_EX(Type, ecs::EComponentFlags::OneFrame)

#define ECS_COMPONENT_SINGLETON(Type) ECS_COMPONENT_EX(Type, ecs::EComponentFlags::Singleton)

#define ECS_COMPONENT_ONEFRAME_SINGLETON(Type)                                                     \
    ECS_COMPONENT_EX(Type,                                                                         \
                     static_cast<ecs::EComponentFlags>(                                            \
                         static_cast<std::uint8_t>(ecs::EComponentFlags::OneFrame) |               \
                         static_cast<std::uint8_t>(ecs::EComponentFlags::Singleton)))

#define ECS_RELATION_EX(Type, CleanupExpr, FlagsExpr)                                              \
    template <>                                                                                    \
    struct ecs::RelationTraits<Type>                                                               \
    {                                                                                              \
        static constexpr const char* name()                                                        \
        {                                                                                          \
            return #Type;                                                                          \
        }                                                                                          \
        static constexpr ecs::ERelationCleanup cleanup()                                           \
        {                                                                                          \
            return (CleanupExpr);                                                                  \
        }                                                                                          \
        static constexpr ecs::ERelationFlags flags()                                               \
        {                                                                                          \
            return (FlagsExpr);                                                                    \
        }                                                                                          \
    };                                                                                             \
    static_assert(std::is_trivially_copyable_v<Type>);                                             \
    static_assert(std::is_trivially_destructible_v<Type>)

#define ECS_RELATION(Type)                                                                         \
    ECS_RELATION_EX(Type, ecs::ERelationCleanup::RemoveLink, ecs::ERelationFlags::None)

#define ECS_RELATION_CHILD(Type)                                                                   \
    ECS_RELATION_EX(Type, ecs::ERelationCleanup::DestroySource, ecs::ERelationFlags::Exclusive)

#define ECS_MESSAGE(Type)                                                                          \
    template <>                                                                                    \
    struct ecs::MessageTraits<Type>                                                                \
    {                                                                                              \
        static constexpr const char* name()                                                        \
        {                                                                                          \
            return #Type;                                                                          \
        }                                                                                          \
    };                                                                                             \
    static_assert(std::is_trivially_copyable_v<Type>);                                             \
    static_assert(std::is_trivially_destructible_v<Type>)

#define ECS_ARRAY(Type)                                                                            \
    template <>                                                                                    \
    struct ecs::ArrayTraits<Type>                                                                  \
    {                                                                                              \
        static constexpr const char* name()                                                        \
        {                                                                                          \
            return #Type;                                                                          \
        }                                                                                          \
    };                                                                                             \
    static_assert(std::is_trivially_copyable_v<Type>);                                             \
    static_assert(std::is_trivially_destructible_v<Type>);                                         \
    static_assert(!std::is_empty_v<Type>)

#define ECS_SYSTEM_NAME(Type) static constexpr const char* ecs_name = #Type

#define ECS_SYSTEM(Type, PhaseExpr)                                                                \
    static constexpr const char* ecs_name = #Type;                                                 \
    static constexpr ecs::EPhase phase = (PhaseExpr)
