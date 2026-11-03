#pragma once

#include <ecs/EStatus.hpp>

#include <cstddef>
#include <cstdint>

namespace ecs
{
    struct ComponentSerializer
    {
        EStatus (*write)(const void* src,
                         std::byte* dst,
                         std::uint32_t capacity,
                         std::uint32_t* written,
                         void* user) = nullptr;
        EStatus (*read)(const std::byte* src,
                        std::uint32_t size,
                        void* dst,
                        std::uint32_t* consumed,
                        void* user) = nullptr;
        void* user = nullptr;
    };
} // namespace ecs
