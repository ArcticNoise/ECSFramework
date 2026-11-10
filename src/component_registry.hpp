#pragma once

#include <ecs/ComponentTypeId.hpp>
#include <ecs/EComponentFlags.hpp>
#include <ecs/EStatus.hpp>
#include <ecs/Result.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ecs::detail
{
    inline constexpr std::size_t kMaxComponentTypes = 65535;

    class ComponentRegistry
    {
    public:
        struct TypeInfo
        {
            ComponentTypeId id = 0;
            EComponentFlags flags = EComponentFlags::None;
            std::uint32_t size = 0;
            std::uint32_t align = 0;
            const void* presence = nullptr;
        };

        EStatus register_type(const void* type_key,
                              const char* name,
                              EComponentFlags flags,
                              std::uint32_t size,
                              std::uint32_t align,
                              const void* presence = nullptr);
        EStatus build();
        [[nodiscard]] Result<ComponentTypeId> id_of(const void* type_key) const;
        [[nodiscard]] Result<TypeInfo> type_info(const void* type_key) const;
        [[nodiscard]] std::size_t type_count() const;
        [[nodiscard]] TypeInfo type_at(std::size_t index) const;
        [[nodiscard]] const char* name_at(std::size_t index) const;
        [[nodiscard]] const void* key_at(std::size_t index) const;
        void testing_pad_to(std::size_t count);

    private:
        struct Entry
        {
            const void* key = nullptr;
            const char* name = "";
            EComponentFlags flags = EComponentFlags::None;
            ComponentTypeId id = 0;
            std::uint32_t size = 0;
            std::uint32_t align = 0;
            const void* presence = nullptr;
        };

        std::vector<Entry> entries_;
        bool built_ = false;
    };
} // namespace ecs::detail
