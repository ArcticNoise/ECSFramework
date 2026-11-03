#include "chunk.hpp"

#include <algorithm>
#include <cstring>

namespace
{
    using ecs::Entity;
    using ecs::detail::ComponentInfo;

    constexpr std::size_t kChunkHeaderBytes = 8;
    constexpr std::size_t kMinColumnAlign = 16;

    [[nodiscard]] std::size_t align_up(std::size_t value, std::size_t alignment)
    {
        if (alignment <= 1)
        {
            return value;
        }

        return (value + alignment - 1) / alignment * alignment;
    }

    [[nodiscard]] std::size_t clamp_align(std::uint32_t align)
    {
        return align == 0 ? 1 : static_cast<std::size_t>(align);
    }

    [[nodiscard]] std::size_t column_align(std::uint32_t align)
    {
        const std::size_t a = clamp_align(align);
        return a < kMinColumnAlign ? kMinColumnAlign : a;
    }

    struct BuiltLayout
    {
        std::uint32_t capacity = 0;
        std::size_t bytes = 0;
        std::size_t entity_offset = 0;
        std::size_t dirty_offset = 0;
        std::vector<std::size_t> column_offsets;
    };

    [[nodiscard]] BuiltLayout make_layout(std::uint32_t cap,
                                          const ComponentInfo* components,
                                          std::size_t component_count)
    {
        BuiltLayout layout;
        layout.capacity = cap;
        layout.column_offsets.resize(component_count);

        std::size_t offset = kChunkHeaderBytes;
        offset = align_up(offset, alignof(Entity));
        layout.entity_offset = offset;
        offset += static_cast<std::size_t>(cap) * sizeof(Entity);

        for (std::size_t i = 0; i < component_count; ++i)
        {
            const std::size_t a = column_align(components[i].align);
            offset = align_up(offset, a);
            layout.column_offsets[i] = offset;
            offset += static_cast<std::size_t>(cap) * components[i].size;
        }

        layout.dirty_offset = offset;
        offset += (static_cast<std::size_t>(cap) + 7) / 8;
        layout.bytes = offset;
        return layout;
    }

    [[nodiscard]] std::uint32_t find_capacity(std::uint32_t chunk_bytes,
                                              const ComponentInfo* components,
                                              std::size_t component_count)
    {
        if (make_layout(1, components, component_count).bytes > chunk_bytes)
        {
            return 1;
        }

        std::uint32_t lo = 1;
        std::uint32_t hi = chunk_bytes < 1 ? 1 : chunk_bytes;

        while (lo < hi)
        {
            const std::uint32_t mid = lo + (hi - lo + 1) / 2;

            if (make_layout(mid, components, component_count).bytes <= chunk_bytes)
            {
                lo = mid;
            }
            else
            {
                hi = mid - 1;
            }
        }

        return lo;
    }

    void set_bit(std::uint8_t* bits, std::uint32_t row, bool value)
    {
        const std::uint32_t byte_index = row / 8;
        const std::uint8_t mask = static_cast<std::uint8_t>(1u << (row % 8));

        if (value)
        {
            bits[byte_index] = static_cast<std::uint8_t>(bits[byte_index] | mask);
        }
        else
        {
            bits[byte_index] =
                static_cast<std::uint8_t>(bits[byte_index] & static_cast<std::uint8_t>(~mask));
        }
    }

    [[nodiscard]] bool get_bit(const std::uint8_t* bits, std::uint32_t row)
    {
        const std::uint32_t byte_index = row / 8;
        const std::uint8_t mask = static_cast<std::uint8_t>(1u << (row % 8));
        return (bits[byte_index] & mask) != 0;
    }
} // namespace

namespace ecs::detail
{
    Chunk::Chunk(std::uint32_t chunk_bytes,
                 const ComponentInfo* components,
                 std::size_t component_count)
    {
        const ComponentInfo* comps = component_count == 0 ? nullptr : components;
        const std::uint32_t cap = find_capacity(chunk_bytes, comps, component_count);
        const BuiltLayout layout = make_layout(cap, comps, component_count);

        std::size_t alloc_align = kMinColumnAlign;

        for (std::size_t i = 0; i < component_count; ++i)
        {
            alloc_align = (std::max)(alloc_align, column_align(components[i].align));
        }

        flag_bytes_ = (layout.capacity + 7u) / 8u;
        const std::size_t mark_bytes = static_cast<std::size_t>(flag_bytes_) * component_count * 2u;
        std::size_t alloc_bytes = layout.bytes + mark_bytes;

        if (alloc_bytes == 0)
        {
            alloc_bytes = 1;
        }

        data_.get_deleter().alignment = alloc_align;
        data_.reset(
            static_cast<std::byte*>(::operator new(alloc_bytes, std::align_val_t{alloc_align})));
        std::memset(data_.get(), 0, alloc_bytes);

        std::byte* base = data_.get();
        entities_ = reinterpret_cast<Entity*>(base + layout.entity_offset);
        dirty_ = reinterpret_cast<std::uint8_t*>(base + layout.dirty_offset);
        capacity_ = layout.capacity;
        count_ = 0;

        if (component_count > 0 && flag_bytes_ > 0)
        {
            changed_ = reinterpret_cast<std::uint8_t*>(base + layout.bytes);
            added_ = changed_ + static_cast<std::size_t>(flag_bytes_) * component_count;
        }

        columns_.resize(component_count);
        types_.resize(component_count);
        sizes_.resize(component_count);

        for (std::size_t i = 0; i < component_count; ++i)
        {
            columns_[i] = base + layout.column_offsets[i];
            types_[i] = components[i].id;
            sizes_[i] = components[i].size;
        }
    }

    std::uint32_t Chunk::capacity() const
    {
        return capacity_;
    }

    std::uint32_t Chunk::count() const
    {
        return count_;
    }

    std::uint32_t Chunk::insert(Entity entity)
    {
        const std::uint32_t row = count_;
        entities_[row] = entity;
        set_bit(dirty_, row, false);
        clear_row_marks(row);
        ++count_;
        return row;
    }

    void Chunk::erase_swap(std::uint32_t row)
    {
        if (row >= count_)
        {
            return;
        }

        const std::uint32_t last = count_ - 1;

        if (row != last)
        {
            entities_[row] = entities_[last];

            for (std::size_t i = 0; i < columns_.size(); ++i)
            {
                auto* bytes = static_cast<std::byte*>(columns_[i]);
                const std::uint32_t size = sizes_[i];

                if (size == 0)
                {
                    continue;
                }

                std::memcpy(bytes + static_cast<std::size_t>(row) * size,
                            bytes + static_cast<std::size_t>(last) * size,
                            size);
            }

            set_bit(dirty_, row, get_bit(dirty_, last));
            move_marks(last, row);
        }

        --count_;
    }

    Entity Chunk::entity_at(std::uint32_t row) const
    {
        if (row >= count_)
        {
            return kNullEntity;
        }

        return entities_[row];
    }

    void* Chunk::column(ComponentTypeId type)
    {
        return const_cast<void*>(static_cast<const Chunk*>(this)->column(type));
    }

    const void* Chunk::column(ComponentTypeId type) const
    {
        for (std::size_t i = 0; i < types_.size(); ++i)
        {
            if (types_[i] == type)
            {
                return columns_[i];
            }
        }

        return nullptr;
    }

    void Chunk::set_dirty(std::uint32_t row, bool value)
    {
        if (dirty_ == nullptr || row >= count_)
        {
            return;
        }

        set_bit(dirty_, row, value);
    }

    bool Chunk::is_dirty(std::uint32_t row) const
    {
        if (dirty_ == nullptr || row >= count_)
        {
            return false;
        }

        return get_bit(dirty_, row);
    }

    void Chunk::clear_dirty()
    {
        if (dirty_ == nullptr || capacity_ == 0)
        {
            return;
        }

        std::memset(dirty_, 0, (static_cast<std::size_t>(capacity_) + 7) / 8);
    }

    std::size_t Chunk::column_index(ComponentTypeId type) const
    {
        for (std::size_t i = 0; i < types_.size(); ++i)
        {
            if (types_[i] == type)
            {
                return i;
            }
        }

        return static_cast<std::size_t>(-1);
    }

    void Chunk::set_mark_at(std::size_t column, std::uint32_t row, EColumnMark mark, bool value)
    {
        std::uint8_t* origin = mark == EColumnMark::Added ? added_ : changed_;

        if (origin == nullptr || column >= types_.size() || flag_bytes_ == 0 || row >= capacity_)
        {
            return;
        }

        set_bit(origin + column * flag_bytes_, row, value);
    }

    bool Chunk::test_mark_at(std::size_t column, std::uint32_t row, EColumnMark mark) const
    {
        const std::uint8_t* origin = mark == EColumnMark::Added ? added_ : changed_;

        if (origin == nullptr || column >= types_.size() || flag_bytes_ == 0 || row >= capacity_)
        {
            return false;
        }

        return get_bit(origin + column * flag_bytes_, row);
    }

    void Chunk::set_mark(ComponentTypeId type, std::uint32_t row, EColumnMark mark, bool value)
    {
        const std::size_t column = column_index(type);

        if (column == static_cast<std::size_t>(-1))
        {
            return;
        }

        set_mark_at(column, row, mark, value);
    }

    bool Chunk::test_mark(ComponentTypeId type, std::uint32_t row, EColumnMark mark) const
    {
        if (row >= count_)
        {
            return false;
        }

        const std::size_t column = column_index(type);

        if (column == static_cast<std::size_t>(-1))
        {
            return false;
        }

        return test_mark_at(column, row, mark);
    }

    void Chunk::copy_marks(ComponentTypeId type,
                           std::uint32_t from_row,
                           Chunk& dst,
                           std::uint32_t to_row) const
    {
        const std::size_t src_column = column_index(type);
        const std::size_t dst_column = dst.column_index(type);

        if (src_column == static_cast<std::size_t>(-1) ||
            dst_column == static_cast<std::size_t>(-1))
        {
            return;
        }

        dst.set_mark_at(dst_column,
                        to_row,
                        EColumnMark::Changed,
                        test_mark_at(src_column, from_row, EColumnMark::Changed));
        dst.set_mark_at(dst_column,
                        to_row,
                        EColumnMark::Added,
                        test_mark_at(src_column, from_row, EColumnMark::Added));
    }

    void Chunk::move_marks(std::uint32_t from_row, std::uint32_t to_row)
    {
        for (std::size_t column = 0; column < types_.size(); ++column)
        {
            set_mark_at(column,
                        to_row,
                        EColumnMark::Changed,
                        test_mark_at(column, from_row, EColumnMark::Changed));
            set_mark_at(column,
                        to_row,
                        EColumnMark::Added,
                        test_mark_at(column, from_row, EColumnMark::Added));
        }
    }

    void Chunk::clear_row_marks(std::uint32_t row)
    {
        for (std::size_t column = 0; column < types_.size(); ++column)
        {
            set_mark_at(column, row, EColumnMark::Changed, false);
            set_mark_at(column, row, EColumnMark::Added, false);
        }
    }

    void Chunk::clear_marks()
    {
        const std::size_t bytes = static_cast<std::size_t>(flag_bytes_) * types_.size();

        if (bytes == 0)
        {
            return;
        }

        if (changed_ != nullptr)
        {
            std::memset(changed_, 0, bytes);
        }

        if (added_ != nullptr)
        {
            std::memset(added_, 0, bytes);
        }
    }
} // namespace ecs::detail
