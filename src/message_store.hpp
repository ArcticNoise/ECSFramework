#pragma once

#include <ecs/EStatus.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ecs::detail
{
    inline constexpr std::size_t kMaxMessageTypes = 65535;

    class MessageStore
    {
    public:
        struct Desc
        {
            const void* key = nullptr;
            const char* name = nullptr;
            std::uint32_t size = 0;
            std::uint32_t align = 0;
        };

        EStatus register_type(const Desc& desc);
        EStatus build();
        void set_system_count(std::size_t count);
        [[nodiscard]] bool built() const;
        [[nodiscard]] std::uint16_t type_count() const;
        [[nodiscard]] bool find_id(const void* key, std::uint16_t& id) const;
        [[nodiscard]] const void* key_at(std::uint16_t id) const;
        [[nodiscard]] const char* name_at(std::uint16_t id) const;
        [[nodiscard]] std::uint32_t size_at(std::uint16_t id) const;

        EStatus emit(std::uint16_t id, const void* bytes);
        EStatus emit_pending(std::size_t system_index, std::uint16_t id, const void* bytes);
        void commit_pending(std::size_t system_index);
        void clear_committed();
        void clear_all();

        [[nodiscard]] std::uint32_t count(std::uint16_t id) const;
        void each(std::uint16_t id, void* user, void (*fn)(void*, const void*)) const;
        void visit(
            void* user,
            void (*fn)(void*, std::uint16_t, const void*, std::uint32_t, std::uint32_t)) const;

    private:
        struct Entry
        {
            const void* key = nullptr;
            const char* name = "";
            std::uint16_t id = 0;
            std::uint32_t size = 0;
            std::uint32_t align = 0;
        };

        struct Queue
        {
            std::uint32_t size = 0;
            std::uint32_t count = 0;
            std::vector<std::byte> bytes;
        };

        void append(Queue& queue, const void* bytes);
        void move_append(Queue& dst, Queue& src);
        [[nodiscard]] Queue* queue_at(std::uint16_t id);
        [[nodiscard]] const Queue* queue_at(std::uint16_t id) const;

        std::vector<Entry> entries_;
        std::vector<Queue> queues_;
        std::vector<std::vector<Queue>> pending_;
        bool built_ = false;
    };
} // namespace ecs::detail
