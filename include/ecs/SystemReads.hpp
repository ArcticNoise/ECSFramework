#pragma once

#include <ecs/Reads.hpp>

#include <type_traits>

namespace ecs
{

    template <typename T, typename = void>
    struct SystemReads
    {
        using type = Reads<>;
    };

    template <typename T>
    struct SystemReads<T, std::void_t<typename T::Reads>>
    {
        using type = typename T::Reads;
    };

} // namespace ecs
