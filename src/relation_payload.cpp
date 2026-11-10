#include "relation_store.hpp"

#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

namespace ecs::detail
{
    struct RelationStore::PayloadTables
    {
        struct EndPair
        {
            Entity source{};
            Entity target{};

            [[nodiscard]] bool operator==(const EndPair& other) const
            {
                return source.index == other.source.index &&
                       source.generation == other.source.generation &&
                       target.index == other.target.index &&
                       target.generation == other.target.generation;
            }
        };

        struct EndPairHash
        {
            [[nodiscard]] std::size_t operator()(const EndPair& pair) const
            {
                std::size_t hash = static_cast<std::size_t>(pair.source.index);
                hash ^= static_cast<std::size_t>(pair.source.generation) + 0x9e3779b9u +
                        (hash << 6) + (hash >> 2);
                hash ^= static_cast<std::size_t>(pair.target.index) + 0x9e3779b9u + (hash << 6) +
                        (hash >> 2);
                hash ^= static_cast<std::size_t>(pair.target.generation) + 0x9e3779b9u +
                        (hash << 6) + (hash >> 2);
                return hash;
            }
        };

        struct Slot
        {
            std::vector<std::byte> raw;
            void* ptr = nullptr;
        };

        struct Inner
        {
            std::uint32_t size = 0;
            std::uint32_t align = 0;
            std::unordered_map<EndPair, Slot, EndPairHash> slots;
        };

        std::unordered_map<const void*, Inner> by_key;

        [[nodiscard]] Inner* find(const void* key)
        {
            if (key == nullptr)
            {
                return nullptr;
            }

            const auto found = by_key.find(key);
            return found == by_key.end() ? nullptr : &found->second;
        }

        [[nodiscard]] const Inner* find(const void* key) const
        {
            if (key == nullptr)
            {
                return nullptr;
            }

            const auto found = by_key.find(key);
            return found == by_key.end() ? nullptr : &found->second;
        }

        static void* bind(Slot& slot, std::uint32_t size, std::uint32_t align)
        {
            if (size == 0)
            {
                slot.raw.clear();
                slot.ptr = nullptr;
                return nullptr;
            }

            const std::size_t extra = align > 1 ? static_cast<std::size_t>(align - 1u) : 0;
            slot.raw.assign(static_cast<std::size_t>(size) + extra, std::byte{0});
            void* pointer = slot.raw.data();
            std::size_t space = slot.raw.size();

            if (align <= 1)
            {
                slot.ptr = pointer;
                return pointer;
            }

            slot.ptr = std::align(static_cast<std::size_t>(align),
                                  static_cast<std::size_t>(size),
                                  pointer,
                                  space);
            return slot.ptr;
        }
    };

    RelationStore::RelationStore() = default;
    RelationStore::~RelationStore() = default;
    RelationStore::RelationStore(RelationStore&&) noexcept = default;
    RelationStore& RelationStore::operator=(RelationStore&&) noexcept = default;

    EStatus RelationStore::set_payload_layout(const void* key,
                                              std::uint32_t size,
                                              std::uint32_t align)
    {
        if (key == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        if (!payloads_)
        {
            payloads_ = std::make_unique<PayloadTables>();
        }

        PayloadTables::Inner& inner = payloads_->by_key[key];
        inner.size = size;
        inner.align = size == 0 ? 0 : align;
        return EStatus::Ok;
    }

    EStatus RelationStore::set_payload(std::uint16_t id,
                                       Entity source,
                                       Entity target,
                                       const void* payload,
                                       std::uint32_t size)
    {
        if (!built_ || id >= types_.size())
        {
            return EStatus::InvalidComponent;
        }

        Type& type = types_[id];

        if (find_out(type, source, target) < 0)
        {
            return EStatus::NotFound;
        }

        PayloadTables::Inner* inner = payloads_ ? payloads_->find(type.key) : nullptr;

        if (inner == nullptr || inner->size == 0)
        {
            return EStatus::Ok;
        }

        if (payload == nullptr || size != inner->size)
        {
            return EStatus::InvalidComponent;
        }

        PayloadTables::Slot& slot = inner->slots[PayloadTables::EndPair{source, target}];
        void* dst =
            slot.ptr != nullptr ? slot.ptr : PayloadTables::bind(slot, inner->size, inner->align);

        if (dst == nullptr)
        {
            return EStatus::Internal;
        }

        std::memcpy(dst, payload, inner->size);
        note_changed(type, source, target);
        return EStatus::Ok;
    }

    void RelationStore::write_payload(std::uint16_t id,
                                      Entity source,
                                      Entity target,
                                      const void* payload)
    {
        if (id >= types_.size() || !payloads_)
        {
            return;
        }

        PayloadTables::Inner* inner = payloads_->find(types_[id].key);

        if (inner == nullptr || inner->size == 0)
        {
            return;
        }

        PayloadTables::Slot& slot = inner->slots[PayloadTables::EndPair{source, target}];
        void* dst = PayloadTables::bind(slot, inner->size, inner->align);

        if (dst == nullptr)
        {
            return;
        }

        if (payload != nullptr)
        {
            std::memcpy(dst, payload, inner->size);
        }
    }

    void RelationStore::erase_payload(std::uint16_t id, Entity source, Entity target)
    {
        if (id >= types_.size() || !payloads_)
        {
            return;
        }

        PayloadTables::Inner* inner = payloads_->find(types_[id].key);

        if (inner == nullptr)
        {
            return;
        }

        inner->slots.erase(PayloadTables::EndPair{source, target});
    }

    void RelationStore::clear_payloads()
    {
        if (!payloads_)
        {
            return;
        }

        for (auto& entry : payloads_->by_key)
        {
            entry.second.slots.clear();
        }
    }

    const void* RelationStore::payload_ptr(std::uint16_t id, Entity source, Entity target) const
    {
        if (id >= types_.size())
        {
            return nullptr;
        }

        const Type& type = types_[id];

        if (find_out(type, source, target) < 0)
        {
            return nullptr;
        }

        const PayloadTables::Inner* inner = payloads_ ? payloads_->find(type.key) : nullptr;

        if (inner == nullptr || inner->size == 0)
        {
            static const std::byte kEmpty{0};
            return &kEmpty;
        }

        const auto found = inner->slots.find(PayloadTables::EndPair{source, target});

        if (found == inner->slots.end() || found->second.ptr == nullptr)
        {
            return nullptr;
        }

        return found->second.ptr;
    }

    std::uint32_t RelationStore::payload_size_at(std::uint16_t id) const
    {
        if (id >= types_.size())
        {
            return 0;
        }

        const PayloadTables::Inner* inner = payloads_ ? payloads_->find(types_[id].key) : nullptr;
        return inner == nullptr ? 0 : inner->size;
    }
} // namespace ecs::detail
