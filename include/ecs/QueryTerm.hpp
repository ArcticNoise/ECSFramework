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

    template <typename... Ts>
    struct Or;

    struct IncludeDisabled;

    struct OnlyDisabled;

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

    template <typename... Ts>
    inline constexpr bool is_query_wrapper_v<Or<Ts...>> = true;

    template <>
    inline constexpr bool is_query_wrapper_v<IncludeDisabled> = true;

    template <>
    inline constexpr bool is_query_wrapper_v<OnlyDisabled> = true;

    template <typename T>
    inline constexpr std::size_t or_term_count_v = 0;

    template <typename... Ts>
    inline constexpr std::size_t or_term_count_v<Or<Ts...>> = sizeof...(Ts);

    template <typename T>
    inline constexpr std::size_t or_group_count_v = 0;

    template <typename... Ts>
    inline constexpr std::size_t or_group_count_v<Or<Ts...>> = 1;

    template <typename T>
    struct QueryTerm
    {
        using component = std::remove_cv_t<std::remove_reference_t<T>>;
        static constexpr bool is_exclude = false;
        static constexpr bool is_optional = false;
        static constexpr bool is_changed = false;
        static constexpr bool is_added = false;
        static constexpr bool is_or = false;
        static constexpr bool is_enable = false;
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
        static constexpr bool is_or = false;
        static constexpr bool is_enable = false;
        static constexpr bool is_const = true;
    };

    template <typename T>
    struct QueryTerm<Optional<T>>
    {
        static_assert(!is_query_wrapper_v<std::remove_cv_t<T>>);
        using component = std::remove_cv_t<std::remove_reference_t<T>>;
        static constexpr bool is_exclude = false;
        static constexpr bool is_optional = true;
        static constexpr bool is_changed = false;
        static constexpr bool is_added = false;
        static constexpr bool is_or = false;
        static constexpr bool is_enable = false;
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
        static constexpr bool is_or = false;
        static constexpr bool is_enable = false;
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
        static constexpr bool is_or = false;
        static constexpr bool is_enable = false;
        static constexpr bool is_const = std::is_const_v<std::remove_reference_t<T>>;
    };

    template <typename... Ts>
    struct QueryTerm<Or<Ts...>>
    {
        static_assert(sizeof...(Ts) > 0);
        static_assert((!is_query_wrapper_v<std::remove_cv_t<Ts>> && ...));
        static constexpr bool is_exclude = false;
        static constexpr bool is_optional = false;
        static constexpr bool is_changed = false;
        static constexpr bool is_added = false;
        static constexpr bool is_or = true;
        static constexpr bool is_enable = false;
        static constexpr bool is_const = true;
    };

    template <>
    struct QueryTerm<IncludeDisabled>
    {
        using component = void;
        static constexpr bool is_exclude = false;
        static constexpr bool is_optional = false;
        static constexpr bool is_changed = false;
        static constexpr bool is_added = false;
        static constexpr bool is_or = false;
        static constexpr bool is_enable = true;
        static constexpr bool is_const = true;
    };

    template <>
    struct QueryTerm<OnlyDisabled>
    {
        using component = void;
        static constexpr bool is_exclude = false;
        static constexpr bool is_optional = false;
        static constexpr bool is_changed = false;
        static constexpr bool is_added = false;
        static constexpr bool is_or = false;
        static constexpr bool is_enable = true;
        static constexpr bool is_const = true;
    };
} // namespace ecs
