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
            if (components[i].size == 0)
            {
                layout.column_offsets[i] = 0;
                continue;
            }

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
        std::uint32_t index = begin;

        while (index < end && (index & 7u) != 0u)
        {
            write_bit(bits, index, false);
            ++index;
        }

        while (index + 8u <= end)
        {
            bits[index >> 3u] = 0;
            index += 8u;
        }

        while (index < end)
        {
            write_bit(bits, index, false);
            ++index;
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
                 std::size_t component_count)
    {
        const ComponentInfo* comps = component_count == 0 ? nullptr : components;
        const std::uint32_t cap = find_capacity(chunk_bytes, comps, component_count);
        const BuiltLayout layout = make_layout(cap, comps, component_count);

        std::size_t alloc_align = kMinColumnAlign;

        for (std::size_t i = 0; i < component_count; ++i)
        {
            if (components[i].size == 0)
            {
                continue;
            }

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
            types_[i] = components[i].id;
            sizes_[i] = components[i].size;

            if (components[i].size == 0)
            {
                columns_[i] =
                    const_cast<void*>(static_cast<const void*>(empty_component_sentinel()));
            }
            else
            {
                columns_[i] = base + layout.column_offsets[i];
            }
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
        }

        --count_;
    }

    void Chunk::erase_swap_marks(std::uint32_t row, MarkStorage& storage)
    {
        if (!mark_storage_live(storage))
        {
            erase_swap(row);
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

            move_mark_row(last, row, storage);
        }
        else
        {
            clear_mark_row(row, storage);
        }

        --count_;

        if (count_ == 0)
        {
            clear_marks(storage);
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

    std::uint32_t Chunk::append_repeated(const Entity* src_entities,
                                         std::uint32_t n,
                                         const void* const* values)
    {
        const std::uint32_t local = count_;

        if (n == 0 || src_entities == nullptr)
        {
            return local;
        }

        std::memcpy(entities_ + local, src_entities, static_cast<std::size_t>(n) * sizeof(Entity));

        for (std::size_t column = 0; column < columns_.size(); ++column)
        {
            const std::uint32_t size = column < sizes_.size() ? sizes_[column] : 0;

            if (size == 0 || values == nullptr || values[column] == nullptr ||
                columns_[column] == nullptr)
            {
                continue;
            }

            auto* dst =
                static_cast<std::byte*>(columns_[column]) + static_cast<std::size_t>(local) * size;

            for (std::uint32_t row = 0; row < n; ++row)
            {
                std::memcpy(dst + static_cast<std::size_t>(row) * size, values[column], size);
            }
        }

        count_ += n;
        return local;
    }

    void Chunk::discard_suffix(std::uint32_t n)
    {
        if (n > count_)
        {
            count_ = 0;
            return;
        }

        count_ -= n;
    }

    void Chunk::discard_suffix_marks(std::uint32_t n, MarkStorage& storage)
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

        if (mark_storage_live(storage))
        {
            clear_mark_span(begin, count_, storage);
        }

        count_ -= n;

        if (count_ == 0)
        {
            clear_marks(storage);
        }
    }

    void Chunk::clear_mark_span(std::uint32_t begin, std::uint32_t end, MarkStorage& storage)
    {
        if (begin >= end)
        {
            return;
        }

        const std::uint32_t columns = static_cast<std::uint32_t>(columns_.size());

        for (std::uint32_t column = 0; column < columns; ++column)
        {
            if (storage.changed_live[column] != 0)
            {
                std::uint8_t* bits = column_bits(storage, EColumnMark::Changed, column);
                const std::uint32_t removed = count_set_bits(bits, begin, end);
                clear_bit_span(bits, begin, end);

                if (removed != 0)
                {
                    adjust_set_count(storage, EColumnMark::Changed, column, removed, 0u);
                }
            }

            if (storage.added_live[column] != 0)
            {
                std::uint8_t* bits = column_bits(storage, EColumnMark::Added, column);
                const std::uint32_t removed = count_set_bits(bits, begin, end);
                clear_bit_span(bits, begin, end);

                if (removed != 0)
                {
                    adjust_set_count(storage, EColumnMark::Added, column, removed, 0u);
                }
            }
        }
    }

    void Chunk::copy_mark_range(std::uint32_t src_column,
                                std::uint32_t src_local,
                                std::uint32_t count,
                                const MarkStorage& src_storage,
                                Chunk& dst,
                                std::uint32_t dst_column,
                                std::uint32_t dst_local,
                                MarkStorage& dst_storage,
                                EColumnMark mark) const
    {
        if (count == 0 || src_column >= columns_.size() || dst_column >= dst.columns_.size())
        {
            return;
        }

        if (!column_live(src_storage, mark, src_column))
        {
            return;
        }

        std::uint8_t* dst_bits = column_bits(dst_storage, mark, dst_column);
        const std::uint8_t* src_bits = column_bits(src_storage, mark, src_column);
        const std::uint32_t removed = count_set_bits(dst_bits, dst_local, dst_local + count);
        const std::uint32_t added = count_set_bits(src_bits, src_local, src_local + count);
        copy_bit_span(src_bits, src_local, dst_bits, dst_local, count);
        adjust_set_count(dst_storage, mark, dst_column, removed, added);

        if (mark == EColumnMark::Changed && dst_column < dst_storage.changed_filled.size())
        {
            dst_storage.changed_filled[dst_column] = 0;
        }
    }

    void Chunk::clear_mark_row(std::uint32_t local, MarkStorage& storage)
    {
        for (std::uint32_t column = 0; column < static_cast<std::uint32_t>(columns_.size());
             ++column)
        {
            if (column_live(storage, EColumnMark::Changed, column))
            {
                set_mark(column, local, EColumnMark::Changed, false, storage);
            }

            if (column_live(storage, EColumnMark::Added, column))
            {
                set_mark(column, local, EColumnMark::Added, false, storage);
            }
        }
    }

    void Chunk::clear_marks(MarkStorage& storage)
    {
        if (!storage.changed_bits.empty())
        {
            std::memset(storage.changed_bits.data(), 0, storage.changed_bits.size());
        }

        if (!storage.added_bits.empty())
        {
            std::memset(storage.added_bits.data(), 0, storage.added_bits.size());
        }

        std::fill(storage.changed_live.begin(),
                  storage.changed_live.end(),
                  static_cast<std::uint8_t>(0));
        std::fill(storage.added_live.begin(),
                  storage.added_live.end(),
                  static_cast<std::uint8_t>(0));
        std::fill(storage.changed_set.begin(), storage.changed_set.end(), 0u);
        std::fill(storage.added_set.begin(), storage.added_set.end(), 0u);
        std::fill(storage.changed_filled.begin(), storage.changed_filled.end(), 0u);
    }
} // namespace ecs::detail
