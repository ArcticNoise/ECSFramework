#pragma once

#include <ecs/ComponentTypeId.hpp>
#include <ecs/Entity.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <vector>

namespace ecs::detail
{
    enum class EColumnMark : std::uint8_t
    {
        Changed = 0,
        Added = 1,
    };

    struct ComponentInfo
    {
        ComponentTypeId id = 0;
        std::uint32_t size = 0;
        std::uint32_t align = 0;
    };

    class Chunk
    {
    public:
        Chunk(std::uint32_t chunk_bytes,
              const ComponentInfo* components,
              std::size_t component_count);

        Chunk(const Chunk&) = delete;
        Chunk& operator=(const Chunk&) = delete;
        Chunk(Chunk&&) noexcept = default;
        Chunk& operator=(Chunk&&) noexcept = default;
        ~Chunk() = default;

        [[nodiscard]] std::uint32_t capacity() const;
        [[nodiscard]] std::uint32_t count() const;

        std::uint32_t insert(Entity entity);
        void erase_swap(std::uint32_t row);

        [[nodiscard]] Entity entity_at(std::uint32_t row) const;
        [[nodiscard]] void* column(ComponentTypeId type);
        [[nodiscard]] const void* column(ComponentTypeId type) const;

        void set_dirty(std::uint32_t row, bool value);
        [[nodiscard]] bool is_dirty(std::uint32_t row) const;
        void clear_dirty();

        void set_changed_unchecked(ComponentTypeId type, std::uint32_t local)
        {
            if (changed_ == nullptr || flag_bytes_ == 0 || local >= capacity_ || types_.empty())
            {
                return;
            }

            std::size_t column = 0;

            if (types_.size() != 1 || types_[0] != type)
            {
                bool found = false;

                for (std::size_t i = 0; i < types_.size(); ++i)
                {
                    if (types_[i] == type)
                    {
                        column = i;
                        found = true;
                        break;
                    }
                }

                if (!found)
                {
                    return;
                }
            }

            std::uint8_t* bits = changed_ + column * static_cast<std::size_t>(flag_bytes_);
            const std::uint32_t byte_index = local / 8u;
            const std::uint8_t mask = static_cast<std::uint8_t>(1u << (local % 8u));
            bits[byte_index] = static_cast<std::uint8_t>(bits[byte_index] | mask);
        }

        void set_mark(ComponentTypeId type, std::uint32_t row, EColumnMark mark, bool value);
        [[nodiscard]] bool test_mark(ComponentTypeId type,
                                     std::uint32_t row,
                                     EColumnMark mark) const;
        void copy_marks(ComponentTypeId type,
                        std::uint32_t from_row,
                        Chunk& dst,
                        std::uint32_t to_row) const;
        void move_marks(std::uint32_t from_row, std::uint32_t to_row);
        void clear_row_marks(std::uint32_t row);
        void clear_marks();

    private:
        struct AlignedDeleter
        {
            std::size_t alignment = 16;

            void operator()(std::byte* ptr) const noexcept
            {
                if (ptr != nullptr)
                {
                    ::operator delete(ptr, std::align_val_t{alignment});
                }
            }
        };

        // A nested deleter is not default-constructible while the enclosing class is
        // incomplete, so libstdc++ rejects unique_ptr's zero-argument constructor.
        std::unique_ptr<std::byte, AlignedDeleter> data_{nullptr, AlignedDeleter{}};
        std::uint32_t capacity_ = 0;
        std::uint32_t count_ = 0;
        Entity* entities_ = nullptr;
        std::vector<void*> columns_;
        std::vector<ComponentTypeId> types_;
        std::vector<std::uint32_t> sizes_;
        std::uint8_t* dirty_ = nullptr;
        std::uint8_t* changed_ = nullptr;
        std::uint8_t* added_ = nullptr;
        std::uint32_t flag_bytes_ = 0;

        [[nodiscard]] std::size_t column_index(ComponentTypeId type) const;
        void set_mark_at(std::size_t column, std::uint32_t row, EColumnMark mark, bool value);
        [[nodiscard]] bool test_mark_at(std::size_t column,
                                        std::uint32_t row,
                                        EColumnMark mark) const;
    };
} // namespace ecs::detail
