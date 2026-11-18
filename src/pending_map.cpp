#include "pending_map.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace
{
    constexpr std::uint32_t kMagic = 0xC3A5F017u;
    constexpr std::uint32_t kNil = 0xFFFFFFFFu;
    constexpr std::uint32_t kHeaderWords = 12;
    constexpr std::uint32_t kMaxCap = 0x40000000u;

    struct Header
    {
        std::uint32_t magic = 0;
        std::uint32_t fwd_mask = 0;
        std::uint32_t rev_mask = 0;
        std::uint32_t live = 0;
        std::uint32_t fwd_tombs = 0;
        std::uint32_t rev_tombs = 0;
        std::uint32_t entry_cap = 0;
        std::uint32_t entry_used = 0;
        std::uint32_t free_head = kNil;
    };

    struct Item
    {
        ecs::Entity pending{};
        ecs::Entity real{};
    };

    using Table = std::vector<std::pair<ecs::Entity, ecs::Entity>>;

    [[nodiscard]] std::uint32_t mix_key(std::uint32_t index, std::uint32_t generation)
    {
        std::uint32_t x = index * 0x9E3779B1u;
        x ^= generation + 0x9E3779B9u + (x << 6) + (x >> 2);
        x ^= x >> 16;
        x *= 0x7FEB352Du;
        x ^= x >> 15;
        x *= 0x846CA68Bu;
        x ^= x >> 16;
        return x;
    }

    [[nodiscard]] std::uint32_t cap_for(std::uint32_t live)
    {
        std::uint32_t cap = 8;

        while (static_cast<std::uint64_t>(cap) < static_cast<std::uint64_t>(live) * 2ull &&
               cap < kMaxCap)
        {
            cap *= 2u;
        }

        return cap;
    }

    [[nodiscard]] bool exceeds(std::uint32_t occupied, std::uint32_t cap)
    {
        return static_cast<std::uint64_t>(occupied) * 2ull > cap;
    }

    void load_words(const Table& table, std::size_t word, std::uint32_t* dst, std::size_t count)
    {
        const auto* bytes = reinterpret_cast<const unsigned char*>(table.data());
        std::memcpy(dst, bytes + word * 4u, count * 4u);
    }

    void store_words(Table& table, std::size_t word, const std::uint32_t* src, std::size_t count)
    {
        auto* bytes = reinterpret_cast<unsigned char*>(table.data());
        std::memcpy(bytes + word * 4u, src, count * 4u);
    }

    [[nodiscard]] Header load_header(const Table& table)
    {
        std::uint32_t raw[kHeaderWords] = {};
        load_words(table, 0, raw, kHeaderWords);
        Header header;
        header.magic = raw[0];
        header.fwd_mask = raw[1];
        header.rev_mask = raw[2];
        header.live = raw[3];
        header.fwd_tombs = raw[4];
        header.rev_tombs = raw[5];
        header.entry_cap = raw[6];
        header.entry_used = raw[7];
        header.free_head = raw[8];
        return header;
    }

    void store_header(Table& table, const Header& header)
    {
        const std::uint32_t raw[kHeaderWords] = {
            header.magic,
            header.fwd_mask,
            header.rev_mask,
            header.live,
            header.fwd_tombs,
            header.rev_tombs,
            header.entry_cap,
            header.entry_used,
            header.free_head,
            0,
            0,
            0,
        };
        store_words(table, 0, raw, kHeaderWords);
    }

    [[nodiscard]] std::size_t table_words(const Header& header)
    {
        const std::size_t forward = static_cast<std::size_t>(header.fwd_mask) + 1u;
        const std::size_t reverse = static_cast<std::size_t>(header.rev_mask) + 1u;
        return static_cast<std::size_t>(kHeaderWords) + forward * 4u + reverse * 4u +
               static_cast<std::size_t>(header.entry_cap) * 8u;
    }

    [[nodiscard]] bool armed(const Table& table)
    {
        if (table.size() < 3u)
        {
            return false;
        }

        std::uint32_t magic = 0;
        load_words(table, 0, &magic, 1);
        return magic == kMagic;
    }

    [[nodiscard]] std::size_t fwd_word(std::uint32_t slot)
    {
        return static_cast<std::size_t>(kHeaderWords) + static_cast<std::size_t>(slot) * 4u;
    }

    [[nodiscard]] std::size_t rev_word(const Header& header, std::uint32_t slot)
    {
        const std::size_t forward = static_cast<std::size_t>(header.fwd_mask) + 1u;
        return static_cast<std::size_t>(kHeaderWords) + forward * 4u +
               static_cast<std::size_t>(slot) * 4u;
    }

    [[nodiscard]] std::size_t entry_word(const Header& header, std::uint32_t entry)
    {
        const std::size_t forward = static_cast<std::size_t>(header.fwd_mask) + 1u;
        const std::size_t reverse = static_cast<std::size_t>(header.rev_mask) + 1u;
        return static_cast<std::size_t>(kHeaderWords) + forward * 4u + reverse * 4u +
               static_cast<std::size_t>(entry) * 8u;
    }

    enum class EProbe : std::uint8_t
    {
        Miss,
        Found,
        Full,
    };

    struct Probe
    {
        EProbe kind = EProbe::Full;
        std::uint32_t slot = 0;
        bool tomb = false;
    };

    [[nodiscard]] Probe probe(const Table& table,
                              std::size_t (*word_at)(const Header&, std::uint32_t),
                              const Header& header,
                              std::uint32_t mask,
                              std::uint32_t index,
                              std::uint32_t generation)
    {
        Probe result;
        const std::uint32_t start = mix_key(index, generation) & mask;
        std::uint32_t tomb_slot = 0;
        bool saw_tomb = false;

        for (std::uint32_t step = 0; step <= mask; ++step)
        {
            const std::uint32_t slot = (start + step) & mask;
            std::uint32_t word[4] = {};
            load_words(table, word_at(header, slot), word, 4);

            if (word[0] == 0 && word[1] == 0)
            {
                result.kind = EProbe::Miss;
                result.tomb = saw_tomb;
                result.slot = saw_tomb ? tomb_slot : slot;
                return result;
            }

            if (word[0] == 0)
            {
                if (!saw_tomb)
                {
                    saw_tomb = true;
                    tomb_slot = slot;
                }

                continue;
            }

            if (word[0] == index && word[1] == generation)
            {
                result.kind = EProbe::Found;
                result.slot = slot;
                return result;
            }
        }

        return result;
    }

    [[nodiscard]] std::size_t fwd_at(const Header&, std::uint32_t slot)
    {
        return fwd_word(slot);
    }

    [[nodiscard]] std::size_t rev_at(const Header& header, std::uint32_t slot)
    {
        return rev_word(header, slot);
    }

    [[nodiscard]] bool needs_rebuild(const Table& table)
    {
        if (!armed(table))
        {
            return true;
        }

        const Header header = load_header(table);

        if (table.size() * 4u != table_words(header))
        {
            return true;
        }

        const std::uint32_t forward = header.fwd_mask + 1u;
        const std::uint32_t reverse = header.rev_mask + 1u;
        const bool entries_full = header.free_head == kNil && header.entry_used == header.entry_cap;
        return exceeds(header.live + header.fwd_tombs + 1u, forward) ||
               exceeds(header.live + header.rev_tombs + 1u, reverse) || entries_full;
    }

    [[nodiscard]] std::uint32_t alloc_entry(Table& table, Header& header)
    {
        if (header.free_head != kNil)
        {
            const std::uint32_t entry = header.free_head;
            std::uint32_t word[8] = {};
            load_words(table, entry_word(header, entry), word, 8);
            header.free_head = word[6];
            return entry;
        }

        const std::uint32_t entry = header.entry_used;
        ++header.entry_used;
        return entry;
    }

    void grow_entries(Table& table, Header& header)
    {
        if (header.entry_cap >= kMaxCap / 2u)
        {
            return;
        }

        header.entry_cap *= 2u;
        table.resize(table_words(header) / 4u);
    }

    // Inserts one mapping. The table already has a free slot and a free entry.
    void insert_raw(Table& table, Header& header, ecs::Entity pending, ecs::Entity real)
    {
        if (header.free_head == kNil && header.entry_used == header.entry_cap)
        {
            grow_entries(table, header);
        }

        const std::uint32_t entry = alloc_entry(table, header);
        const Probe forward =
            probe(table, fwd_at, header, header.fwd_mask, pending.index, pending.generation);
        const Probe reverse =
            probe(table, rev_at, header, header.rev_mask, real.index, real.generation);
        std::uint32_t next_real = kNil;

        if (reverse.kind == EProbe::Found)
        {
            std::uint32_t slot_word[4] = {};
            load_words(table, rev_word(header, reverse.slot), slot_word, 4);
            next_real = slot_word[2];
            slot_word[2] = entry;
            store_words(table, rev_word(header, reverse.slot), slot_word, 4);
        }

        const std::uint32_t stored[8] = {
            pending.index,
            pending.generation,
            real.index,
            real.generation,
            kNil,
            next_real,
            kNil,
            0,
        };
        store_words(table, entry_word(header, entry), stored, 8);

        if (forward.kind == EProbe::Found)
        {
            std::uint32_t slot_word[4] = {};
            load_words(table, fwd_word(forward.slot), slot_word, 4);
            const std::uint32_t tail = slot_word[3];
            std::uint32_t tail_word[8] = {};
            load_words(table, entry_word(header, tail), tail_word, 8);
            tail_word[4] = entry;
            store_words(table, entry_word(header, tail), tail_word, 8);
            slot_word[3] = entry;
            store_words(table, fwd_word(forward.slot), slot_word, 4);
        }
        else if (forward.kind == EProbe::Miss)
        {
            const std::uint32_t slot_word[4] = {pending.index, pending.generation, entry, entry};
            store_words(table, fwd_word(forward.slot), slot_word, 4);

            if (forward.tomb && header.fwd_tombs > 0)
            {
                --header.fwd_tombs;
            }
        }

        if (reverse.kind == EProbe::Miss)
        {
            const std::uint32_t slot_word[4] = {real.index, real.generation, entry, 0};
            store_words(table, rev_word(header, reverse.slot), slot_word, 4);

            if (reverse.tomb && header.rev_tombs > 0)
            {
                --header.rev_tombs;
            }
        }

        ++header.live;
    }

    void tombstone(Table& table, std::size_t word)
    {
        const std::uint32_t slot_word[4] = {0, 1, 0, 0};
        store_words(table, word, slot_word, 4);
    }

    void unlink_forward(Table& table,
                        Header& header,
                        std::uint32_t entry,
                        const std::uint32_t* word)
    {
        const Probe forward = probe(table, fwd_at, header, header.fwd_mask, word[0], word[1]);

        if (forward.kind != EProbe::Found)
        {
            return;
        }

        std::uint32_t slot_word[4] = {};
        load_words(table, fwd_word(forward.slot), slot_word, 4);

        if (slot_word[2] == entry)
        {
            if (word[4] == kNil)
            {
                tombstone(table, fwd_word(forward.slot));
                ++header.fwd_tombs;
                return;
            }

            slot_word[2] = word[4];

            if (slot_word[3] == entry)
            {
                slot_word[3] = word[4];
            }

            store_words(table, fwd_word(forward.slot), slot_word, 4);
            return;
        }

        std::uint32_t previous = slot_word[2];
        std::uint32_t guard = 0;

        while (previous != kNil && guard <= header.entry_cap)
        {
            std::uint32_t prev_word[8] = {};
            load_words(table, entry_word(header, previous), prev_word, 8);

            if (prev_word[4] == entry)
            {
                prev_word[4] = word[4];
                store_words(table, entry_word(header, previous), prev_word, 8);

                if (slot_word[3] == entry)
                {
                    slot_word[3] = previous;
                    store_words(table, fwd_word(forward.slot), slot_word, 4);
                }

                return;
            }

            previous = prev_word[4];
            ++guard;
        }
    }

    void release_entry(Table& table, Header& header, std::uint32_t entry)
    {
        std::uint32_t word[8] = {};
        load_words(table, entry_word(header, entry), word, 8);
        unlink_forward(table, header, entry, word);
        word[0] = 0;
        word[6] = header.free_head;
        store_words(table, entry_word(header, entry), word, 8);
        header.free_head = entry;

        if (header.live > 0)
        {
            --header.live;
        }
    }

    void forget_raw(Table& table, Header& header, ecs::Entity real)
    {
        const Probe reverse =
            probe(table, rev_at, header, header.rev_mask, real.index, real.generation);

        if (reverse.kind != EProbe::Found)
        {
            return;
        }

        std::uint32_t slot_word[4] = {};
        load_words(table, rev_word(header, reverse.slot), slot_word, 4);
        std::uint32_t entry = slot_word[2];
        std::uint32_t guard = 0;

        while (entry != kNil && guard <= header.entry_cap)
        {
            std::uint32_t word[8] = {};
            load_words(table, entry_word(header, entry), word, 8);
            const std::uint32_t next = word[5];
            release_entry(table, header, entry);
            entry = next;
            ++guard;
        }

        tombstone(table, rev_word(header, reverse.slot));
        ++header.rev_tombs;
    }

    void collect(const Table& table, std::vector<Item>& items)
    {
        if (!armed(table))
        {
            return;
        }

        const Header header = load_header(table);

        if (table.size() * 4u != table_words(header))
        {
            return;
        }

        const std::uint32_t cap = header.fwd_mask + 1u;

        for (std::uint32_t slot = 0; slot < cap; ++slot)
        {
            std::uint32_t slot_word[4] = {};
            load_words(table, fwd_word(slot), slot_word, 4);

            if (slot_word[0] == 0)
            {
                continue;
            }

            std::uint32_t entry = slot_word[2];
            std::uint32_t guard = 0;

            while (entry != kNil && guard <= header.entry_cap)
            {
                std::uint32_t word[8] = {};
                load_words(table, entry_word(header, entry), word, 8);
                Item item;
                item.pending.index = word[0];
                item.pending.generation = word[1];
                item.real.index = word[2];
                item.real.generation = word[3];
                items.push_back(item);
                entry = word[4];
                ++guard;
            }
        }
    }

    void rebuild(Table& table, const std::vector<Item>& items)
    {
        const auto live = static_cast<std::uint32_t>(items.size());
        const std::uint32_t cap = cap_for(live == 0 ? 1u : live);
        Header header;
        header.magic = kMagic;
        header.fwd_mask = cap - 1u;
        header.rev_mask = cap - 1u;
        header.entry_cap = cap;
        header.free_head = kNil;
        table.assign(table_words(header) / 4u, {});
        store_header(table, header);

        for (const Item& item : items)
        {
            insert_raw(table, header, item.pending, item.real);
        }

        store_header(table, header);
    }
} // namespace

namespace ecs::detail
{
    void pending_note(std::vector<std::pair<Entity, Entity>>& table, Entity pending, Entity real)
    {
        // Index 0 marks an empty slot. A null endpoint is not a key the pool can issue.
        if (pending.index == 0 || real.index == 0)
        {
            return;
        }

        if (needs_rebuild(table))
        {
            std::vector<Item> items;
            collect(table, items);
            Item added;
            added.pending = pending;
            added.real = real;
            items.push_back(added);
            rebuild(table, items);
            return;
        }

        Header header = load_header(table);
        insert_raw(table, header, pending, real);
        store_header(table, header);
    }

    void pending_forget(std::vector<std::pair<Entity, Entity>>& table, Entity real)
    {
        if (real.index == 0 || !armed(table))
        {
            return;
        }

        Header header = load_header(table);

        if (table.size() * 4u != table_words(header))
        {
            return;
        }

        forget_raw(table, header, real);
        store_header(table, header);
    }

    Entity pending_resolve(const std::vector<std::pair<Entity, Entity>>& table, Entity entity)
    {
        if (!armed(table))
        {
            return entity;
        }

        const Header header = load_header(table);

        if (table.size() * 4u != table_words(header))
        {
            return entity;
        }

        const Probe forward =
            probe(table, fwd_at, header, header.fwd_mask, entity.index, entity.generation);

        if (forward.kind != EProbe::Found)
        {
            return entity;
        }

        std::uint32_t slot_word[4] = {};
        load_words(table, fwd_word(forward.slot), slot_word, 4);
        std::uint32_t word[8] = {};
        load_words(table, entry_word(header, slot_word[2]), word, 8);
        return Entity{word[2], word[3]};
    }
} // namespace ecs::detail
