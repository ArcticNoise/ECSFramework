#pragma once

#include <ecs/Excludes.hpp>

#include <type_traits>

namespace ecs
{

    template <typename T, typename = void>
    struct SystemExcludes
    {
        using type = Excludes<>;
    };

    template <typename T>
    struct SystemExcludes<T, std::void_t<typename T::Excludes>>
    {
        using type = typename T::Excludes;
    };

} // namespace ecs
