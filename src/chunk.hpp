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
    };

} // namespace ecs::detail
