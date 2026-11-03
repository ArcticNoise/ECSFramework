#pragma once

#include <cstddef>
#include <type_traits>
#include <utility>

namespace ecs
{

    template <typename Pack>
    inline constexpr std::size_t system_pack_count_v = 0;

    template <template <typename...> class Pack, typename... Ts>
    inline constexpr std::size_t system_pack_count_v<Pack<Ts...>> = sizeof...(Ts);

    template <typename Pack>
    struct SystemForEachType;

    template <template <typename...> class Pack, typename... Ts>
    struct SystemForEachType<Pack<Ts...>>
    {
        template <typename F>
        static void apply(F&& f)
        {
            (f(std::type_identity<Ts>{}), ...);
        }
    };

} // namespace ecs
