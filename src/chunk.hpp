#pragma once

#include <ecs/ComponentTypeId.hpp>
#include <ecs/Entity.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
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
        void discard_suffix(std::uint32_t n);

        // Marks sit beside chunk_bytes. A leading run of set rows is a prefix count so a full
        // column does not write one byte per entity. Rows past that prefix use one byte each.
        // Bytes at index >= count_ are not read.
        void set_mark(std::uint32_t column, std::uint32_t local, EColumnMark mark, bool value)
        {
            if (column >= columns_.size() || capacity_ == 0 || local >= capacity_)
            {
                return;
            }

            std::uint32_t& prefix = prefixes(mark)[column];
            std::uint8_t& live = live_flags(mark)[column];
            std::uint8_t& sparse = sparse_flags(mark)[column];
            const bool added0 = mark == EColumnMark::Added && column == 0;

            if (added0)
            {
                prefix = added_prefix0_;
            }

            struct CommitPrefix0
            {
                Chunk* self = nullptr;
                std::uint32_t* slot = nullptr;
                bool added = false;

                ~CommitPrefix0()
                {
                    if (added)
                    {
                        self->added_prefix0_ = *slot;
                    }
                }
            } commit{this, &prefix, added0};

            if (value)
            {
                if (local < prefix)
                {
                    return;
                }

                if (local == prefix)
                {
                    ++prefix;
                    live = 1;
                    return;
                }

                column_bytes(mark, column)[local] = 1;
                live = 1;
                sparse = 1;
                return;
            }

            if (local + 1u == prefix)
            {
                --prefix;

                if (prefix == 0 && sparse == 0)
                {
                    live = 0;
                }

                return;
            }

            if (local < prefix)
            {
                std::memset(column_bytes(mark, column), 1, prefix);
                prefix = 0;
                sparse = 1;
            }

            column_bytes(mark, column)[local] = 0;
            live = (prefix != 0 || sparse != 0) ? static_cast<std::uint8_t>(1) : 0;
        }
        [[nodiscard]] bool test_mark(std::uint32_t column,
                                     std::uint32_t local,
                                     EColumnMark mark) const
        {
            if (local >= count_ || column >= columns_.size())
            {
                return false;
            }

            const std::uint32_t prefix =
                mark == EColumnMark::Added && column == 0 ? added_prefix0_ : prefixes(mark)[column];

            if (local < prefix)
            {
                return true;
            }

            if (sparse_flags(mark)[column] == 0 || capacity_ == 0)
            {
                return false;
            }

            return column_bytes(mark, column)[local] != 0;
        }
        void fill_mark(std::uint32_t column,
                       std::uint32_t begin,
                       std::uint32_t count,
                       EColumnMark mark);
        void copy_mark_range(std::uint32_t src_column,
                             std::uint32_t src_local,
                             std::uint32_t count,
                             Chunk& dst,
                             std::uint32_t dst_column,
                             std::uint32_t dst_local,
                             EColumnMark mark) const;
        void move_mark_row(std::uint32_t from, std::uint32_t to)
        {
            if (from == to)
            {
                return;
            }

            const std::uint32_t columns = static_cast<std::uint32_t>(columns_.size());

            for (std::uint32_t column = 0; column < columns; ++column)
            {
                move_one_mark(EColumnMark::Changed, column, from, to);
                move_one_mark(EColumnMark::Added, column, from, to);
            }
        }
        // Full-column prefixes need no per-row traffic. Sparse columns copy the one byte.
        [[nodiscard]] bool sparse_marks() const
        {
            const std::uint32_t columns = static_cast<std::uint32_t>(columns_.size());

            for (std::uint32_t column = 0; column < columns; ++column)
            {
                if (mark_is_sparse(EColumnMark::Changed, column) ||
                    mark_is_sparse(EColumnMark::Added, column))
                {
                    return true;
                }
            }

            return false;
        }
        void scrub_sparse_byte(std::uint32_t local)
        {
            const std::uint32_t columns = static_cast<std::uint32_t>(columns_.size());

            for (std::uint32_t column = 0; column < columns; ++column)
            {
                if (changed_sparse_[column] != 0)
                {
                    changed_bytes_[static_cast<std::size_t>(column) * capacity_ + local] = 0;
                }

                if (added_sparse_[column] != 0)
                {
                    added_bytes_[static_cast<std::size_t>(column) * capacity_ + local] = 0;
                }
            }
        }
        void trim_prefixes()
        {
            if (!added_prefix_.empty())
            {
                added_prefix_[0] = added_prefix0_;
            }

            const std::uint32_t columns = static_cast<std::uint32_t>(columns_.size());

            for (std::uint32_t column = 0; column < columns; ++column)
            {
                if (changed_prefix_[column] > count_)
                {
                    changed_prefix_[column] = count_;
                }

                if (added_prefix_[column] > count_)
                {
                    added_prefix_[column] = count_;
                }
            }

            if (!added_prefix_.empty())
            {
                added_prefix0_ = added_prefix_[0];
            }
        }
        // Size-1 and size-2 moves with only a dense Added prefix skip the general column loop.
        [[nodiscard]] bool copy_dense_added(std::uint32_t src_local,
                                            Chunk& dst,
                                            std::uint32_t dst_local,
                                            ComponentTypeId src0,
                                            std::uint32_t src_count,
                                            ComponentTypeId dst0,
                                            std::uint32_t dst_count) const
        {
            if (any_changed() || any_sparse() || src_count == 0 || dst_count == 0 ||
                src_count > 2 || dst_count > 2 || src0 != dst0)
            {
                return false;
            }

            if (src_count == 2 && dst_count == 2)
            {
                return false;
            }

            return try_extend_added0(0, src_local, dst, 0, dst_local);
        }
#if defined(_MSC_VER)
        __forceinline
#else
        [[gnu::always_inline]]
#endif
            bool
            try_extend_added0(std::uint32_t src_column,
                              std::uint32_t src_local,
                              Chunk& dst,
                              std::uint32_t dst_column,
                              std::uint32_t dst_local) const
        {
            if (src_column != 0 || dst_column != 0)
            {
                return false;
            }

            if (src_local < added_prefix0_)
            {
                const std::uint32_t dst_prefix = dst.added_prefix0_;

                if (dst_local != dst_prefix)
                {
                    return dst_local < dst_prefix;
                }

                if (dst_prefix == 0)
                {
                    dst.added_live_[0] = 1;
                }

                dst.added_prefix0_ = dst_prefix + 1u;
            }

            return true;
        }
        void copy_live_bits(std::uint32_t src_column,
                            std::uint32_t src_local,
                            Chunk& dst,
                            std::uint32_t dst_column,
                            std::uint32_t dst_local) const
        {
            if (src_column == 0 && dst_column == 0 && !any_changed() && !any_sparse())
            {
                if (src_local < added_prefix0_)
                {
                    const std::uint32_t dst_prefix = dst.added_prefix0_;

                    if (dst_local == dst_prefix)
                    {
                        if (dst_prefix == 0 && !dst.added_live_.empty())
                        {
                            dst.added_live_[0] = 1;
                        }

                        dst.added_prefix0_ = dst_prefix + 1u;
                    }
                    else if (dst_local > dst_prefix)
                    {
                        dst.set_mark(0, dst_local, EColumnMark::Added, true);
                    }
                }

                return;
            }

            if (src_column >= columns_.size() || dst_column >= dst.columns_.size())
            {
                return;
            }

            if (src_local < added_prefix_[src_column])
            {
                dst.extend_added(dst_column, dst_local);
            }
            else if (added_sparse_[src_column] != 0 &&
                     added_bytes_[static_cast<std::size_t>(src_column) * capacity_ + src_local] !=
                         0)
            {
                dst.set_mark(dst_column, dst_local, EColumnMark::Added, true);
            }

            if (src_local < changed_prefix_[src_column])
            {
                dst.extend_changed(dst_column, dst_local);
            }
            else if (changed_sparse_[src_column] != 0 &&
                     changed_bytes_[static_cast<std::size_t>(src_column) * capacity_ + src_local] !=
                         0)
            {
                dst.set_mark(dst_column, dst_local, EColumnMark::Changed, true);
            }
        }
        void extend_added(std::uint32_t column, std::uint32_t local)
        {
            if (column == 0)
            {
                if (local == added_prefix0_)
                {
                    if (added_prefix0_ == 0 && !added_live_.empty())
                    {
                        added_live_[0] = 1;
                    }

                    ++added_prefix0_;
                    added_prefix_[0] = added_prefix0_;
                    return;
                }

                if (local < added_prefix0_)
                {
                    return;
                }

                added_prefix_[0] = added_prefix0_;
                set_mark(0, local, EColumnMark::Added, true);
                return;
            }

            std::uint32_t& prefix = added_prefix_[column];

            if (local == prefix)
            {
                if (prefix == 0)
                {
                    added_live_[column] = 1;
                }

                ++prefix;
                return;
            }

            if (local < prefix)
            {
                return;
            }

            set_mark(column, local, EColumnMark::Added, true);
        }
        void extend_changed(std::uint32_t column, std::uint32_t local)
        {
            std::uint32_t& prefix = changed_prefix_[column];

            if (local == prefix)
            {
                changed_live_[column] = 1;
                ++prefix;
                return;
            }

            if (local < prefix)
            {
                return;
            }

            set_mark(column, local, EColumnMark::Changed, true);
        }
        void mark_ones(EColumnMark mark,
                       std::uint32_t column,
                       std::uint32_t local,
                       std::uint32_t count)
        {
            if (count == 0 || column >= columns_.size() || capacity_ == 0)
            {
                return;
            }

            if (mark == EColumnMark::Added && column == 0 && !added_prefix_.empty())
            {
                added_prefix_[0] = added_prefix0_;
            }

            std::uint32_t& prefix = prefixes(mark)[column];
            const std::uint32_t end = local + count;

            if (local <= prefix)
            {
                if (end > prefix)
                {
                    prefix = end;
                }

                live_flags(mark)[column] = 1;

                if (mark == EColumnMark::Added && column == 0)
                {
                    added_prefix0_ = prefix;
                }

                return;
            }

            std::memset(column_bytes(mark, column) + local, 1, count);
            live_flags(mark)[column] = 1;
            sparse_flags(mark)[column] = 1;

            if (mark == EColumnMark::Added && column == 0)
            {
                added_prefix0_ = prefix;
            }
        }
        // A full-column prefix is left above `count_` on erase. Insert pulls it back so the
        // new row is unmarked until set_mark extends it.
        void clamp_prefixes()
        {
            if (!added_prefix_.empty())
            {
                added_prefix_[0] = added_prefix0_;
            }

            const std::uint32_t columns = static_cast<std::uint32_t>(changed_prefix_.size());

            for (std::uint32_t column = 0; column < columns; ++column)
            {
                if (changed_prefix_[column] > count_)
                {
                    changed_prefix_[column] = count_;
                }

                if (added_prefix_[column] > count_)
                {
                    added_prefix_[column] = count_;
                }
            }

            if (!added_prefix_.empty())
            {
                added_prefix0_ = added_prefix_[0];
            }
        }
        void clear_mark_row(std::uint32_t local);
        void clear_marks();
        [[nodiscard]] bool marks_live() const
        {
            if (added_prefix0_ != 0 || any_changed() || any_sparse())
            {
                return true;
            }

            for (std::uint32_t prefix : added_prefix_)
            {
                if (prefix != 0)
                {
                    return true;
                }
            }

            for (std::uint8_t flag : added_live_)
            {
                if (flag != 0)
                {
                    return true;
                }
            }

            return false;
        }
        [[nodiscard]] bool column_live(EColumnMark mark, std::uint32_t column) const
        {
            if (mark == EColumnMark::Added && column == 0 && added_prefix0_ != 0)
            {
                return true;
            }

            const std::vector<std::uint8_t>& live =
                mark == EColumnMark::Added ? added_live_ : changed_live_;
            const std::vector<std::uint32_t>& prefix =
                mark == EColumnMark::Added ? added_prefix_ : changed_prefix_;
            const std::vector<std::uint8_t>& sparse =
                mark == EColumnMark::Added ? added_sparse_ : changed_sparse_;

            if (column >= live.size())
            {
                return false;
            }

            return live[column] != 0 || prefix[column] != 0 || sparse[column] != 0;
        }

        [[nodiscard]] bool shares_live_type(ComponentTypeId type) const
        {
            for (std::uint32_t column = 0; column < types_.size(); ++column)
            {
                if (types_[column] == type && (column_live(EColumnMark::Changed, column) ||
                                               column_live(EColumnMark::Added, column)))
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
        std::vector<std::uint8_t> changed_bytes_;
        std::vector<std::uint8_t> added_bytes_;
        std::vector<std::uint8_t> changed_live_;
        std::vector<std::uint8_t> added_live_;
        std::vector<std::uint32_t> changed_prefix_;
        std::vector<std::uint32_t> added_prefix_;
        std::vector<std::uint8_t> changed_sparse_;
        std::vector<std::uint8_t> added_sparse_;
        std::uint32_t added_prefix0_ = 0;

        [[nodiscard]] bool any_changed() const
        {
            const std::size_t columns = changed_live_.size();

            for (std::size_t column = 0; column < columns; ++column)
            {
                if (changed_live_[column] != 0 || changed_prefix_[column] != 0 ||
                    changed_sparse_[column] != 0)
                {
                    return true;
                }
            }

            return false;
        }
        [[nodiscard]] bool any_sparse() const
        {
            for (std::uint8_t flag : changed_sparse_)
            {
                if (flag != 0)
                {
                    return true;
                }
            }

            for (std::uint8_t flag : added_sparse_)
            {
                if (flag != 0)
                {
                    return true;
                }
            }

            return false;
        }

        [[nodiscard]] std::vector<std::uint8_t>& live_flags(EColumnMark mark)
        {
            return mark == EColumnMark::Added ? added_live_ : changed_live_;
        }
        [[nodiscard]] const std::vector<std::uint8_t>& live_flags(EColumnMark mark) const
        {
            return mark == EColumnMark::Added ? added_live_ : changed_live_;
        }
        [[nodiscard]] std::vector<std::uint32_t>& prefixes(EColumnMark mark)
        {
            return mark == EColumnMark::Added ? added_prefix_ : changed_prefix_;
        }
        [[nodiscard]] const std::vector<std::uint32_t>& prefixes(EColumnMark mark) const
        {
            return mark == EColumnMark::Added ? added_prefix_ : changed_prefix_;
        }
        [[nodiscard]] std::vector<std::uint8_t>& sparse_flags(EColumnMark mark)
        {
            return mark == EColumnMark::Added ? added_sparse_ : changed_sparse_;
        }
        [[nodiscard]] const std::vector<std::uint8_t>& sparse_flags(EColumnMark mark) const
        {
            return mark == EColumnMark::Added ? added_sparse_ : changed_sparse_;
        }
        [[nodiscard]] std::uint8_t* column_bytes(EColumnMark mark, std::uint32_t column)
        {
            std::vector<std::uint8_t>& store =
                mark == EColumnMark::Added ? added_bytes_ : changed_bytes_;
            return store.data() + static_cast<std::size_t>(column) * capacity_;
        }
        [[nodiscard]] const std::uint8_t* column_bytes(EColumnMark mark, std::uint32_t column) const
        {
            const std::vector<std::uint8_t>& store =
                mark == EColumnMark::Added ? added_bytes_ : changed_bytes_;
            return store.data() + static_cast<std::size_t>(column) * capacity_;
        }
        [[nodiscard]] bool mark_is_sparse(EColumnMark mark, std::uint32_t column) const
        {
            const std::uint32_t prefix = prefixes(mark)[column];

            if (prefix == count_)
            {
                return false;
            }

            return prefix != 0 || sparse_flags(mark)[column] != 0;
        }
        [[nodiscard]] bool mark_on(EColumnMark mark,
                                   std::uint32_t column,
                                   std::uint32_t local) const
        {
            const std::uint32_t prefix =
                mark == EColumnMark::Added && column == 0 ? added_prefix0_ : prefixes(mark)[column];

            if (local < prefix)
            {
                return true;
            }

            if (sparse_flags(mark)[column] == 0 || capacity_ == 0)
            {
                return false;
            }

            return column_bytes(mark, column)[local] != 0;
        }
        void move_one_mark(EColumnMark mark,
                           std::uint32_t column,
                           std::uint32_t from,
                           std::uint32_t to)
        {
            const std::uint32_t prefix = prefixes(mark)[column];
            const bool sparse = sparse_flags(mark)[column] != 0;

            if (prefix == 0 && !sparse)
            {
                return;
            }

            const bool on = mark_on(mark, column, from);

            if (sparse && from >= prefix)
            {
                column_bytes(mark, column)[from] = 0;
            }

            if (!on)
            {
                if (to < prefixes(mark)[column])
                {
                    set_mark(column, to, mark, false);
                }
                else if (sparse)
                {
                    column_bytes(mark, column)[to] = 0;
                }

                return;
            }

            set_mark(column, to, mark, true);
        }
        void clear_mark_span(std::uint32_t begin, std::uint32_t end);
    };
} // namespace ecs::detail
