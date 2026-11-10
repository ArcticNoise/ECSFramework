#include "world_impl.hpp"

namespace ecs
{
    EStatus World::register_message_impl(const void* type_key,
                                         const char* name,
                                         std::uint32_t size,
                                         std::uint32_t align)
    {
        if (impl_->built_)
        {
            return EStatus::WorldNotBuilt;
        }

        if (impl_->messages_ == nullptr)
        {
            impl_->messages_ = std::make_unique<detail::MessageStore>();
        }

        detail::MessageStore::Desc desc;
        desc.key = type_key;
        desc.name = name;
        desc.size = size;
        desc.align = align;
        const EStatus status = impl_->messages_->register_type(desc);

        if (status == EStatus::Ok)
        {
            impl_->built_ = false;
        }

        return status;
    }

    EStatus World::emit_impl(const void* type_key, const void* bytes, std::uint32_t size)
    {
        if (foreign_running())
        {
            note_foreign_system();
            return EStatus::AccessConflict;
        }

        if (check_declared_access(type_key, true) != EStatus::Ok)
        {
            return EStatus::AccessConflict;
        }

        if (impl_->stripping_)
        {
            return EStatus::Internal;
        }

        if (!impl_->built_ || impl_->messages_ == nullptr)
        {
            return impl_->built_ ? EStatus::InvalidComponent : EStatus::WorldNotBuilt;
        }

        std::uint16_t id = 0;

        if (!impl_->messages_->find_id(type_key, id))
        {
            return EStatus::InvalidComponent;
        }

        if (impl_->messages_->size_at(id) != size)
        {
            return EStatus::InvalidComponent;
        }

        Impl::ThreadFrame* frame = impl_->thread_frame();

        if (frame != nullptr && frame->enforce_access)
        {
            return impl_->messages_->emit_pending(frame->system_index, id, bytes);
        }

        return impl_->messages_->emit(id, bytes);
    }

    std::uint32_t World::message_count_impl(const void* type_key) const
    {
        if (check_declared_access(type_key, false) != EStatus::Ok)
        {
            return 0;
        }

        if (!impl_->built_ || impl_->messages_ == nullptr)
        {
            return 0;
        }

        std::uint16_t id = 0;

        if (!impl_->messages_->find_id(type_key, id))
        {
            return 0;
        }

        return impl_->messages_->count(id);
    }

    void World::each_message_impl(const void* type_key,
                                  void* user,
                                  void (*fn)(void*, const void*)) const
    {
        if (check_declared_access(type_key, false) != EStatus::Ok)
        {
            return;
        }

        if (!impl_->built_ || impl_->messages_ == nullptr || fn == nullptr)
        {
            return;
        }

        std::uint16_t id = 0;

        if (!impl_->messages_->find_id(type_key, id))
        {
            return;
        }

        impl_->messages_->each(id, user, fn);
    }
} // namespace ecs
