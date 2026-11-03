#include "relation_store.hpp"

#include <algorithm>
#include <string_view>

namespace ecs::detail
{
    RelationStore::End RelationStore::end_of(Entity entity)
    {
        return End{entity.index, entity.generation};
    }

    Entity RelationStore::entity_of(End end)
    {
        return Entity{end.index, end.generation};
    }

    bool RelationStore::end_less(End a, End b)
    {
        return a.index < b.index || (a.index == b.index && a.generation < b.generation);
    }

    bool RelationStore::end_eq(End a, End b)
    {
        return a.index == b.index && a.generation == b.generation;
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
        types_.push_back(std::move(type));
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
        if (id < types_.size())
        {
            types_[id].track_added = 1;
        }
    }

    void RelationStore::set_track_changed(std::uint16_t id)
    {
        if (id < types_.size())
        {
            types_[id].track_changed = 1;
        }
    }

    void RelationStore::grow(Type& type, EntityIndex index)
    {
        if (type.outgoing.size() <= index)
        {
            type.outgoing.resize(static_cast<std::size_t>(index) + 1);
            type.incoming.resize(static_cast<std::size_t>(index) + 1);
        }
    }

    int RelationStore::find_out(const Type& type, Entity source, Entity target) const
    {
        if (source.index >= type.outgoing.size())
        {
            return -1;
        }

        const std::vector<Link>& links = type.outgoing[source.index].links;

        for (std::uint32_t i = 0; i < links.size(); ++i)
        {
            if (links[i].index == target.index && links[i].generation == target.generation)
            {
                return static_cast<int>(i);
            }
        }

        return -1;
    }

    void RelationStore::swap_pop(std::vector<Link>& bucket,
                                 std::uint32_t slot,
                                 std::vector<Bucket>& mirror)
    {
        const std::uint32_t last = static_cast<std::uint32_t>(bucket.size() - 1);

        if (slot != last)
        {
            bucket[slot] = bucket[last];
            Link& moved = bucket[slot];
            mirror[moved.index].links[moved.mirror].mirror = slot;
        }

        bucket.pop_back();
    }

    void RelationStore::erase_out_slot(Type& type, EntityIndex source, std::uint32_t slot)
    {
        std::vector<Link>& outgoing = type.outgoing[source].links;
        const Link gone = outgoing[slot];
        swap_pop(type.incoming[gone.index].links, gone.mirror, type.outgoing);
        std::vector<Link>& again = type.outgoing[source].links;
        std::uint32_t use = slot;

        if (use >= again.size() || again[use].index != gone.index ||
            again[use].generation != gone.generation)
        {
            use = static_cast<std::uint32_t>(again.size());

            for (std::uint32_t i = 0; i < again.size(); ++i)
            {
                if (again[i].index == gone.index && again[i].generation == gone.generation)
                {
                    use = i;
                    break;
                }
            }
        }

        if (use < again.size())
        {
            swap_pop(again, use, type.incoming);
        }
    }

    void RelationStore::note_added(Type& type, Entity source, Entity target)
    {
        if (type.track_added == 0)
        {
            return;
        }

        type.added.push_back(Pair{end_of(source), end_of(target)});
    }

    void RelationStore::note_changed(Type& type, Entity source, Entity target)
    {
        if (type.track_changed == 0)
        {
            return;
        }

        type.changed.push_back(Pair{end_of(source), end_of(target)});
    }

    RelationStore::AddOutcome RelationStore::add(std::uint16_t id, Entity source, Entity target)
    {
        AddOutcome outcome;

        if (!built_ || id >= types_.size())
        {
            outcome.status = EStatus::InvalidComponent;
            return outcome;
        }

        Type& type = types_[id];
        grow(type, source.index);
        grow(type, target.index);

        if (find_out(type, source, target) >= 0)
        {
            outcome.status = EStatus::AlreadyExists;
            return outcome;
        }

        if (exclusive_at(id) && source.index < type.outgoing.size())
        {
            std::vector<Link> previous = type.outgoing[source.index].links;

            for (const Link& link : previous)
            {
                if (link.index == target.index && link.generation == target.generation)
                {
                    continue;
                }

                outcome.replaced = true;
                outcome.previous = Entity{link.index, link.generation};
                const int slot = find_out(type, source, outcome.previous);

                if (slot >= 0)
                {
                    erase_out_slot(type, source.index, static_cast<std::uint32_t>(slot));
                }
            }
        }

        const std::uint32_t out_slot =
            static_cast<std::uint32_t>(type.outgoing[source.index].links.size());
        const std::uint32_t in_slot =
            static_cast<std::uint32_t>(type.incoming[target.index].links.size());
        type.outgoing[source.index].links.push_back(Link{target.index, target.generation, in_slot});
        type.incoming[target.index].links.push_back(
            Link{source.index, source.generation, out_slot});

        if (outcome.replaced)
        {
            note_changed(type, source, target);
        }
        else
        {
            note_added(type, source, target);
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

        Type& type = types_[id];
        const int slot = find_out(type, source, target);

        if (slot < 0)
        {
            return EStatus::NotFound;
        }

        erase_out_slot(type, source.index, static_cast<std::uint32_t>(slot));
        return EStatus::Ok;
    }

    bool RelationStore::has(std::uint16_t id, Entity source, Entity target) const
    {
        if (id >= types_.size())
        {
            return false;
        }

        return find_out(types_[id], source, target) >= 0;
    }

    Entity RelationStore::first_target(std::uint16_t id, Entity source) const
    {
        if (id >= types_.size() || source.index >= types_[id].outgoing.size())
        {
            return kNullEntity;
        }

        const std::vector<Link>& links = types_[id].outgoing[source.index].links;

        if (links.empty())
        {
            return kNullEntity;
        }

        Link best = links[0];

        for (const Link& link : links)
        {
            if (end_less(End{link.index, link.generation}, End{best.index, best.generation}))
            {
                best = link;
            }
        }

        return Entity{best.index, best.generation};
    }

    std::size_t RelationStore::pair_count() const
    {
        std::size_t n = 0;

        for (const Type& type : types_)
        {
            for (const Bucket& bucket : type.outgoing)
            {
                n += bucket.links.size();
            }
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
        if (id >= types_.size() || fn == nullptr)
        {
            return;
        }

        const Type& type = types_[id];

        for (EntityIndex index = 0; index < type.outgoing.size(); ++index)
        {
            std::vector<Link> links = type.outgoing[index].links;
            std::sort(links.begin(),
                      links.end(),
                      [](const Link& a, const Link& b)
                      {
                          return end_less(End{a.index, a.generation}, End{b.index, b.generation});
                      });

            for (const Link& link : links)
            {
                const Link& back = type.incoming[link.index].links[link.mirror];
                fn(user, Entity{back.index, back.generation}, Entity{link.index, link.generation});
            }
        }
    }

    void RelationStore::each_from(std::uint16_t id,
                                  Entity source,
                                  void* user,
                                  void (*fn)(void*, Entity)) const
    {
        if (id >= types_.size() || fn == nullptr || source.index >= types_[id].outgoing.size())
        {
            return;
        }

        std::vector<Link> links = types_[id].outgoing[source.index].links;
        std::sort(links.begin(),
                  links.end(),
                  [](const Link& a, const Link& b)
                  {
                      return end_less(End{a.index, a.generation}, End{b.index, b.generation});
                  });

        for (const Link& link : links)
        {
            if (link.generation == 0 && link.index == 0)
            {
                continue;
            }

            fn(user, Entity{link.index, link.generation});
        }
    }

    void RelationStore::each_to(std::uint16_t id,
                                Entity target,
                                void* user,
                                void (*fn)(void*, Entity)) const
    {
        if (id >= types_.size() || fn == nullptr || target.index >= types_[id].incoming.size())
        {
            return;
        }

        std::vector<Link> links = types_[id].incoming[target.index].links;
        std::sort(links.begin(),
                  links.end(),
                  [](const Link& a, const Link& b)
                  {
                      return end_less(End{a.index, a.generation}, End{b.index, b.generation});
                  });

        for (const Link& link : links)
        {
            if (link.index != target.index || link.generation != target.generation)
            {
                fn(user, Entity{link.index, link.generation});
            }
        }
    }

    void RelationStore::each_added(std::uint16_t id,
                                   void* user,
                                   void (*fn)(void*, Entity, Entity)) const
    {
        if (id >= types_.size() || fn == nullptr)
        {
            return;
        }

        std::vector<Pair> marks = types_[id].added;
        std::sort(marks.begin(),
                  marks.end(),
                  [](const Pair& a, const Pair& b)
                  {
                      if (!end_eq(a.source, b.source))
                      {
                          return end_less(a.source, b.source);
                      }

                      return end_less(a.target, b.target);
                  });
        marks.erase(std::unique(marks.begin(),
                                marks.end(),
                                [](const Pair& a, const Pair& b)
                                {
                                    return end_eq(a.source, b.source) && end_eq(a.target, b.target);
                                }),
                    marks.end());

        for (const Pair& pair : marks)
        {
            const Entity source = entity_of(pair.source);
            const Entity target = entity_of(pair.target);

            if (has(id, source, target))
            {
                fn(user, source, target);
            }
        }
    }

    void RelationStore::each_changed(std::uint16_t id,
                                     void* user,
                                     void (*fn)(void*, Entity, Entity)) const
    {
        if (id >= types_.size() || fn == nullptr)
        {
            return;
        }

        std::vector<Pair> marks = types_[id].changed;
        std::sort(marks.begin(),
                  marks.end(),
                  [](const Pair& a, const Pair& b)
                  {
                      if (!end_eq(a.source, b.source))
                      {
                          return end_less(a.source, b.source);
                      }

                      return end_less(a.target, b.target);
                  });
        marks.erase(std::unique(marks.begin(),
                                marks.end(),
                                [](const Pair& a, const Pair& b)
                                {
                                    return end_eq(a.source, b.source) && end_eq(a.target, b.target);
                                }),
                    marks.end());

        for (const Pair& pair : marks)
        {
            const Entity source = entity_of(pair.source);
            const Entity target = entity_of(pair.target);

            if (has(id, source, target))
            {
                fn(user, source, target);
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

        for (std::uint16_t id = 0; id < types_.size(); ++id)
        {
            const Type& type = types_[id];

            for (EntityIndex index = 0; index < type.outgoing.size(); ++index)
            {
                std::vector<Link> links = type.outgoing[index].links;
                std::sort(links.begin(),
                          links.end(),
                          [](const Link& a, const Link& b)
                          {
                              return end_less(End{a.index, a.generation},
                                              End{b.index, b.generation});
                          });

                for (const Link& link : links)
                {
                    const Link& back = type.incoming[link.index].links[link.mirror];
                    fn(user,
                       id,
                       Entity{back.index, back.generation},
                       Entity{link.index, link.generation});
                }
            }
        }
    }

    void RelationStore::collect_dependents(Entity target, std::vector<Entity>& out) const
    {
        out.clear();

        for (const Type& type : types_)
        {
            if (type.cleanup != ERelationCleanup::DestroySource ||
                target.index >= type.incoming.size())
            {
                continue;
            }

            std::vector<Link> links = type.incoming[target.index].links;
            std::sort(links.begin(),
                      links.end(),
                      [](const Link& a, const Link& b)
                      {
                          return end_less(End{a.index, a.generation}, End{b.index, b.generation});
                      });

            for (const Link& link : links)
            {
                if (link.index == target.index && link.generation == target.generation)
                {
                    continue;
                }

                out.push_back(Entity{link.index, link.generation});
            }
        }
    }

    void RelationStore::collect_touches(Entity entity, std::vector<Touch>& out) const
    {
        out.clear();

        for (std::uint16_t id = 0; id < types_.size(); ++id)
        {
            const Type& type = types_[id];

            if (entity.index < type.outgoing.size())
            {
                std::vector<Link> links = type.outgoing[entity.index].links;
                std::sort(links.begin(),
                          links.end(),
                          [](const Link& a, const Link& b)
                          {
                              return end_less(End{a.index, a.generation},
                                              End{b.index, b.generation});
                          });

                for (const Link& link : links)
                {
                    Touch touch;
                    touch.relation = id;
                    touch.source = entity;
                    touch.target = Entity{link.index, link.generation};
                    out.push_back(touch);
                }
            }

            if (entity.index >= type.incoming.size())
            {
                continue;
            }

            std::vector<Link> links = type.incoming[entity.index].links;
            std::sort(links.begin(),
                      links.end(),
                      [](const Link& a, const Link& b)
                      {
                          return end_less(End{a.index, a.generation}, End{b.index, b.generation});
                      });

            for (const Link& link : links)
            {
                if (link.index == entity.index && link.generation == entity.generation)
                {
                    continue;
                }

                Touch touch;
                touch.relation = id;
                touch.source = Entity{link.index, link.generation};
                touch.target = entity;
                out.push_back(touch);
            }
        }
    }

    bool RelationStore::next_touch(Entity entity, Touch& out) const
    {
        std::vector<Touch> touches;
        collect_touches(entity, touches);

        if (touches.empty())
        {
            return false;
        }

        out = touches.front();
        return true;
    }

    EStatus RelationStore::unlink(const Touch& touch)
    {
        return remove(touch.relation, touch.source, touch.target);
    }

    bool RelationStore::cascade_contains(EntityIndex index) const
    {
        return index < cascade_.size() && cascade_[index] != 0;
    }

    void RelationStore::cascade_mark(EntityIndex index)
    {
        if (cascade_.size() <= index)
        {
            cascade_.resize(static_cast<std::size_t>(index) + 1, 0);
        }

        cascade_[index] = 1;
    }

    void RelationStore::cascade_unmark(EntityIndex index)
    {
        if (index < cascade_.size())
        {
            cascade_[index] = 0;
        }
    }

    void RelationStore::clear_marks()
    {
        for (Type& type : types_)
        {
            type.added.clear();
            type.changed.clear();
        }
    }
} // namespace ecs::detail
