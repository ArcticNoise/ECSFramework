#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace ecs
{
    // A view of one component column for a contiguous row run.
    // stride 0 is an empty component: every index is the same shared object.
    template <typename T>
    class ColumnSpan
    {
    public:
        ColumnSpan() = default;

        ColumnSpan(T* data, std::uint32_t count, std::uint32_t stride) noexcept
            : data_(data),
              size_(count),
              stride_(stride)
        {
        }

        [[nodiscard]] T* data() const noexcept
        {
            return data_;
        }

        [[nodiscard]] std::uint32_t size() const noexcept
        {
            return size_;
        }

        [[nodiscard]] std::uint32_t stride() const noexcept
        {
            return stride_;
        }

        [[nodiscard]] T& operator[](std::uint32_t index) const noexcept
        {
            using Byte = std::conditional_t<std::is_const_v<T>, const std::byte, std::byte>;
            auto* raw = reinterpret_cast<Byte*>(data_);
            return *reinterpret_cast<T*>(raw + static_cast<std::size_t>(index) * stride_);
        }

    private:
        T* data_ = nullptr;
        std::uint32_t size_ = 0;
        std::uint32_t stride_ = 0;
    };
} // namespace ecs
