#pragma once

#include <ecs/entity.hpp>

#include <cstddef>
#include <type_traits>

namespace ecs {

class World;

template <typename T>
struct Exclude {};

template <typename... Cs>
class Query {
public:
    Query() = default;

    template <typename Fn>
    void each(Fn&& fn) const;

    [[nodiscard]] std::size_t count() const;

private:
    friend class World;

    explicit Query(World* world)
        : world_(world) {}

    template <typename Term>
    static decltype(auto) fetch_ref(World* world, std::uint32_t arch, std::uint32_t row);

    template <typename Fn, typename... Acc>
    static void invoke(Fn&& fn,
                       World* world,
                       Entity e,
                       std::uint32_t arch,
                       std::uint32_t row,
                       Acc&&... acc);

    template <typename Term, typename... Rest, typename Fn, typename... Acc>
    static void invoke(Fn&& fn,
                       World* world,
                       Entity e,
                       std::uint32_t arch,
                       std::uint32_t row,
                       Acc&&... acc);

    template <typename T>
    struct term_traits {
        using component = std::remove_cv_t<std::remove_reference_t<T>>;
        static constexpr bool is_exclude = false;
        static constexpr bool is_const = std::is_const_v<std::remove_reference_t<T>>;
    };

    template <typename T>
    struct term_traits<Exclude<T>> {
        using component = std::remove_cv_t<T>;
        static constexpr bool is_exclude = true;
        static constexpr bool is_const = true;
    };

    World* world_ = nullptr;
};

} // namespace ecs
