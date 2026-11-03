#pragma once

#include <ecs/Exclude.hpp>

#include <type_traits>

namespace ecs
{

    template <typename T>
    struct QueryTerm
    {
        using component = std::remove_cv_t<std::remove_reference_t<T>>;
        static constexpr bool is_exclude = false;
        static constexpr bool is_const = std::is_const_v<std::remove_reference_t<T>>;
    };

    template <typename T>
    struct QueryTerm<Exclude<T>>
    {
        using component = std::remove_cv_t<T>;
        static constexpr bool is_exclude = true;
        static constexpr bool is_const = true;
    };

} // namespace ecs
