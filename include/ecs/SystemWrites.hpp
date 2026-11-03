#pragma once

#include <ecs/Writes.hpp>

#include <type_traits>

namespace ecs
{

    template <typename T, typename = void>
    struct SystemWrites
    {
        using type = Writes<>;
    };

    template <typename T>
    struct SystemWrites<T, std::void_t<typename T::Writes>>
    {
        using type = typename T::Writes;
    };

} // namespace ecs
