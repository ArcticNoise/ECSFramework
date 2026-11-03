#include "relation_store.hpp"

#include <algorithm>
#include <string_view>

namespace ecs::detail
{
    bool RelationStore::end_less(End a, End b)
    {
        return a.index < b.index || (a.index == b.index && a.generation < b.generation);
    }

    bool RelationStore::end_eq(End a, End b)
    {
        return a.index == b.index && a.generation == b.generation;
    }

    bool RelationStore::out_less(const Pair& a, const Pair& b)
    {
        if (end_less(a.source, b.source))
        {
            return true;
        }

        if (end_less(b.source, a.source))
        {
            return false;
        }

        return end_less(a.target, b.target);
    }

    bool RelationStore::in_less(const Pair& a, const Pair& b)
    {
        if (end_less(a.target, b.target))
        {
            return true;
        }

        if (end_less(b.target, a.target))
        {
            return false;
        }

        return end_less(a.source, b.source);
    }

    bool RelationStore::pair_eq(const Pair& a, const Pair& b)
    {
        return end_eq(a.source, b.source) && end_eq(a.target, b.target);
    }

    RelationStore::End RelationStore::end_of(Entity entity)
    {
        return End{entity.index, entity.generation};
    }

    Entity RelationStore::entity_of(End end)
    {
        return Entity{end.index, end.generation};
    }

    EStatus RelationStore::register_type(const Desc& desc)
    {
        if (built_)
        {
            return EStatus::WorldNotBuilt;
        }

        if (desc.key == nullptr || desc.name == nullptr || desc.name[0] == '\0' ||
            std::string_view(desc.name) == "UNREGISTERED")
        {
            return EStatus::InvalidComponent;
        }

        if (types_.size() >= 65535)
        {
            return EStatus::CapacityExceeded;
        }

        const std::string_view name{desc.name};

        for (const Type& type : types_)
        {
            if (type.key == desc.key || std::string_view(type.name) == name)
            {
                return EStatus::DuplicateRegistration;
            }
        }

        Type type;
        type.key = desc.key;
        type.name = desc.name;
        type.cleanup = desc.cleanup;
        type.flags = desc.flags;
        types_.push_back(type);
        return EStatus::Ok;
    }

    EStatus RelationStore::build()
    {
        std::sort(types_.begin(),
                  types_.end(),
                  [](const Type& a, const Type& b)
                  {
                      return std::string_view(a.name) < std::string_view(b.name);
                  });

        for (std::size_t i = 0; i < types_.size(); ++i)
        {
            types_[i].id = static_cast<std::uint16_t>(i);
        }

        if (outgoing_.size() != types_.size())
        {
            outgoing_.assign(types_.size(), {});
            incoming_.assign(types_.size(), {});
            added_.assign(types_.size(), {});
            changed_.assign(types_.size(), {});
            track_added_.assign(types_.size(), 0);
            track_changed_.assign(types_.size(), 0);
        }

        built_ = true;
        return EStatus::Ok;
    }

    bool RelationStore::built() const
    {
        return built_;
    }

    std::uint16_t RelationStore::type_count() const
    {
        return static_cast<std::uint16_t>(types_.size());
    }

    bool RelationStore::find_id(const void* key, std::uint16_t& id) const
    {
        if (!built_)
        {
            return false;
        }

        for (const Type& type : types_)
        {
            if (type.key == key)
            {
                id = type.id;
                return true;
            }
        }

        return false;
    }

    bool RelationStore::find_name(const char* name, std::uint16_t& id) const
    {
        if (!built_ || name == nullptr)
        {
            return false;
        }

        const std::string_view wanted{name};

        for (const Type& type : types_)
        {
            if (std::string_view(type.name) == wanted)
            {
                id = type.id;
                return true;
            }
        }

        return false;
    }

    const void* RelationStore::key_at(std::uint16_t id) const
    {
        if (id >= types_.size())
        {
            return nullptr;
        }

        return types_[id].key;
    }

    const char* RelationStore::name_at(std::uint16_t id) const
    {
        if (id >= types_.size() || types_[id].name == nullptr)
        {
            return "";
        }

        return types_[id].name;
    }

    ERelationCleanup RelationStore::cleanup_at(std::uint16_t id) const
    {
        if (id >= types_.size())
        {
            return ERelationCleanup::RemoveLink;
        }

        return types_[id].cleanup;
    }

    bool RelationStore::exclusive_at(std::uint16_t id) const
    {
        if (id >= types_.size())
        {
            return false;
        }

        return has_relation_flag(types_[id].flags, ERelationFlags::Exclusive);
    }

    void RelationStore::set_track_added(std::uint16_t id)
    {
        if (id < track_added_.size())
        {
            track_added_[id] = 1;
        }
    }

    void RelationStore::set_track_changed(std::uint16_t id)
    {
        if (id < track_changed_.size())
        {
            track_changed_[id] = 1;
        }
    }

    const std::vector<RelationStore::Pair>* RelationStore::outgoing(std::uint16_t id) const
    {
        if (id >= outgoing_.size())
        {
            return nullptr;
        }

        return &outgoing_[id];
    }

    std::vector<RelationStore::Pair>* RelationStore::outgoing(std::uint16_t id)
    {
        if (id >= outgoing_.size())
        {
            return nullptr;
        }

        return &outgoing_[id];
    }

    const std::vector<RelationStore::Pair>* RelationStore::incoming(std::uint16_t id) const
    {
        if (id >= incoming_.size())
        {
            return nullptr;
        }

        return &incoming_[id];
    }

    std::vector<RelationStore::Pair>* RelationStore::incoming(std::uint16_t id)
    {
        if (id >= incoming_.size())
        {
            return nullptr;
        }

        return &incoming_[id];
    }

    void RelationStore::erase_pair(std::uint16_t id, const Pair& pair)
    {
        std::vector<Pair>* out = outgoing(id);
        std::vector<Pair>* in = incoming(id);

        if (out == nullptr || in == nullptr)
        {
            return;
        }

        const auto out_it = std::lower_bound(out->begin(), out->end(), pair, out_less);

        if (out_it != out->end() && pair_eq(*out_it, pair))
        {
            out->erase(out_it);
        }

        const auto in_it = std::lower_bound(in->begin(), in->end(), pair, in_less);

        if (in_it != in->end() && pair_eq(*in_it, pair))
        {
            in->erase(in_it);
        }
    }

    void RelationStore::note_added(std::uint16_t id, const Pair& pair)
    {
        if (id >= track_added_.size() || track_added_[id] == 0 || id >= added_.size())
        {
            return;
        }

        std::vector<Pair>& marks = added_[id];
        const auto it = std::lower_bound(marks.begin(), marks.end(), pair, out_less);

        if (it == marks.end() || !pair_eq(*it, pair))
        {
            marks.insert(it, pair);
        }
    }

    void RelationStore::note_changed(std::uint16_t id, const Pair& pair)
    {
        if (id >= track_changed_.size() || track_changed_[id] == 0 || id >= changed_.size())
        {
            return;
        }

        std::vector<Pair>& marks = changed_[id];
        const auto it = std::lower_bound(marks.begin(), marks.end(), pair, out_less);

        if (it == marks.end() || !pair_eq(*it, pair))
        {
            marks.insert(it, pair);
        }
    }

    RelationStore::AddOutcome RelationStore::add(std::uint16_t id, Entity source, Entity target)
    {
        AddOutcome outcome;

        if (!built_ || id >= types_.size())
        {
            outcome.status = EStatus::InvalidComponent;
            return outcome;
        }

        Pair pair;
        pair.source = end_of(source);
        pair.target = end_of(target);
        std::vector<Pair>* out = outgoing(id);
        std::vector<Pair>* in = incoming(id);

        if (out == nullptr || in == nullptr)
        {
            outcome.status = EStatus::InvalidComponent;
            return outcome;
        }

        if (exclusive_at(id))
        {
            Pair probe;
            probe.source = pair.source;
            auto it = std::lower_bound(out->begin(), out->end(), probe, out_less);

            if (it != out->end() && end_eq(it->source, pair.source))
            {
                if (end_eq(it->target, pair.target))
                {
                    outcome.status = EStatus::AlreadyExists;
                    return outcome;
                }

                outcome.replaced = true;
                outcome.previous = entity_of(it->target);
                erase_pair(id, *it);
            }
        }

        const auto out_it = std::lower_bound(out->begin(), out->end(), pair, out_less);

        if (out_it != out->end() && pair_eq(*out_it, pair))
        {
            outcome.status = EStatus::AlreadyExists;
            return outcome;
        }

        out->insert(out_it, pair);
        const auto in_it = std::lower_bound(in->begin(), in->end(), pair, in_less);
        in->insert(in_it, pair);

        if (outcome.replaced)
        {
            note_changed(id, pair);
        }
        else
        {
            note_added(id, pair);
        }

        outcome.status = EStatus::Ok;
        return outcome;
    }

    EStatus RelationStore::remove(std::uint16_t id, Entity source, Entity target)
    {
        if (!built_ || id >= types_.size())
        {
            return EStatus::InvalidComponent;
        }

        Pair pair;
        pair.source = end_of(source);
        pair.target = end_of(target);
        const std::vector<Pair>* out = outgoing(id);

        if (out == nullptr)
        {
            return EStatus::InvalidComponent;
        }

        const auto it = std::lower_bound(out->begin(), out->end(), pair, out_less);

        if (it == out->end() || !pair_eq(*it, pair))
        {
            return EStatus::NotFound;
        }

        erase_pair(id, pair);
        return EStatus::Ok;
    }

    bool RelationStore::has(std::uint16_t id, Entity source, Entity target) const
    {
        const std::vector<Pair>* out = outgoing(id);

        if (out == nullptr)
        {
            return false;
        }

        Pair pair;
        pair.source = end_of(source);
        pair.target = end_of(target);
        const auto it = std::lower_bound(out->begin(), out->end(), pair, out_less);
        return it != out->end() && pair_eq(*it, pair);
    }

    Entity RelationStore::first_target(std::uint16_t id, Entity source) const
    {
        const std::vector<Pair>* out = outgoing(id);

        if (out == nullptr)
        {
            return kNullEntity;
        }

        Pair probe;
        probe.source = end_of(source);
        const auto it = std::lower_bound(out->begin(), out->end(), probe, out_less);

        if (it == out->end() || !end_eq(it->source, probe.source))
        {
            return kNullEntity;
        }

        return entity_of(it->target);
    }

    std::size_t RelationStore::pair_count() const
    {
        std::size_t n = 0;

        for (const std::vector<Pair>& column : outgoing_)
        {
            n += column.size();
        }

        return n;
    }

    bool RelationStore::empty() const
    {
        return pair_count() == 0;
    }

    void RelationStore::each_pairs(std::uint16_t id,
                                   void* user,
                                   void (*fn)(void*, Entity, Entity)) const
    {
        const std::vector<Pair>* out = outgoing(id);

        if (out == nullptr || fn == nullptr)
        {
            return;
        }

        for (const Pair& pair : *out)
        {
            fn(user, entity_of(pair.source), entity_of(pair.target));
        }
    }

    void RelationStore::each_from(std::uint16_t id,
                                  Entity source,
                                  void* user,
                                  void (*fn)(void*, Entity)) const
    {
        const std::vector<Pair>* out = outgoing(id);

        if (out == nullptr || fn == nullptr)
        {
            return;
        }

        Pair probe;
        probe.source = end_of(source);
        auto it = std::lower_bound(out->begin(), out->end(), probe, out_less);

        while (it != out->end() && end_eq(it->source, probe.source))
        {
            fn(user, entity_of(it->target));
            ++it;
        }
    }

    void RelationStore::each_to(std::uint16_t id,
                                Entity target,
                                void* user,
                                void (*fn)(void*, Entity)) const
    {
        const std::vector<Pair>* in = incoming(id);

        if (in == nullptr || fn == nullptr)
        {
            return;
        }

        Pair probe;
        probe.target = end_of(target);
        auto it = std::lower_bound(in->begin(), in->end(), probe, in_less);

        while (it != in->end() && end_eq(it->target, probe.target))
        {
            fn(user, entity_of(it->source));
            ++it;
        }
    }

    void RelationStore::each_added(std::uint16_t id,
                                   void* user,
                                   void (*fn)(void*, Entity, Entity)) const
    {
        if (id >= added_.size() || fn == nullptr)
        {
            return;
        }

        for (const Pair& pair : added_[id])
        {
            if (has(id, entity_of(pair.source), entity_of(pair.target)))
            {
                fn(user, entity_of(pair.source), entity_of(pair.target));
            }
        }
    }

    void RelationStore::each_changed(std::uint16_t id,
                                     void* user,
                                     void (*fn)(void*, Entity, Entity)) const
    {
        if (id >= changed_.size() || fn == nullptr)
        {
            return;
        }

        for (const Pair& pair : changed_[id])
        {
            if (has(id, entity_of(pair.source), entity_of(pair.target)))
            {
                fn(user, entity_of(pair.source), entity_of(pair.target));
            }
        }
    }

    void RelationStore::visit_pairs(void* user,
                                    void (*fn)(void*, std::uint16_t, Entity, Entity)) const
    {
        if (fn == nullptr)
        {
            return;
        }

        for (std::uint16_t id = 0; id < outgoing_.size(); ++id)
        {
            for (const Pair& pair : outgoing_[id])
            {
                fn(user, id, entity_of(pair.source), entity_of(pair.target));
            }
        }
    }

    void RelationStore::collect_dependents(Entity target, std::vector<Entity>& out) const
    {
        out.clear();
        const End want = end_of(target);

        for (std::uint16_t id = 0; id < types_.size(); ++id)
        {
            if (types_[id].cleanup != ERelationCleanup::DestroySource)
            {
                continue;
            }

            const std::vector<Pair>* in = incoming(id);

            if (in == nullptr)
            {
                continue;
            }

            Pair probe;
            probe.target = want;
            auto it = std::lower_bound(in->begin(), in->end(), probe, in_less);

            while (it != in->end() && end_eq(it->target, want))
            {
                out.push_back(entity_of(it->source));
                ++it;
            }
        }
    }

    bool RelationStore::next_touch(Entity entity, Touch& out) const
    {
        const End want = end_of(entity);
        const std::uint16_t n = static_cast<std::uint16_t>(outgoing_.size());

        for (std::uint16_t id = 0; id < n; ++id)
        {
            const std::vector<Pair>* column = outgoing(id);

            if (column != nullptr)
            {
                Pair probe;
                probe.source = want;
                const auto it = std::lower_bound(column->begin(), column->end(), probe, out_less);

                if (it != column->end() && end_eq(it->source, want))
                {
                    out.relation = id;
                    out.source = entity_of(it->source);
                    out.target = entity_of(it->target);
                    return true;
                }
            }

            const std::vector<Pair>* inbound = incoming(id);

            if (inbound == nullptr)
            {
                continue;
            }

            Pair probe;
            probe.target = want;
            auto it = std::lower_bound(inbound->begin(), inbound->end(), probe, in_less);

            while (it != inbound->end() && end_eq(it->target, want))
            {
                if (!end_eq(it->source, want))
                {
                    out.relation = id;
                    out.source = entity_of(it->source);
                    out.target = entity_of(it->target);
                    return true;
                }

                ++it;
            }
        }

        return false;
    }

    EStatus RelationStore::unlink(const Touch& touch)
    {
        return remove(touch.relation, touch.source, touch.target);
    }

    bool RelationStore::cascade_contains(EntityIndex index) const
    {
        return std::find(cascade_.begin(), cascade_.end(), index) != cascade_.end();
    }

    void RelationStore::cascade_push(EntityIndex index)
    {
        cascade_.push_back(index);
    }

    void RelationStore::cascade_pop()
    {
        if (!cascade_.empty())
        {
            cascade_.pop_back();
        }
    }

    void RelationStore::clear_marks()
    {
        for (std::vector<Pair>& marks : added_)
        {
            marks.clear();
        }

        for (std::vector<Pair>& marks : changed_)
        {
            marks.clear();
        }
    }
} // namespace ecs::detail
