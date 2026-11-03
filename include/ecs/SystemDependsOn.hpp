#pragma once

#include <ecs/DependsOn.hpp>

#include <type_traits>

namespace ecs
{

    template <typename T, typename = void>
    struct SystemDependsOn
    {
        using type = DependsOn<>;
    };

    template <typename T>
    struct SystemDependsOn<T, std::void_t<typename T::DependsOn>>
    {
        using type = typename T::DependsOn;
    };

} // namespace ecs
