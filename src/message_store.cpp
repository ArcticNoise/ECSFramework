#include "message_store.hpp"

#include <algorithm>
#include <cstring>
#include <string_view>

namespace ecs::detail
{
    EStatus MessageStore::register_type(const Desc& desc)
    {
        if (desc.name == nullptr || std::string_view(desc.name) == "UNREGISTERED")
        {
            return EStatus::InvalidComponent;
        }

        if (entries_.size() >= kMaxMessageTypes)
        {
            return EStatus::CapacityExceeded;
        }

        const std::string_view name_view{desc.name};

        for (const Entry& entry : entries_)
        {
            if (entry.key == desc.key)
            {
                return EStatus::DuplicateRegistration;
            }

            if (std::string_view(entry.name) == name_view)
            {
                return EStatus::DuplicateRegistration;
            }
        }

        entries_.push_back(
            Entry{desc.key, desc.name, 0, desc.size, desc.align == 0 ? 1u : desc.align});
        built_ = false;
        return EStatus::Ok;
    }

    EStatus MessageStore::build()
    {
        if (built_)
        {
            return EStatus::Ok;
        }

        std::sort(entries_.begin(),
                  entries_.end(),
                  [](const Entry& a, const Entry& b)
                  {
                      return std::string_view(a.name) < std::string_view(b.name);
                  });

        queues_.clear();
        queues_.resize(entries_.size());

        for (std::size_t i = 0; i < entries_.size(); ++i)
        {
            entries_[i].id = static_cast<std::uint16_t>(i);
            queues_[i].size = entries_[i].size;
        }

        pending_.clear();
        built_ = true;
        return EStatus::Ok;
    }

    void MessageStore::set_system_count(std::size_t count)
    {
        pending_.assign(count, std::vector<Queue>(queues_.size()));

        for (std::vector<Queue>& lane : pending_)
        {
            for (std::size_t i = 0; i < lane.size(); ++i)
            {
                lane[i].size = queues_[i].size;
            }
        }
    }

    bool MessageStore::built() const
    {
        return built_;
    }

    std::uint16_t MessageStore::type_count() const
    {
        return static_cast<std::uint16_t>(entries_.size());
    }

    bool MessageStore::find_id(const void* key, std::uint16_t& id) const
    {
        if (!built_)
        {
            return false;
        }

        for (const Entry& entry : entries_)
        {
            if (entry.key == key)
            {
                id = entry.id;
                return true;
            }
        }

        return false;
    }

    const void* MessageStore::key_at(std::uint16_t id) const
    {
        if (id >= entries_.size())
        {
            return nullptr;
        }

        return entries_[id].key;
    }

    const char* MessageStore::name_at(std::uint16_t id) const
    {
        if (id >= entries_.size())
        {
            return "";
        }

        return entries_[id].name != nullptr ? entries_[id].name : "";
    }

    std::uint32_t MessageStore::size_at(std::uint16_t id) const
    {
        if (id >= entries_.size())
        {
            return 0;
        }

        return entries_[id].size;
    }

    void MessageStore::append(Queue& queue, const void* bytes)
    {
        const std::size_t off = queue.bytes.size();
        queue.bytes.resize(off + queue.size);

        if (queue.size != 0 && bytes != nullptr)
        {
            std::memcpy(queue.bytes.data() + off, bytes, queue.size);
        }

        ++queue.count;
    }

    void MessageStore::move_append(Queue& dst, Queue& src)
    {
        if (src.count == 0)
        {
            return;
        }

        dst.bytes.insert(dst.bytes.end(), src.bytes.begin(), src.bytes.end());
        dst.count += src.count;
        src.bytes.clear();
        src.count = 0;
    }

    MessageStore::Queue* MessageStore::queue_at(std::uint16_t id)
    {
        if (id >= queues_.size())
        {
            return nullptr;
        }

        return &queues_[id];
    }

    const MessageStore::Queue* MessageStore::queue_at(std::uint16_t id) const
    {
        if (id >= queues_.size())
        {
            return nullptr;
        }

        return &queues_[id];
    }

    EStatus MessageStore::emit(std::uint16_t id, const void* bytes)
    {
        Queue* queue = queue_at(id);

        if (queue == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        append(*queue, bytes);
        return EStatus::Ok;
    }

    EStatus MessageStore::emit_pending(std::size_t system_index,
                                       std::uint16_t id,
                                       const void* bytes)
    {
        if (system_index >= pending_.size() || id >= queues_.size())
        {
            return EStatus::InvalidComponent;
        }

        std::vector<Queue>& lane = pending_[system_index];

        if (id >= lane.size())
        {
            return EStatus::InvalidComponent;
        }

        append(lane[id], bytes);
        return EStatus::Ok;
    }

    void MessageStore::commit_pending(std::size_t system_index)
    {
        if (system_index >= pending_.size())
        {
            return;
        }

        std::vector<Queue>& lane = pending_[system_index];

        for (std::size_t i = 0; i < lane.size() && i < queues_.size(); ++i)
        {
            move_append(queues_[i], lane[i]);
        }
    }

    void MessageStore::clear_committed()
    {
        for (Queue& queue : queues_)
        {
            queue.bytes.clear();
            queue.count = 0;
        }
    }

    void MessageStore::clear_all()
    {
        clear_committed();

        for (std::vector<Queue>& lane : pending_)
        {
            for (Queue& queue : lane)
            {
                queue.bytes.clear();
                queue.count = 0;
            }
        }
    }

    std::uint32_t MessageStore::count(std::uint16_t id) const
    {
        const Queue* queue = queue_at(id);

        if (queue == nullptr)
        {
            return 0;
        }

        return queue->count;
    }

    void MessageStore::each(std::uint16_t id, void* user, void (*fn)(void*, const void*)) const
    {
        const Queue* queue = queue_at(id);

        if (queue == nullptr || fn == nullptr || queue->count == 0)
        {
            return;
        }

        const std::uint32_t n = queue->count;
        const std::uint32_t size = queue->size;

        for (std::uint32_t i = 0; i < n; ++i)
        {
            const std::byte* data = queue->bytes.data();

            if (data == nullptr && size != 0)
            {
                return;
            }

            fn(user, data + static_cast<std::size_t>(i) * size);
        }
    }

    void MessageStore::visit(
        void* user,
        void (*fn)(void*, std::uint16_t, const void*, std::uint32_t, std::uint32_t)) const
    {
        if (fn == nullptr)
        {
            return;
        }

        for (std::uint16_t id = 0; id < queues_.size(); ++id)
        {
            const Queue& queue = queues_[id];

            if (queue.count == 0)
            {
                continue;
            }

            fn(user, id, queue.bytes.data(), queue.size, queue.count);
        }
    }
} // namespace ecs::detail
