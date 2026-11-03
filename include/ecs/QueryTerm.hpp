#pragma once

#include <type_traits>

namespace ecs
{
    template <typename T>
    struct Exclude;

    template <typename T>
    struct Optional;

    template <typename T>
    struct Changed;

    template <typename T>
    struct Added;

    template <typename T>
    struct QueryTerm
    {
        using component = std::remove_cv_t<std::remove_reference_t<T>>;
        static constexpr bool is_exclude = false;
        static constexpr bool is_optional = false;
        static constexpr bool is_changed = false;
        static constexpr bool is_added = false;
        static constexpr bool is_const = std::is_const_v<std::remove_reference_t<T>>;
    };

    template <typename T>
    struct QueryTerm<Exclude<T>>
    {
        using component = std::remove_cv_t<T>;
        static constexpr bool is_exclude = true;
        static constexpr bool is_optional = false;
        static constexpr bool is_changed = false;
        static constexpr bool is_added = false;
        static constexpr bool is_const = true;
    };

    template <typename T>
    inline constexpr bool is_query_wrapper_v = false;

    template <typename T>
    inline constexpr bool is_query_wrapper_v<Exclude<T>> = true;

    template <typename T>
    inline constexpr bool is_query_wrapper_v<Optional<T>> = true;

    template <typename T>
    inline constexpr bool is_query_wrapper_v<Changed<T>> = true;

    template <typename T>
    inline constexpr bool is_query_wrapper_v<Added<T>> = true;

    template <typename T>
    struct QueryTerm<Optional<T>>
    {
        static_assert(!is_query_wrapper_v<std::remove_cv_t<T>>);
        using component = std::remove_cv_t<std::remove_reference_t<T>>;
        static constexpr bool is_exclude = false;
        static constexpr bool is_optional = true;
        static constexpr bool is_changed = false;
        static constexpr bool is_added = false;
        static constexpr bool is_const = std::is_const_v<std::remove_reference_t<T>>;
    };

    template <typename T>
    struct QueryTerm<Changed<T>>
    {
        static_assert(!is_query_wrapper_v<std::remove_cv_t<T>>);
        using component = std::remove_cv_t<std::remove_reference_t<T>>;
        static constexpr bool is_exclude = false;
        static constexpr bool is_optional = false;
        static constexpr bool is_changed = true;
        static constexpr bool is_added = false;
        static constexpr bool is_const = std::is_const_v<std::remove_reference_t<T>>;
    };

    template <typename T>
    struct QueryTerm<Added<T>>
    {
        static_assert(!is_query_wrapper_v<std::remove_cv_t<T>>);
        using component = std::remove_cv_t<std::remove_reference_t<T>>;
        static constexpr bool is_exclude = false;
        static constexpr bool is_optional = false;
        static constexpr bool is_changed = false;
        static constexpr bool is_added = true;
        static constexpr bool is_const = std::is_const_v<std::remove_reference_t<T>>;
    };
} // namespace ecs
