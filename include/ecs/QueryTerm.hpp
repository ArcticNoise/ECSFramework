#pragma once

#include <ecs/RelationAny.hpp>
#include <ecs/RelationTo.hpp>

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

    template <typename R>
    inline constexpr bool is_query_wrapper_v<RelationTo<R>> = true;

    template <typename R>
    inline constexpr bool is_query_wrapper_v<RelationAny<R>> = true;

    template <typename T>
    inline constexpr bool is_enable_term_v = false;

    template <>
    inline constexpr bool is_enable_term_v<IncludeDisabled> = true;

    template <>
    inline constexpr bool is_enable_term_v<OnlyDisabled> = true;

    template <typename T>
    inline constexpr bool is_relation_to_v = false;

    template <typename R>
    inline constexpr bool is_relation_to_v<RelationTo<R>> = true;

    template <typename T>
    inline constexpr bool is_relation_any_v = false;

    template <typename R>
    inline constexpr bool is_relation_any_v<RelationAny<R>> = true;

    template <typename T>
    inline constexpr bool is_relation_term_v = is_relation_to_v<T> || is_relation_any_v<T>;

    // Empty relations store no bytes, so the term is presence-only and always a read.
    template <typename T>
    inline constexpr bool relation_passes_payload_v = false;

    template <typename R>
    inline constexpr bool relation_passes_payload_v<RelationTo<R>> =
        !std::is_empty_v<std::remove_cv_t<R>>;

    template <typename T>
    inline constexpr bool relation_payload_const_v = true;

    template <typename R>
    inline constexpr bool relation_payload_const_v<RelationTo<R>> =
        std::is_const_v<R> || std::is_empty_v<std::remove_cv_t<R>>;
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
        static constexpr bool is_const = true;
    };

    template <typename R>
    struct QueryTerm<RelationTo<R>>
    {
        static_assert(!is_query_wrapper_v<std::remove_cv_t<R>>);
        using relation = std::remove_cv_t<R>;
        static constexpr bool is_exclude = false;
        static constexpr bool is_optional = false;
        static constexpr bool is_changed = false;
        static constexpr bool is_added = false;
        static constexpr bool is_or = false;
        static constexpr bool is_const = relation_payload_const_v<RelationTo<R>>;
    };

    template <typename R>
    struct QueryTerm<RelationAny<R>>
    {
        static_assert(!is_query_wrapper_v<std::remove_cv_t<R>>);
        using relation = std::remove_cv_t<R>;
        static constexpr bool is_exclude = false;
        static constexpr bool is_optional = false;
        static constexpr bool is_changed = false;
        static constexpr bool is_added = false;
        static constexpr bool is_or = false;
        static constexpr bool is_const = true;
    };

    // Facts about a whole query pack. These are variable templates, not immediately invoked
    // lambdas: MSVC 19.50 reports C2011 for a lambda in a constexpr initializer inside a
    // function template. An empty || fold is false.
    template <typename... Cs>
    inline constexpr bool query_has_optional_v = (QueryTerm<Cs>::is_optional || ...);

    template <typename... Cs>
    inline constexpr bool query_has_row_filter_v =
        ((QueryTerm<Cs>::is_changed || QueryTerm<Cs>::is_added) || ...);
} // namespace ecs
