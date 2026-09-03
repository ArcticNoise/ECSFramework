#include "component_registry.hpp"

#include <algorithm>
#include <string_view>

namespace ecs::detail {

Status ComponentRegistry::register_type(const void* type_key,
                                        const char* name,
                                        ComponentFlags flags) {
    if (name == nullptr || std::string_view(name) == "UNREGISTERED") {
        return Status::InvalidComponent;
    }
    if (entries_.size() >= kMaxComponentTypes) {
        return Status::CapacityExceeded;
    }

    const std::string_view name_view{name};
    for (const Entry& entry : entries_) {
        if (entry.key == type_key) {
            return Status::DuplicateRegistration;
        }
        if (std::string_view(entry.name) == name_view) {
            return Status::DuplicateRegistration;
        }
    }

    entries_.push_back(Entry{type_key, name, flags, 0});
    built_ = false;
    return Status::Ok;
}

Status ComponentRegistry::build() {
    std::sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) {
        return std::string_view(a.name) < std::string_view(b.name);
    });
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        entries_[i].id = static_cast<ComponentTypeId>(i);
    }
    built_ = true;
    return Status::Ok;
}

Result<ComponentTypeId> ComponentRegistry::id_of(const void* type_key) const {
    if (!built_) {
        return Result<ComponentTypeId>::err(Status::NotFound);
    }
    for (const Entry& entry : entries_) {
        if (entry.key == type_key) {
            return Result<ComponentTypeId>::ok(entry.id);
        }
    }
    return Result<ComponentTypeId>::err(Status::NotFound);
}

} // namespace ecs::detail
