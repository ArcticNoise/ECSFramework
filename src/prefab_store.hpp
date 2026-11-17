#pragma once

#include <ecs/ComponentTypeId.hpp>
#include <ecs/EStatus.hpp>
#include <ecs/PrefabId.hpp>

#include <cstdint>
#include <vector>

namespace ecs::detail
{
    class PrefabStore
    {
    public:
        struct ComponentBlob
        {
            ComponentTypeId type = 0;
            std::vector<std::byte> bytes;
        };

        struct RelationLink
        {
            std::uint16_t relation = 0;
            std::uint32_t target = 0;
            bool exclusive = false;
        };

        static constexpr std::uint32_t kMaxPrefabIndex = 1u << 20;

        [[nodiscard]] EStatus create_graph(PrefabId& out);
        [[nodiscard]] EStatus copy_graph(PrefabId source, PrefabId& out);
        [[nodiscard]] EStatus add_node(PrefabId member, PrefabId& out);
        [[nodiscard]] EStatus destroy_graph(PrefabId member);
        void release_all();
        [[nodiscard]] bool alive(PrefabId id) const;
        [[nodiscard]] bool graph_index_alive(std::uint32_t index) const;
        [[nodiscard]] bool node_index_alive(std::uint32_t index) const;
        [[nodiscard]] std::uint32_t graph_of(PrefabId id) const;
        [[nodiscard]] std::uint32_t node_count(PrefabId id) const;
        [[nodiscard]] PrefabId node_at(PrefabId id, std::uint32_t ordinal) const;
        [[nodiscard]] std::uint32_t ordinal_of(PrefabId id) const;

        [[nodiscard]] EStatus set_component(PrefabId id,
                                            ComponentTypeId type,
                                            const void* bytes,
                                            std::uint32_t size);
        [[nodiscard]] EStatus remove_component(PrefabId id, ComponentTypeId type);
        [[nodiscard]] EStatus add_relation(PrefabId source,
                                           PrefabId target,
                                           std::uint16_t relation,
                                           bool exclusive);

        void components_of(PrefabId id, std::vector<ComponentBlob>& out) const;
        void relations_of(PrefabId id, std::vector<RelationLink>& out) const;
        [[nodiscard]] std::uint32_t graph_count() const;

        struct SavedNode
        {
            std::uint32_t index = 0;
            std::uint32_t generation = 0;
            std::vector<ComponentBlob> components;
            std::vector<RelationLink> relations;
        };

        struct SavedGraph
        {
            std::uint32_t index = 0;
            std::uint32_t generation = 0;
            std::vector<SavedNode> nodes;
        };

        void export_graphs(std::vector<SavedGraph>& out) const;
        [[nodiscard]] EStatus import_graph(const SavedGraph& graph);

    private:
        struct Node
        {
            std::uint32_t generation = 1;
            bool alive = false;
            std::uint32_t graph = 0;
            std::vector<ComponentBlob> components;
            std::vector<RelationLink> relations;
        };

        struct Graph
        {
            std::uint32_t generation = 1;
            bool alive = false;
            std::vector<std::uint32_t> nodes;
        };

        [[nodiscard]] Node* node_mut(PrefabId id);
        [[nodiscard]] const Node* node_get(PrefabId id) const;
        [[nodiscard]] bool can_copy(std::uint32_t node_count) const;

        std::vector<Graph> graphs_;
        std::vector<Node> nodes_;
        std::vector<std::uint32_t> free_graphs_;
        std::vector<std::uint32_t> free_nodes_;
    };
} // namespace ecs::detail
