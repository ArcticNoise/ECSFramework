#pragma once

#include <ecs/entity.hpp>

#include <cstdint>

namespace ecs {

template <typename T>
struct OnAdded {};

template <typename T>
struct OnModified {};

template <typename T>
struct OnRemoved {};

enum class ObserverKind : std::uint8_t {
    Added = 0,
    Modified = 1,
    Removed = 2,
};

namespace observer_detail {

template <typename E>
struct event_traits;

template <typename T>
struct event_traits<OnAdded<T>> {
    using component = T;
    static constexpr ObserverKind kind = ObserverKind::Added;
};

template <typename T>
struct event_traits<OnModified<T>> {
    using component = T;
    static constexpr ObserverKind kind = ObserverKind::Modified;
};

template <typename T>
struct event_traits<OnRemoved<T>> {
    using component = T;
    static constexpr ObserverKind kind = ObserverKind::Removed;
};

} // namespace observer_detail

} // namespace ecs
