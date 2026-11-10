#pragma once

#include <ecs/ComponentTypeId.hpp>
#include <ecs/Entity.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

namespace ecs::detail
{
    struct EmptyPresence
    {
    };

    [[nodiscard]] inline const EmptyPresence* empty_component_sentinel()
    {
        static const EmptyPresence value{};
        return &value;
    }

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
        [[nodiscard]] Entity* entities();
        [[nodiscard]] const Entity* entities() const;
        [[nodiscard]] void* column(ComponentTypeId type);
        [[nodiscard]] const void* column(ComponentTypeId type) const;
        [[nodiscard]] void* column_at(std::size_t index);
        [[nodiscard]] const void* column_at(std::size_t index) const;
        [[nodiscard]] std::uint32_t column_size(std::size_t index) const;
        [[nodiscard]] std::size_t column_count() const;

        // Copies `n` entities and the mapped columns onto the tail. Returns the local index
        // of the first appended row. `n` must fit in the free tail.
        std::uint32_t append_mapped(const Entity* src_entities,
                                    std::uint32_t n,
                                    const std::uint32_t* column_indices,
                                    const void* const* src_columns,
                                    const std::uint32_t* sizes,
                                    std::size_t map_count);
        // Writes the same value into every new row of each sized column. `values` is
        // indexed by column. A null value or a zero-size column is left untouched.
        std::uint32_t append_repeated(const Entity* src_entities,
                                      std::uint32_t n,
                                      const void* const* values);
        void discard_suffix(std::uint32_t n);

        // One bit per row, per column, beside chunk_bytes. Bits at index >= count_ stay 0,
        // so a swap-remove cannot leave the removed row's mark on the row that replaces it.
        // Storage is not a Chunk member: untracked chunks stay the same size as a chunk
        // that has no mark state.
        struct MarkStorage
        {
            std::vector<std::uint8_t> changed_bits;
            std::vector<std::uint8_t> added_bits;
            std::vector<std::uint8_t> changed_live;
            std::vector<std::uint8_t> added_live;
            std::vector<std::uint32_t> changed_set;
            std::vector<std::uint32_t> added_set;
            std::vector<std::uint32_t> changed_filled;
            std::uint32_t flag_bytes = 0;
        };

        [[nodiscard]] static std::unique_ptr<MarkStorage> make_mark_storage(std::size_t columns,
                                                                            std::uint32_t capacity)
        {
            if (columns == 0 || capacity == 0)
            {
                return nullptr;
            }

            auto storage = std::make_unique<MarkStorage>();
            storage->flag_bytes = (capacity + 7u) / 8u;
            const std::size_t mark_bytes = static_cast<std::size_t>(storage->flag_bytes) * columns;
            storage->changed_bits.assign(mark_bytes, 0);
            storage->added_bits.assign(mark_bytes, 0);
            storage->changed_live.assign(columns, 0);
            storage->added_live.assign(columns, 0);
            storage->changed_set.assign(columns, 0);
            storage->added_set.assign(columns, 0);
            storage->changed_filled.assign(columns, 0);
            return storage;
        }
        [[nodiscard]] static bool mark_storage_live(const MarkStorage& storage)
        {
            for (std::uint8_t flag : storage.changed_live)
            {
                if (flag != 0)
                {
                    return true;
                }
            }

            for (std::uint8_t flag : storage.added_live)
            {
                if (flag != 0)
                {
                    return true;
                }
            }

            return false;
        }
        void erase_swap_marks(std::uint32_t row, MarkStorage& storage);
        void discard_suffix_marks(std::uint32_t n, MarkStorage& storage);
        void set_mark(std::uint32_t column,
                      std::uint32_t local,
                      EColumnMark mark,
                      bool value,
                      MarkStorage& storage)
        {
            if (column >= columns_.size() || local >= capacity_)
            {
                return;
            }

            std::uint8_t* bits = column_bits(storage, mark, column);
            const bool was = read_bit(bits, local);

            if (!value && mark == EColumnMark::Changed && column < storage.changed_filled.size())
            {
                storage.changed_filled[column] = 0;
            }

            if (was == value)
            {
                return;
            }

            write_bit(bits, local, value);

            if (was)
            {
                adjust_set_count(storage, mark, column, 1u, 0u);
            }
            else
            {
                adjust_set_count(storage, mark, column, 0u, 1u);
            }
        }
        [[nodiscard]] bool test_mark(std::uint32_t column,
                                     std::uint32_t local,
                                     EColumnMark mark,
                                     const MarkStorage* storage) const
        {
            if (storage == nullptr || local >= count_ || column >= columns_.size() ||
                !column_live(*storage, mark, column))
            {
                return false;
            }

            return read_bit(column_bits(*storage, mark, column), local);
        }
        void fill_mark(std::uint32_t column,
                       std::uint32_t begin,
                       std::uint32_t count,
                       EColumnMark mark,
                       MarkStorage& storage)
        {
            if (column >= columns_.size() || count == 0)
            {
                return;
            }

            const std::uint32_t end = begin + count;

            if (mark == EColumnMark::Changed && begin == 0 && end >= count_ &&
                column < storage.changed_filled.size() && storage.changed_filled[column] >= count_)
            {
                return;
            }

            std::uint8_t* bits = column_bits(storage, mark, column);
            const std::uint32_t already = count_set_bits(bits, begin, end);
            std::uint32_t index = begin;

            while (index < end && (index & 7u) != 0u)
            {
                write_bit(bits, index, true);
                ++index;
            }

            while (index + 8u <= end)
            {
                bits[index >> 3u] = static_cast<std::uint8_t>(0xff);
                index += 8u;
            }

            while (index < end)
            {
                write_bit(bits, index, true);
                ++index;
            }

            adjust_set_count(storage, mark, column, already, end - begin);

            if (mark == EColumnMark::Changed && column < storage.changed_filled.size())
            {
                storage.changed_filled[column] = (begin == 0 && end >= count_) ? count_ : 0u;
            }
        }
        void copy_mark_range(std::uint32_t src_column,
                             std::uint32_t src_local,
                             std::uint32_t count,
                             const MarkStorage& src_storage,
                             Chunk& dst,
                             std::uint32_t dst_column,
                             std::uint32_t dst_local,
                             MarkStorage& dst_storage,
                             EColumnMark mark) const;
        void move_mark_row(std::uint32_t from, std::uint32_t to, MarkStorage& storage)
        {
            if (from == to)
            {
                return;
            }

            const std::uint32_t columns = static_cast<std::uint32_t>(columns_.size());

            for (std::uint32_t column = 0; column < columns; ++column)
            {
                if (storage.changed_live[column] != 0)
                {
                    std::uint8_t* bits = storage.changed_bits.data() +
                                         static_cast<std::size_t>(column) * storage.flag_bytes;
                    const bool overwritten = read_bit(bits, to);
                    relocate_bit(bits, from, to);

                    if (overwritten)
                    {
                        adjust_set_count(storage, EColumnMark::Changed, column, 1u, 0u);
                    }

                    storage.changed_filled[column] = 0;
                }

                if (storage.added_live[column] != 0)
                {
                    std::uint8_t* bits = storage.added_bits.data() +
                                         static_cast<std::size_t>(column) * storage.flag_bytes;
                    const bool overwritten = read_bit(bits, to);
                    relocate_bit(bits, from, to);

                    if (overwritten)
                    {
                        adjust_set_count(storage, EColumnMark::Added, column, 1u, 0u);
                    }
                }
            }
        }
        void copy_live_bits(std::uint32_t src_column,
                            std::uint32_t src_local,
                            MarkStorage& src_storage,
                            Chunk& dst,
                            std::uint32_t dst_column,
                            std::uint32_t dst_local,
                            MarkStorage& dst_storage) const
        {
            if (src_column >= columns_.size() || dst_column >= dst.columns_.size())
            {
                return;
            }

            if (column_live(src_storage, EColumnMark::Changed, src_column) &&
                read_bit(column_bits(src_storage, EColumnMark::Changed, src_column), src_local))
            {
                dst.set_mark(dst_column, dst_local, EColumnMark::Changed, true, dst_storage);
            }

            if (column_live(src_storage, EColumnMark::Added, src_column) &&
                read_bit(column_bits(src_storage, EColumnMark::Added, src_column), src_local))
            {
                dst.set_mark(dst_column, dst_local, EColumnMark::Added, true, dst_storage);
            }
        }
        void clear_mark_row(std::uint32_t local, MarkStorage& storage);
        void clear_marks(MarkStorage& storage);
        [[nodiscard]] static bool column_live(const MarkStorage& storage,
                                              EColumnMark mark,
                                              std::uint32_t column)
        {
            const std::vector<std::uint8_t>& live = live_flags(storage, mark);
            return column < live.size() && live[column] != 0;
        }
        [[nodiscard]] bool shares_live_type(ComponentTypeId type, const MarkStorage& storage) const
        {
            for (std::uint32_t column = 0; column < types_.size(); ++column)
            {
                if (types_[column] == type && (column_live(storage, EColumnMark::Changed, column) ||
                                               column_live(storage, EColumnMark::Added, column)))
                {
                    return true;
                }
            }

            return false;
        }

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
        [[nodiscard]] static std::vector<std::uint8_t>& live_flags(MarkStorage& storage,
                                                                   EColumnMark mark)
        {
            return mark == EColumnMark::Added ? storage.added_live : storage.changed_live;
        }
        [[nodiscard]] static std::vector<std::uint32_t>& set_counts(MarkStorage& storage,
                                                                    EColumnMark mark)
        {
            return mark == EColumnMark::Added ? storage.added_set : storage.changed_set;
        }
        static void adjust_set_count(MarkStorage& storage,
                                     EColumnMark mark,
                                     std::uint32_t column,
                                     std::uint32_t removed,
                                     std::uint32_t added)
        {
            std::uint32_t& slot = set_counts(storage, mark)[column];
            slot -= removed;
            slot += added;
            live_flags(storage, mark)[column] =
                slot == 0 ? static_cast<std::uint8_t>(0) : static_cast<std::uint8_t>(1);
        }
        [[nodiscard]] static std::uint32_t count_set_bits(const std::uint8_t* bits,
                                                          std::uint32_t begin,
                                                          std::uint32_t end)
        {
            std::uint32_t total = 0;
            std::uint32_t index = begin;

            while (index < end && (index & 7u) != 0u)
            {
                total += read_bit(bits, index) ? 1u : 0u;
                ++index;
            }

            while (index + 8u <= end)
            {
                total += static_cast<std::uint32_t>(std::popcount(bits[index >> 3u]));
                index += 8u;
            }

            while (index < end)
            {
                total += read_bit(bits, index) ? 1u : 0u;
                ++index;
            }

            return total;
        }
        [[nodiscard]] static const std::vector<std::uint8_t>& live_flags(const MarkStorage& storage,
                                                                         EColumnMark mark)
        {
            return mark == EColumnMark::Added ? storage.added_live : storage.changed_live;
        }
        [[nodiscard]] static std::uint8_t* column_bits(MarkStorage& storage,
                                                       EColumnMark mark,
                                                       std::uint32_t column)
        {
            std::vector<std::uint8_t>& store =
                mark == EColumnMark::Added ? storage.added_bits : storage.changed_bits;
            return store.data() + static_cast<std::size_t>(column) * storage.flag_bytes;
        }
        [[nodiscard]] static const std::uint8_t* column_bits(const MarkStorage& storage,
                                                             EColumnMark mark,
                                                             std::uint32_t column)
        {
            const std::vector<std::uint8_t>& store =
                mark == EColumnMark::Added ? storage.added_bits : storage.changed_bits;
            return store.data() + static_cast<std::size_t>(column) * storage.flag_bytes;
        }
        [[nodiscard]] static bool read_bit(const std::uint8_t* bits, std::uint32_t local)
        {
            const std::uint8_t mask = static_cast<std::uint8_t>(1u << (local & 7u));
            return (bits[local >> 3u] & mask) != 0;
        }
        static void write_bit(std::uint8_t* bits, std::uint32_t local, bool value)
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
        static void relocate_bit(std::uint8_t* bits, std::uint32_t from, std::uint32_t to)
        {
            const bool on = read_bit(bits, from);
            write_bit(bits, to, on);

            if (from != to)
            {
                write_bit(bits, from, false);
            }
        }
        void clear_mark_span(std::uint32_t begin, std::uint32_t end, MarkStorage& storage);
    };
} // namespace ecs::detail
