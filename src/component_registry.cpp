#include "component_registry.hpp"

#include <algorithm>
#include <string_view>

namespace ecs::detail
{
    EStatus ComponentRegistry::register_type(const void* type_key,
                                             const char* name,
                                             EComponentFlags flags,
                                             std::uint32_t size,
                                             std::uint32_t align,
                                             const void* presence)
    {
        if (name == nullptr || std::string_view(name) == "UNREGISTERED")
        {
            return EStatus::InvalidComponent;
        }

        if (entries_.size() >= kMaxComponentTypes)
        {
            return EStatus::CapacityExceeded;
        }

        const std::string_view name_view{name};

        for (const Entry& entry : entries_)
        {
            if (entry.key == type_key)
            {
                return EStatus::DuplicateRegistration;
            }

            if (std::string_view(entry.name) == name_view)
            {
                return EStatus::DuplicateRegistration;
            }
        }

        entries_.push_back(Entry{type_key, name, flags, 0, size, align, presence});
        built_ = false;
        return EStatus::Ok;
    }

    EStatus ComponentRegistry::build()
    {
        std::sort(entries_.begin(),
                  entries_.end(),
                  [](const Entry& a, const Entry& b)
                  {
                      return std::string_view(a.name) < std::string_view(b.name);
                  });

        for (std::size_t i = 0; i < entries_.size(); ++i)
        {
            entries_[i].id = static_cast<ComponentTypeId>(i);
        }

        built_ = true;
        return EStatus::Ok;
    }

    Result<ComponentTypeId> ComponentRegistry::id_of(const void* type_key) const
    {
        const Result<TypeInfo> info = type_info(type_key);

        if (!info.has_value())
        {
            return Result<ComponentTypeId>::err(info.status(), info.message());
        }

        return Result<ComponentTypeId>::ok(info.value().id);
    }

    Result<ComponentRegistry::TypeInfo> ComponentRegistry::type_info(const void* type_key) const
    {
        if (!built_)
        {
            return Result<TypeInfo>::err(EStatus::NotFound);
        }

        for (const Entry& entry : entries_)
        {
            if (entry.key == type_key)
            {
                return Result<TypeInfo>::ok(
                    TypeInfo{entry.id, entry.flags, entry.size, entry.align, entry.presence});
            }
        }

        return Result<TypeInfo>::err(EStatus::NotFound);
    }

    std::size_t ComponentRegistry::type_count() const
    {
        return entries_.size();
    }

    ComponentRegistry::TypeInfo ComponentRegistry::type_at(std::size_t index) const
    {
        const Entry& entry = entries_[index];
        return TypeInfo{entry.id, entry.flags, entry.size, entry.align, entry.presence};
    }

    const char* ComponentRegistry::name_at(std::size_t index) const
    {
        if (index >= entries_.size())
        {
            return "";
        }

        return entries_[index].name != nullptr ? entries_[index].name : "";
    }

    const void* ComponentRegistry::key_at(std::size_t index) const
    {
        if (index >= entries_.size())
        {
            return nullptr;
        }

        return entries_[index].key;
    }

    void ComponentRegistry::testing_pad_to(std::size_t count)
    {
        if (count > kMaxComponentTypes)
        {
            count = kMaxComponentTypes;
        }

        if (entries_.size() >= count)
        {
            return;
        }

        entries_.resize(count);
        built_ = false;
    }
} // namespace ecs::detail
