#include "prefab_store.hpp"

#include <algorithm>
#include <cstring>

namespace ecs::detail
{
    PrefabStore::Node* PrefabStore::node_mut(PrefabId id)
    {
        if (id.index == 0 || id.index >= nodes_.size())
        {
            return nullptr;
        }

        Node& node = nodes_[id.index];

        if (!node.alive || node.generation != id.generation)
        {
            return nullptr;
        }

        return &node;
    }

    const PrefabStore::Node* PrefabStore::node_get(PrefabId id) const
    {
        if (id.index == 0 || id.index >= nodes_.size())
        {
            return nullptr;
        }

        const Node& node = nodes_[id.index];

        if (!node.alive || node.generation != id.generation)
        {
            return nullptr;
        }

        return &node;
    }

    EStatus PrefabStore::create_graph(PrefabId& out)
    {
        out = {};

        if (graphs_.empty())
        {
            graphs_.emplace_back();
            nodes_.emplace_back();
        }

        if (free_graphs_.empty() && graphs_.size() >= kMaxPrefabIndex)
        {
            return EStatus::CapacityExceeded;
        }

        if (free_nodes_.empty() && nodes_.size() >= kMaxPrefabIndex)
        {
            return EStatus::CapacityExceeded;
        }

        std::uint32_t graph_index = 0;

        if (!free_graphs_.empty())
        {
            graph_index = free_graphs_.back();
            free_graphs_.pop_back();
        }
        else
        {
            graph_index = static_cast<std::uint32_t>(graphs_.size());
            graphs_.emplace_back();
        }

        std::uint32_t node_index = 0;

        if (!free_nodes_.empty())
        {
            node_index = free_nodes_.back();
            free_nodes_.pop_back();
        }
        else
        {
            node_index = static_cast<std::uint32_t>(nodes_.size());
            nodes_.emplace_back();
        }

        Graph& graph = graphs_[graph_index];
        graph.alive = true;
        graph.nodes.clear();
        graph.nodes.push_back(node_index);

        if (graph.generation == 0)
        {
            graph.generation = 1;
        }

        Node& node = nodes_[node_index];
        node.alive = true;
        node.graph = graph_index;
        node.components.clear();
        node.relations.clear();

        if (node.generation == 0)
        {
            node.generation = 1;
        }

        out = PrefabId{node_index, node.generation};
        return EStatus::Ok;
    }

    bool PrefabStore::can_copy(std::uint32_t node_count) const
    {
        if (node_count == 0 || graphs_.empty())
        {
            return false;
        }

        if (free_graphs_.empty() && graphs_.size() >= kMaxPrefabIndex)
        {
            return false;
        }

        if (static_cast<std::size_t>(node_count) <= free_nodes_.size())
        {
            return true;
        }

        const std::size_t need = static_cast<std::size_t>(node_count) - free_nodes_.size();

        if (nodes_.size() >= kMaxPrefabIndex)
        {
            return false;
        }

        return need <= static_cast<std::size_t>(kMaxPrefabIndex) - nodes_.size();
    }

    EStatus PrefabStore::copy_graph(PrefabId source, PrefabId& out)
    {
        out = {};
        const Node* existing = node_get(source);

        if (existing == nullptr || existing->graph >= graphs_.size() ||
            !graphs_[existing->graph].alive)
        {
            return EStatus::NotFound;
        }

        // Snapshot first: later inserts can reallocate graphs_ and nodes_.
        const std::vector<std::uint32_t> source_nodes = graphs_[existing->graph].nodes;
        const auto count = static_cast<std::uint32_t>(source_nodes.size());

        if (count == 0)
        {
            return EStatus::NotFound;
        }

        if (!can_copy(count))
        {
            return EStatus::CapacityExceeded;
        }

        PrefabId root{};
        EStatus status = create_graph(root);

        if (status != EStatus::Ok)
        {
            return status;
        }

        std::vector<std::uint32_t> copied;
        copied.reserve(count);
        copied.push_back(root.index);

        for (std::uint32_t i = 1; i < count; ++i)
        {
            PrefabId child{};
            status = add_node(root, child);

            if (status != EStatus::Ok)
            {
                static_cast<void>(destroy_graph(root));
                return status;
            }

            copied.push_back(child.index);
        }

        for (std::uint32_t i = 0; i < count; ++i)
        {
            const std::vector<ComponentBlob> components = nodes_[source_nodes[i]].components;
            const std::vector<RelationLink> relations = nodes_[source_nodes[i]].relations;
            Node& to = nodes_[copied[i]];
            to.components = components;
            to.relations.clear();
            to.relations.reserve(relations.size());

            for (const RelationLink& link : relations)
            {
                std::uint32_t ordinal = count;

                for (std::uint32_t j = 0; j < count; ++j)
                {
                    if (source_nodes[j] == link.target)
                    {
                        ordinal = j;
                        break;
                    }
                }

                if (ordinal == count)
                {
                    static_cast<void>(destroy_graph(root));
                    return EStatus::Internal;
                }

                RelationLink stored = link;
                stored.target = copied[ordinal];
                to.relations.push_back(stored);
            }
        }

        out = root;
        return EStatus::Ok;
    }

    EStatus PrefabStore::add_node(PrefabId member, PrefabId& out)
    {
        const Node* existing = node_get(member);

        if (existing == nullptr)
        {
            return EStatus::NotFound;
        }

        const std::uint32_t graph_index = existing->graph;

        if (free_nodes_.empty() && nodes_.size() >= kMaxPrefabIndex)
        {
            return EStatus::CapacityExceeded;
        }

        std::uint32_t node_index = 0;

        if (!free_nodes_.empty())
        {
            node_index = free_nodes_.back();
            free_nodes_.pop_back();
        }
        else
        {
            node_index = static_cast<std::uint32_t>(nodes_.size());
            nodes_.emplace_back();
        }

        Node& node = nodes_[node_index];
        node.alive = true;
        node.graph = graph_index;
        node.components.clear();
        node.relations.clear();

        if (node.generation == 0)
        {
            node.generation = 1;
        }

        graphs_[graph_index].nodes.push_back(node_index);
        out = PrefabId{node_index, node.generation};
        return EStatus::Ok;
    }

    EStatus PrefabStore::destroy_graph(PrefabId member)
    {
        const Node* existing = node_get(member);

        if (existing == nullptr)
        {
            return EStatus::NotFound;
        }

        const std::uint32_t graph_index = existing->graph;
        Graph& graph = graphs_[graph_index];

        for (std::uint32_t index : graph.nodes)
        {
            Node& node = nodes_[index];
            node.alive = false;
            node.components.clear();
            node.relations.clear();
            ++node.generation;

            if (node.generation == 0)
            {
                node.generation = 1;
            }

            free_nodes_.push_back(index);
        }

        graph.nodes.clear();
        graph.alive = false;
        ++graph.generation;

        if (graph.generation == 0)
        {
            graph.generation = 1;
        }

        free_graphs_.push_back(graph_index);
        return EStatus::Ok;
    }

    void PrefabStore::release_all()
    {
        std::vector<PrefabId> live;

        for (std::uint32_t graph_index = 0; graph_index < graphs_.size(); ++graph_index)
        {
            const Graph& graph = graphs_[graph_index];

            if (!graph.alive || graph.nodes.empty())
            {
                continue;
            }

            const std::uint32_t node_index = graph.nodes.front();

            if (node_index >= nodes_.size() || !nodes_[node_index].alive)
            {
                continue;
            }

            live.push_back(PrefabId{node_index, nodes_[node_index].generation});
        }

        for (PrefabId id : live)
        {
            static_cast<void>(destroy_graph(id));
        }
    }

    bool PrefabStore::alive(PrefabId id) const
    {
        return node_get(id) != nullptr;
    }

    std::uint32_t PrefabStore::graph_of(PrefabId id) const
    {
        const Node* node = node_get(id);
        return node == nullptr ? 0 : node->graph;
    }

    std::uint32_t PrefabStore::node_count(PrefabId id) const
    {
        const Node* node = node_get(id);

        if (node == nullptr || node->graph >= graphs_.size() || !graphs_[node->graph].alive)
        {
            return 0;
        }

        return static_cast<std::uint32_t>(graphs_[node->graph].nodes.size());
    }

    PrefabId PrefabStore::node_at(PrefabId id, std::uint32_t ordinal) const
    {
        const Node* node = node_get(id);

        if (node == nullptr || node->graph >= graphs_.size())
        {
            return kNullPrefab;
        }

        const Graph& graph = graphs_[node->graph];

        if (ordinal >= graph.nodes.size())
        {
            return kNullPrefab;
        }

        const std::uint32_t index = graph.nodes[ordinal];
        return PrefabId{index, nodes_[index].generation};
    }

    std::uint32_t PrefabStore::ordinal_of(PrefabId id) const
    {
        const Node* node = node_get(id);

        if (node == nullptr || node->graph >= graphs_.size())
        {
            return 0;
        }

        const Graph& graph = graphs_[node->graph];

        for (std::uint32_t i = 0; i < graph.nodes.size(); ++i)
        {
            if (graph.nodes[i] == id.index)
            {
                return i;
            }
        }

        return 0;
    }

    EStatus PrefabStore::set_component(PrefabId id,
                                       ComponentTypeId type,
                                       const void* bytes,
                                       std::uint32_t size)
    {
        Node* node = node_mut(id);

        if (node == nullptr)
        {
            return EStatus::NotFound;
        }

        for (ComponentBlob& blob : node->components)
        {
            if (blob.type == type)
            {
                blob.bytes.assign(size, std::byte{0});

                if (size != 0 && bytes != nullptr)
                {
                    std::memcpy(blob.bytes.data(), bytes, size);
                }

                return EStatus::Ok;
            }
        }

        ComponentBlob blob;
        blob.type = type;
        blob.bytes.assign(size, std::byte{0});

        if (size != 0 && bytes != nullptr)
        {
            std::memcpy(blob.bytes.data(), bytes, size);
        }

        node->components.push_back(std::move(blob));
        return EStatus::Ok;
    }

    EStatus PrefabStore::remove_component(PrefabId id, ComponentTypeId type)
    {
        Node* node = node_mut(id);

        if (node == nullptr)
        {
            return EStatus::NotFound;
        }

        const auto it = std::find_if(node->components.begin(),
                                     node->components.end(),
                                     [&](const ComponentBlob& blob)
                                     {
                                         return blob.type == type;
                                     });

        if (it == node->components.end())
        {
            return EStatus::NotFound;
        }

        node->components.erase(it);
        return EStatus::Ok;
    }

    EStatus PrefabStore::add_relation(PrefabId source,
                                      PrefabId target,
                                      std::uint16_t relation,
                                      bool exclusive)
    {
        Node* from = node_mut(source);
        const Node* to = node_get(target);

        if (from == nullptr || to == nullptr || from->graph != to->graph)
        {
            return EStatus::NotFound;
        }

        if (exclusive)
        {
            from->relations.erase(std::remove_if(from->relations.begin(),
                                                 from->relations.end(),
                                                 [&](const RelationLink& link)
                                                 {
                                                     return link.relation == relation &&
                                                            link.target != target.index;
                                                 }),
                                  from->relations.end());
        }

        for (const RelationLink& link : from->relations)
        {
            if (link.relation == relation && link.target == target.index)
            {
                return EStatus::AlreadyExists;
            }
        }

        RelationLink link;
        link.relation = relation;
        link.target = target.index;
        link.exclusive = exclusive;
        from->relations.push_back(link);
        return EStatus::Ok;
    }

    void PrefabStore::components_of(PrefabId id, std::vector<ComponentBlob>& out) const
    {
        out.clear();
        const Node* node = node_get(id);

        if (node == nullptr)
        {
            return;
        }

        out = node->components;
        std::sort(out.begin(),
                  out.end(),
                  [](const ComponentBlob& a, const ComponentBlob& b)
                  {
                      return a.type < b.type;
                  });
    }

    void PrefabStore::relations_of(PrefabId id, std::vector<RelationLink>& out) const
    {
        out.clear();
        const Node* node = node_get(id);

        if (node == nullptr)
        {
            return;
        }

        out = node->relations;
        std::sort(out.begin(),
                  out.end(),
                  [](const RelationLink& a, const RelationLink& b)
                  {
                      if (a.relation != b.relation)
                      {
                          return a.relation < b.relation;
                      }

                      return a.target < b.target;
                  });
    }

    std::uint32_t PrefabStore::graph_count() const
    {
        std::uint32_t count = 0;

        for (std::size_t i = 1; i < graphs_.size(); ++i)
        {
            if (graphs_[i].alive)
            {
                ++count;
            }
        }

        return count;
    }

    void PrefabStore::export_graphs(std::vector<SavedGraph>& out) const
    {
        out.clear();

        for (std::size_t i = 1; i < graphs_.size(); ++i)
        {
            if (!graphs_[i].alive)
            {
                continue;
            }

            SavedGraph saved;
            saved.index = static_cast<std::uint32_t>(i);
            saved.generation = graphs_[i].generation;

            for (std::uint32_t index : graphs_[i].nodes)
            {
                SavedNode node;
                node.index = index;
                node.generation = nodes_[index].generation;
                node.components = nodes_[index].components;
                node.relations = nodes_[index].relations;
                std::sort(node.components.begin(),
                          node.components.end(),
                          [](const ComponentBlob& a, const ComponentBlob& b)
                          {
                              return a.type < b.type;
                          });
                std::sort(node.relations.begin(),
                          node.relations.end(),
                          [](const RelationLink& a, const RelationLink& b)
                          {
                              if (a.relation != b.relation)
                              {
                                  return a.relation < b.relation;
                              }

                              return a.target < b.target;
                          });
                saved.nodes.push_back(std::move(node));
            }

            out.push_back(std::move(saved));
        }
    }

    bool PrefabStore::graph_index_alive(std::uint32_t index) const
    {
        return index < graphs_.size() && graphs_[index].alive;
    }

    bool PrefabStore::node_index_alive(std::uint32_t index) const
    {
        return index < nodes_.size() && nodes_[index].alive;
    }

    EStatus PrefabStore::import_graph(const SavedGraph& graph)
    {
        if (graph.index == 0 || graph.index >= kMaxPrefabIndex || graph.nodes.empty())
        {
            return EStatus::CorruptData;
        }

        if (graphs_.size() <= graph.index)
        {
            graphs_.resize(static_cast<std::size_t>(graph.index) + 1);
        }

        if (graphs_[graph.index].alive)
        {
            return EStatus::AlreadyExists;
        }

        Graph& slot = graphs_[graph.index];
        slot.alive = true;
        slot.generation = graph.generation == 0 ? 1 : graph.generation;
        slot.nodes.clear();

        for (const SavedNode& saved : graph.nodes)
        {
            if (saved.index == 0 || saved.index >= kMaxPrefabIndex)
            {
                return EStatus::CorruptData;
            }

            if (nodes_.size() <= saved.index)
            {
                nodes_.resize(static_cast<std::size_t>(saved.index) + 1);
            }

            if (nodes_[saved.index].alive)
            {
                return EStatus::AlreadyExists;
            }

            Node& node = nodes_[saved.index];
            node.alive = true;
            node.generation = saved.generation == 0 ? 1 : saved.generation;
            node.graph = graph.index;
            node.components = saved.components;
            node.relations = saved.relations;
            slot.nodes.push_back(saved.index);
        }

        free_graphs_.erase(std::remove(free_graphs_.begin(), free_graphs_.end(), graph.index),
                           free_graphs_.end());

        for (std::uint32_t index : slot.nodes)
        {
            free_nodes_.erase(std::remove(free_nodes_.begin(), free_nodes_.end(), index),
                              free_nodes_.end());
        }

        return EStatus::Ok;
    }
} // namespace ecs::detail
