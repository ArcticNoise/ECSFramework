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

    void write_bit(std::uint8_t* bits, std::uint32_t local, bool value)
    {
        const std::uint32_t byte_index = local >> 3u;
        const std::uint8_t mask = static_cast<std::uint8_t>(1u << (local & 7u));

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

    bool read_bit(const std::uint8_t* bits, std::uint32_t local)
    {
        const std::uint8_t mask = static_cast<std::uint8_t>(1u << (local & 7u));
        return (bits[local >> 3u] & mask) != 0;
    }

    void clear_bit_span(std::uint8_t* bits, std::uint32_t begin, std::uint32_t end)
    {
        while (begin < end && (begin & 7u) != 0u)
        {
            write_bit(bits, begin, false);
            ++begin;
        }

        const std::uint32_t byte_begin = begin >> 3u;
        const std::uint32_t byte_end = end >> 3u;

        if (byte_end > byte_begin)
        {
            std::memset(bits + byte_begin, 0, static_cast<std::size_t>(byte_end - byte_begin));
        }

        for (std::uint32_t index = byte_end << 3u; index < end; ++index)
        {
            write_bit(bits, index, false);
        }
    }

    void copy_bit_span(const std::uint8_t* src,
                       std::uint32_t src_local,
                       std::uint8_t* dst,
                       std::uint32_t dst_local,
                       std::uint32_t count)
    {
        if (((src_local | dst_local) & 7u) == 0u)
        {
            const std::uint32_t whole = count >> 3u;

            if (whole != 0u)
            {
                std::memcpy(dst + (dst_local >> 3u), src + (src_local >> 3u), whole);
            }

            for (std::uint32_t bit = whole << 3u; bit < count; ++bit)
            {
                write_bit(dst, dst_local + bit, read_bit(src, src_local + bit));
            }

            return;
        }

        for (std::uint32_t index = 0; index < count; ++index)
        {
            write_bit(dst, dst_local + index, read_bit(src, src_local + index));
        }
    }
} // namespace

namespace ecs::detail
{
    Chunk::Chunk(std::uint32_t chunk_bytes,
                 const ComponentInfo* components,
                 std::size_t component_count,
                 bool with_marks)
    {
        const ComponentInfo* comps = component_count == 0 ? nullptr : components;
        const std::uint32_t cap = find_capacity(chunk_bytes, comps, component_count);
        const BuiltLayout layout = make_layout(cap, comps, component_count);

        std::size_t alloc_align = kMinColumnAlign;

        for (std::size_t i = 0; i < component_count; ++i)
        {
            alloc_align = (std::max)(alloc_align, column_align(components[i].align));
        }

        std::size_t alloc_bytes = layout.bytes;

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
        capacity_ = layout.capacity;
        count_ = 0;

        columns_.resize(component_count);
        types_.resize(component_count);
        sizes_.resize(component_count);

        for (std::size_t i = 0; i < component_count; ++i)
        {
            columns_[i] = base + layout.column_offsets[i];
            types_[i] = components[i].id;
            sizes_[i] = components[i].size;
        }

        if (with_marks)
        {
            allocate_marks();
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
        ++count_;
        return row;
    }

    void Chunk::erase_swap_unmarked(std::uint32_t row)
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
        }

        --count_;
    }

    void Chunk::erase_swap(std::uint32_t row, bool touch_marks)
    {
        if (!touch_marks || !marks_live())
        {
            erase_swap_unmarked(row);
            return;
        }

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

            move_mark_row(last, row);
        }
        else
        {
            clear_mark_row(row);
        }

        --count_;

        if (count_ == 0)
        {
            clear_marks();
        }
    }

    Entity Chunk::entity_at(std::uint32_t row) const
    {
        if (row >= count_)
        {
            return kNullEntity;
        }

        return entities_[row];
    }

    Entity* Chunk::entities()
    {
        return entities_;
    }

    const Entity* Chunk::entities() const
    {
        return entities_;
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

    void* Chunk::column_at(std::size_t index)
    {
        return const_cast<void*>(static_cast<const Chunk*>(this)->column_at(index));
    }

    const void* Chunk::column_at(std::size_t index) const
    {
        if (index >= columns_.size())
        {
            return nullptr;
        }

        return columns_[index];
    }

    std::uint32_t Chunk::column_size(std::size_t index) const
    {
        if (index >= sizes_.size())
        {
            return 0;
        }

        return sizes_[index];
    }

    std::size_t Chunk::column_count() const
    {
        return columns_.size();
    }

    std::uint32_t Chunk::append_mapped(const Entity* src_entities,
                                       std::uint32_t n,
                                       const std::uint32_t* column_indices,
                                       const void* const* src_columns,
                                       const std::uint32_t* sizes,
                                       std::size_t map_count)
    {
        const std::uint32_t local = count_;

        if (n == 0 || src_entities == nullptr)
        {
            return local;
        }

        std::memcpy(entities_ + local, src_entities, static_cast<std::size_t>(n) * sizeof(Entity));

        for (std::size_t i = 0; i < map_count; ++i)
        {
            const std::uint32_t size = sizes != nullptr ? sizes[i] : 0;

            if (size == 0 || src_columns == nullptr || src_columns[i] == nullptr ||
                column_indices == nullptr)
            {
                continue;
            }

            void* dst = column_at(column_indices[i]);

            if (dst == nullptr)
            {
                continue;
            }

            std::memcpy(static_cast<std::byte*>(dst) + static_cast<std::size_t>(local) * size,
                        src_columns[i],
                        static_cast<std::size_t>(n) * size);
        }

        count_ += n;
        return local;
    }

    void Chunk::discard_suffix(std::uint32_t n)
    {
        if (n > count_)
        {
            n = count_;
        }

        if (n == 0)
        {
            return;
        }

        const std::uint32_t begin = count_ - n;

        if (marks_live())
        {
            clear_mark_span(begin, count_);
        }

        count_ -= n;

        if (count_ == 0 && marks_live())
        {
            clear_marks();
        }
    }

    void Chunk::clear_mark_span(std::uint32_t begin, std::uint32_t end)
    {
        if (marks_ == nullptr || begin >= end)
        {
            return;
        }

        const std::uint32_t columns = static_cast<std::uint32_t>(columns_.size());

        for (std::uint32_t column = 0; column < columns; ++column)
        {
            if (marks_->changed_live[column] != 0)
            {
                clear_bit_span(column_bits(EColumnMark::Changed, column), begin, end);
            }

            if (marks_->added_live[column] != 0)
            {
                clear_bit_span(column_bits(EColumnMark::Added, column), begin, end);
            }
        }
    }

    void Chunk::copy_mark_range(std::uint32_t src_column,
                                std::uint32_t src_local,
                                std::uint32_t count,
                                Chunk& dst,
                                std::uint32_t dst_column,
                                std::uint32_t dst_local,
                                EColumnMark mark) const
    {
        if (marks_ == nullptr || count == 0 || src_column >= columns_.size() ||
            dst_column >= dst.columns_.size() || !column_live(mark, src_column))
        {
            return;
        }

        dst.allocate_marks();

        copy_bit_span(column_bits(mark, src_column),
                      src_local,
                      dst.column_bits(mark, dst_column),
                      dst_local,
                      count);
        dst.live_flags(mark)[dst_column] = 1;

        if (mark == EColumnMark::Changed && dst.marks_ != nullptr &&
            dst_column < dst.marks_->changed_filled.size())
        {
            dst.marks_->changed_filled[dst_column] = 0;
        }
    }

    void Chunk::clear_mark_row(std::uint32_t local)
    {
        for (std::uint32_t column = 0; column < static_cast<std::uint32_t>(columns_.size());
             ++column)
        {
            if (column_live(EColumnMark::Changed, column))
            {
                set_mark(column, local, EColumnMark::Changed, false);
            }

            if (column_live(EColumnMark::Added, column))
            {
                set_mark(column, local, EColumnMark::Added, false);
            }
        }
    }

    void Chunk::clear_marks()
    {
        if (marks_ == nullptr)
        {
            return;
        }

        if (!marks_->changed_bits.empty())
        {
            std::memset(marks_->changed_bits.data(), 0, marks_->changed_bits.size());
        }

        if (!marks_->added_bits.empty())
        {
            std::memset(marks_->added_bits.data(), 0, marks_->added_bits.size());
        }

        std::fill(marks_->changed_live.begin(),
                  marks_->changed_live.end(),
                  static_cast<std::uint8_t>(0));
        std::fill(marks_->added_live.begin(),
                  marks_->added_live.end(),
                  static_cast<std::uint8_t>(0));
        std::fill(marks_->changed_filled.begin(), marks_->changed_filled.end(), 0u);
    }
} // namespace ecs::detail
