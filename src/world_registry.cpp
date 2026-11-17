#include "world_impl.hpp"

namespace ecs
{
    EStatus World::register_component_impl(const void* type_key,
                                           const char* name,
                                           EComponentFlags flags,
                                           std::uint32_t size,
                                           std::uint32_t align,
                                           const void* presence)
    {
        if (impl_->built_)
        {
            return EStatus::WorldNotBuilt;
        }

        if (array_name_for(type_key) != nullptr)
        {
            note_status(EStatus::DuplicateRegistration, "type is already an array");
            return EStatus::DuplicateRegistration;
        }

        const EStatus s =
            impl_->components_.register_type(type_key, name, flags, size, align, presence);

        if (s == EStatus::Ok)
        {
            impl_->built_ = false;
        }

        return s;
    }

    EStatus World::register_component_desc(const char* name,
                                           std::uint32_t size,
                                           std::uint32_t align,
                                           EComponentFlags flags)
    {
        if (impl_ == nullptr)
        {
            return EStatus::Internal;
        }

        if (name == nullptr || std::string_view(name) == "UNREGISTERED")
        {
            return EStatus::InvalidComponent;
        }

        const std::size_t len = std::strlen(name);
        auto stored = std::make_unique<char[]>(len + 1);
        std::memcpy(stored.get(), name, len + 1);
        const char* interned = stored.get();
        impl_->interned_names_.push_back(std::move(stored));
        const EStatus s = register_component_impl(interned, interned, flags, size, align, nullptr);

        if (s != EStatus::Ok)
        {
            impl_->interned_names_.pop_back();
        }

        return s;
    }

    Result<ComponentTypeId> World::component_id_impl(const void* type_key) const
    {
        return impl_->components_.id_of(type_key);
    }

    EStatus World::register_system_impl(const SystemRegDesc& desc)
    {
        if (impl_->built_)
        {
            return EStatus::WorldNotBuilt;
        }

        if (desc.type_key == nullptr || desc.name == nullptr || desc.name[0] == '\0')
        {
            return EStatus::InvalidSystem;
        }

        if (desc.construct == nullptr || desc.destruct == nullptr || desc.update == nullptr)
        {
            return EStatus::InvalidSystem;
        }

        if (impl_->systems_.size() >= detail::kMaxSystems)
        {
            return EStatus::CapacityExceeded;
        }

        const std::string_view name_view{desc.name};

        for (const Impl::SystemRecord& rec : impl_->systems_)
        {
            if (rec.key == desc.type_key)
            {
                return EStatus::DuplicateRegistration;
            }

            if (std::string_view(rec.name) == name_view)
            {
                return EStatus::DuplicateRegistration;
            }
        }

        Impl::SystemRecord rec;
        rec.key = desc.type_key;
        rec.name = desc.name;
        rec.phase = desc.phase;
        rec.update = desc.update;

        if (desc.writes != nullptr && desc.write_count > 0)
        {
            rec.write_keys.assign(desc.writes, desc.writes + desc.write_count);
        }

        if (desc.reads != nullptr && desc.read_count > 0)
        {
            rec.read_keys.assign(desc.reads, desc.reads + desc.read_count);
        }

        if (desc.excludes != nullptr && desc.exclude_count > 0)
        {
            rec.exclude_keys.assign(desc.excludes, desc.excludes + desc.exclude_count);
        }

        if (desc.depends_on != nullptr && desc.depends_on_count > 0)
        {
            rec.depends_on_keys.assign(desc.depends_on, desc.depends_on + desc.depends_on_count);
        }

        const std::size_t size = desc.size == 0 ? 1 : static_cast<std::size_t>(desc.size);
        std::size_t align = desc.align == 0 ? 1 : static_cast<std::size_t>(desc.align);
        void* p = ::operator new(size, std::align_val_t{align});
        desc.construct(p);
        rec.instance = std::unique_ptr<std::byte, Impl::SystemInstanceDeleter>(
            static_cast<std::byte*>(p),
            Impl::SystemInstanceDeleter{desc.destruct, align});

        impl_->systems_.push_back(std::move(rec));
        impl_->built_ = false;
        impl_->scheduler_.clear();
        return EStatus::Ok;
    }

    Result<SystemId> World::system_id_impl(const void* type_key) const
    {
        if (!impl_->built_)
        {
            return Result<SystemId>::err(EStatus::NotFound);
        }

        for (const Impl::SystemRecord& rec : impl_->systems_)
        {
            if (rec.key == type_key)
            {
                return Result<SystemId>::ok(rec.id);
            }
        }

        return Result<SystemId>::err(EStatus::NotFound);
    }
} // namespace ecs
