#include "pending_map.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

// Layout of the table vector: element 0 is a header (first.index = live pairs, first.generation =
// slots per region), then `cap` forward slots keyed by pending id, then `cap` reverse slots keyed
// by real entity. Both regions are linear-probing multimaps; index 0 marks an empty slot, which
// no pending id or live real entity uses.
//
// Erase shifts later cluster members back instead of leaving tombstones. That keeps pairs with
// the same key in insertion order along their probe sequence, so the first forward match is the
// oldest mapping, as with main's linear scan, and forgetting it reveals the next one.
namespace
{
    using ecs::Entity;
    using Pair = std::pair<Entity, Entity>;
    using Table = std::vector<Pair>;

    constexpr std::size_t kMinCap = 16;

    // `Slot` is Pair, or const Pair for lookups on a const table.
    template <typename Slot>
    class Region
    {
    public:
        Region(Slot* slots, std::size_t cap)
            : slots_(slots),
              mask_(cap - 1)
        {
        }

        void insert(const Pair& item)
        {
            std::size_t i = home(item.first);

            while (slots_[i].first.index != 0)
            {
                i = (i + 1) & mask_;
            }

            slots_[i] = item;
        }

        [[nodiscard]] const Pair* find(Entity key) const
        {
            for (std::size_t i = home(key); slots_[i].first.index != 0; i = (i + 1) & mask_)
            {
                if (slots_[i].first == key)
                {
                    return &slots_[i];
                }
            }

            return nullptr;
        }

        // Removes the first slot equal to `item`.
        void erase(const Pair& item)
        {
            std::size_t hole = home(item.first);

            while (slots_[hole] != item)
            {
                hole = (hole + 1) & mask_;
            }

            for (std::size_t j = (hole + 1) & mask_; slots_[j].first.index != 0;
                 j = (j + 1) & mask_)
            {
                // Move j back when the hole lies between j's home and j.
                if (((j - home(slots_[j].first)) & mask_) >= ((j - hole) & mask_))
                {
                    slots_[hole] = slots_[j];
                    hole = j;
                }
            }

            slots_[hole] = Pair{};
        }

    private:
        [[nodiscard]] std::size_t home(Entity key) const
        {
            std::uint64_t x = (static_cast<std::uint64_t>(key.index) << 32) | key.generation;
            x ^= x >> 33;
            x *= 0xFF51AFD7ED558CCDull;
            x ^= x >> 33;
            return static_cast<std::size_t>(x) & mask_;
        }

        Slot* slots_;
        std::size_t mask_;
    };

    [[nodiscard]] std::size_t live_of(const Table& table)
    {
        return table.empty() ? 0 : table[0].first.index;
    }

    [[nodiscard]] std::size_t cap_of(const Table& table)
    {
        return table.empty() ? 0 : table[0].first.generation;
    }

    [[nodiscard]] Region<Pair> forward(Table& table)
    {
        return {table.data() + 1, cap_of(table)};
    }

    [[nodiscard]] Region<Pair> reverse(Table& table)
    {
        return {table.data() + 1 + cap_of(table), cap_of(table)};
    }

    void set_live(Table& table, std::size_t live)
    {
        table[0].first.index = static_cast<ecs::EntityIndex>(live);
    }

    // Copies every pair into a table of `cap` slots per region (a power of two, at least twice
    // the live count). The forward walk starts after an empty slot so no cluster is split across
    // the wrap, which keeps same-key pairs in their original order.
    void rebuild(Table& table, std::size_t cap)
    {
        Table next(1 + 2 * cap);
        next[0].first.generation = static_cast<ecs::EntityGeneration>(cap);
        set_live(next, live_of(table));
        Region<Pair> next_forward = forward(next);
        Region<Pair> next_reverse = reverse(next);
        const std::size_t old_cap = cap_of(table);
        const Pair* old = table.empty() ? nullptr : table.data() + 1;
        std::size_t start = 0;

        while (start < old_cap && old[start].first.index != 0)
        {
            ++start;
        }

        for (std::size_t n = 1; n <= old_cap; ++n)
        {
            const Pair& item = old[(start + n) & (old_cap - 1)];

            if (item.first.index != 0)
            {
                next_forward.insert(item);
                next_reverse.insert({item.second, item.first});
            }
        }

        table.swap(next);
    }

    // The smallest region size that holds `live` pairs at half load.
    [[nodiscard]] std::size_t fit(std::size_t live)
    {
        std::size_t cap = kMinCap;

        while (cap < live * 2)
        {
            cap *= 2;
        }

        return cap;
    }
} // namespace

namespace ecs::detail
{
    void pending_note(std::vector<std::pair<Entity, Entity>>& table, Entity pending, Entity real)
    {
        if (pending.index == 0 || real.index == 0)
        {
            return;
        }

        const std::size_t live = live_of(table) + 1;

        if (live * 2 > cap_of(table))
        {
            rebuild(table, fit(live));
        }

        forward(table).insert({pending, real});
        reverse(table).insert({real, pending});
        set_live(table, live);
    }

    void pending_forget(std::vector<std::pair<Entity, Entity>>& table, Entity real)
    {
        if (table.empty() || real.index == 0)
        {
            return;
        }

        Region<Pair> by_pending = forward(table);
        Region<Pair> by_real = reverse(table);
        std::size_t live = live_of(table);

        while (const Pair* found = by_real.find(real))
        {
            const Pair item = *found;
            by_real.erase(item);
            by_pending.erase({item.second, item.first});
            --live;
        }

        set_live(table, live);

        // Shrink below an eighth full so a long-running world gives memory back. Growing at half
        // and shrinking at an eighth keeps a rebuild at least cap / 4 notes or forgets apart.
        if (cap_of(table) > kMinCap && live * 8 < cap_of(table))
        {
            rebuild(table, fit(live));
        }
    }

    Entity pending_resolve(const std::vector<std::pair<Entity, Entity>>& table, Entity entity)
    {
        if (table.empty())
        {
            return entity;
        }

        const Region<const Pair> by_pending{table.data() + 1, cap_of(table)};
        const Pair* found = by_pending.find(entity);
        return found != nullptr ? found->second : entity;
    }
} // namespace ecs::detail
