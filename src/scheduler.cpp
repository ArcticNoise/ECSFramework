#include "scheduler.hpp"

#include <algorithm>
#include <cstdint>
#include <string_view>

namespace
{
    using ecs::SystemId;
    using ecs::detail::AccessId;
    using ecs::detail::is_message_access;
    using ecs::detail::kArrayAccessBase;
    using ecs::detail::kMessageAccessBase;
    using ecs::detail::kRelationAccessBase;

    std::string format_cycle(const std::vector<SystemId>& cycle,
                             const std::vector<const char*>& names)
    {
        if (cycle.empty())
        {
            return {};
        }

        std::size_t start = 0;

        for (std::size_t i = 1; i < cycle.size(); ++i)
        {
            const std::string_view a{names[cycle[i]] != nullptr ? names[cycle[i]] : ""};
            const std::string_view b{names[cycle[start]] != nullptr ? names[cycle[start]] : ""};

            if (a < b)
            {
                start = i;
            }
        }

        std::string out;

        for (std::size_t k = 0; k <= cycle.size(); ++k)
        {
            if (k != 0)
            {
                out += " -> ";
            }

            const std::size_t i = (start + k) % cycle.size();
            const char* name = names[cycle[i]];
            out += name != nullptr ? name : "";
        }

        return out;
    }

    bool find_cycle(const std::vector<char>& active,
                    const std::vector<std::vector<SystemId>>& adj,
                    const std::vector<const char*>& names,
                    std::string& out)
    {
        const std::size_t n = active.size();
        std::vector<std::uint8_t> color(n, 0);
        std::vector<int> parent(n, -1);
        std::vector<std::size_t> next_edge(n, 0);
        std::vector<SystemId> stack;
        std::vector<SystemId> cycle;

        for (std::size_t start = 0; start < n && cycle.empty(); ++start)
        {
            if (!active[start] || color[start] != 0)
            {
                continue;
            }

            const auto start_id = static_cast<SystemId>(start);
            stack.push_back(start_id);
            color[start] = 1;

            while (!stack.empty() && cycle.empty())
            {
                const SystemId u = stack.back();
                bool pushed = false;

                while (next_edge[u] < adj[u].size())
                {
                    const SystemId v = adj[u][next_edge[u]++];

                    if (v >= n || !active[v])
                    {
                        continue;
                    }

                    if (color[v] == 1)
                    {
                        cycle.push_back(u);
                        SystemId x = u;

                        while (x != v)
                        {
                            x = static_cast<SystemId>(parent[x]);
                            cycle.push_back(x);
                        }

                        std::reverse(cycle.begin(), cycle.end());
                        break;
                    }

                    if (color[v] == 0)
                    {
                        parent[v] = static_cast<int>(u);
                        color[v] = 1;
                        stack.push_back(v);
                        pushed = true;
                        break;
                    }
                }

                if (cycle.empty() && !pushed)
                {
                    color[u] = 2;
                    stack.pop_back();
                }
            }
        }

        if (cycle.empty())
        {
            return false;
        }

        out = format_cycle(cycle, names);
        return true;
    }

    bool has_path(SystemId from,
                  SystemId to,
                  const std::vector<std::vector<SystemId>>& adj,
                  const std::vector<char>& active)
    {
        if (from == to)
        {
            return true;
        }

        const std::size_t n = active.size();
        std::vector<char> seen(n, 0);
        std::vector<SystemId> stack;
        stack.push_back(from);
        seen[from] = 1;

        while (!stack.empty())
        {
            const SystemId u = stack.back();
            stack.pop_back();

            if (u >= adj.size())
            {
                continue;
            }

            for (SystemId v : adj[u])
            {
                if (v >= n || !active[v] || seen[v] != 0)
                {
                    continue;
                }

                if (v == to)
                {
                    return true;
                }

                seen[v] = 1;
                stack.push_back(v);
            }
        }

        return false;
    }

    bool contains_id(const std::vector<AccessId>& ids, AccessId id)
    {
        return std::binary_search(ids.begin(), ids.end(), id);
    }

    const char* access_name(AccessId id,
                            const std::vector<const char*>& component_names,
                            const std::vector<const char*>& relation_names,
                            const std::vector<const char*>& message_names,
                            const std::vector<const char*>& array_names)
    {
        if (id >= kArrayAccessBase)
        {
            const AccessId array = id - kArrayAccessBase;

            if (array < array_names.size() && array_names[array] != nullptr)
            {
                return array_names[array];
            }

            return "";
        }

        if (id >= kMessageAccessBase)
        {
            const AccessId message = id - kMessageAccessBase;

            if (message < message_names.size() && message_names[message] != nullptr)
            {
                return message_names[message];
            }

            return "";
        }

        if (id >= kRelationAccessBase)
        {
            const AccessId relation = id - kRelationAccessBase;

            if (relation < relation_names.size() && relation_names[relation] != nullptr)
            {
                return relation_names[relation];
            }

            return "";
        }

        if (id < component_names.size() && component_names[id] != nullptr)
        {
            return component_names[id];
        }

        return "";
    }

    bool conflicts_on(const std::vector<AccessId>& aw,
                      const std::vector<AccessId>& ar,
                      const std::vector<AccessId>& bw,
                      const std::vector<AccessId>& br,
                      AccessId& out)
    {
        bool found = false;
        AccessId best = 0;
        auto consider = [&](AccessId id)
        {
            if (!found || id < best)
            {
                best = id;
                found = true;
            }
        };

        for (AccessId w : aw)
        {
            if (contains_id(br, w) || (!is_message_access(w) && contains_id(bw, w)))
            {
                consider(w);
            }
        }

        for (AccessId w : bw)
        {
            if (contains_id(ar, w) || (!is_message_access(w) && contains_id(aw, w)))
            {
                consider(w);
            }
        }

        if (found)
        {
            out = best;
        }

        return found;
    }

    bool systems_conflict(const std::vector<std::vector<AccessId>>& writes,
                          const std::vector<std::vector<AccessId>>& reads,
                          SystemId a,
                          SystemId b)
    {
        AccessId unused = 0;
        return conflicts_on(writes[a], reads[a], writes[b], reads[b], unused);
    }

    bool pairwise_conflict_free(const std::vector<SystemId>& ids,
                                const std::vector<std::vector<AccessId>>& writes,
                                const std::vector<std::vector<AccessId>>& reads)
    {
        for (std::size_t i = 0; i < ids.size(); ++i)
        {
            for (std::size_t j = i + 1; j < ids.size(); ++j)
            {
                if (systems_conflict(writes, reads, ids[i], ids[j]))
                {
                    return false;
                }
            }
        }

        return true;
    }

    void sort_unique_ids(std::vector<SystemId>& ids)
    {
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    }
} // namespace

namespace ecs::detail
{
    EStatus Scheduler::bake(std::vector<ScheduleEntry> entries,
                            bool strict_unspecified_conflicts,
                            const std::vector<const char*>& component_names,
                            const std::vector<const char*>& relation_names,
                            const std::vector<const char*>& message_names,
                            const std::vector<const char*>& array_names)
    {
        last_error_.clear();
        order_.clear();
        waves_.clear();

        const std::size_t n = entries.size();

        if (n == 0)
        {
            return EStatus::Ok;
        }

        std::vector<EPhase> phases(n, EPhase::Update);
        std::vector<std::size_t> indices(n, 0);
        std::vector<const char*> names(n, "");
        std::vector<std::vector<SystemId>> deps(n);
        std::vector<std::vector<AccessId>> writes(n);
        std::vector<std::vector<AccessId>> reads(n);
        std::vector<char> seen(n, 0);

        for (ScheduleEntry& e : entries)
        {
            if (e.id >= n || seen[e.id] != 0)
            {
                return EStatus::Internal;
            }

            seen[e.id] = 1;
            phases[e.id] = e.phase;
            indices[e.id] = e.index;
            names[e.id] = e.name != nullptr ? e.name : "";
            std::sort(e.depends_on.begin(), e.depends_on.end());
            e.depends_on.erase(std::unique(e.depends_on.begin(), e.depends_on.end()),
                               e.depends_on.end());
            deps[e.id] = std::move(e.depends_on);
            std::sort(e.writes.begin(), e.writes.end());
            e.writes.erase(std::unique(e.writes.begin(), e.writes.end()), e.writes.end());
            std::sort(e.reads.begin(), e.reads.end());
            e.reads.erase(std::unique(e.reads.begin(), e.reads.end()), e.reads.end());
            writes[e.id] = std::move(e.writes);
            reads[e.id] = std::move(e.reads);
        }

        for (std::size_t i = 0; i < n; ++i)
        {
            const auto id = static_cast<SystemId>(i);

            for (SystemId dep : deps[id])
            {
                if (dep >= n)
                {
                    return EStatus::Internal;
                }

                if (static_cast<std::uint8_t>(phases[dep]) > static_cast<std::uint8_t>(phases[id]))
                {
                    last_error_ = format_cycle({id, dep}, names);
                    return EStatus::CycleDetected;
                }
            }
        }

        std::vector<std::vector<SystemId>> adj(n);

        for (std::size_t i = 0; i < n; ++i)
        {
            const auto id = static_cast<SystemId>(i);

            for (SystemId dep : deps[id])
            {
                if (phases[dep] == phases[id])
                {
                    adj[dep].push_back(id);
                }
            }
        }

        for (std::vector<SystemId>& list : adj)
        {
            sort_unique_ids(list);
        }

        for (std::uint8_t p = 0; p < 3; ++p)
        {
            std::vector<char> in_phase(n, 0);

            for (std::size_t i = 0; i < n; ++i)
            {
                if (static_cast<std::uint8_t>(phases[i]) == p)
                {
                    in_phase[i] = 1;
                }
            }

            for (std::size_t i = 0; i < n; ++i)
            {
                if (!in_phase[i])
                {
                    continue;
                }

                for (std::size_t j = i + 1; j < n; ++j)
                {
                    if (!in_phase[j])
                    {
                        continue;
                    }

                    AccessId access = 0;

                    if (!conflicts_on(writes[i], reads[i], writes[j], reads[j], access))
                    {
                        continue;
                    }

                    const auto lo = static_cast<SystemId>(i);
                    const auto hi = static_cast<SystemId>(j);

                    if (has_path(lo, hi, adj, in_phase) || has_path(hi, lo, adj, in_phase))
                    {
                        continue;
                    }

                    if (strict_unspecified_conflicts)
                    {
                        const char* a = names[lo] != nullptr ? names[lo] : "";
                        const char* b = names[hi] != nullptr ? names[hi] : "";
                        const char* c = access_name(access,
                                                    component_names,
                                                    relation_names,
                                                    message_names,
                                                    array_names);
                        last_error_ = std::string(a) + " and " + b + " conflict on " + c;
                        return EStatus::AccessConflict;
                    }

                    adj[lo].push_back(hi);
                }
            }
        }

        for (std::vector<SystemId>& list : adj)
        {
            sort_unique_ids(list);
        }

        std::vector<ScheduleEntry> order;
        order.reserve(n);
        std::vector<ScheduleWave> waves;

        auto make_entry = [&](SystemId u)
        {
            ScheduleEntry out;
            out.id = u;
            out.phase = phases[u];
            out.index = indices[u];
            out.name = names[u];
            return out;
        };

        for (std::uint8_t p = 0; p < 3; ++p)
        {
            std::vector<char> in_phase(n, 0);
            std::vector<int> indeg(n, 0);
            std::size_t count = 0;

            for (std::size_t i = 0; i < n; ++i)
            {
                if (static_cast<std::uint8_t>(phases[i]) != p)
                {
                    continue;
                }

                in_phase[i] = 1;
                ++count;
            }

            if (count == 0)
            {
                continue;
            }

            for (std::size_t i = 0; i < n; ++i)
            {
                if (!in_phase[i])
                {
                    continue;
                }

                for (SystemId v : adj[i])
                {
                    if (in_phase[v])
                    {
                        ++indeg[v];
                    }
                }
            }

            std::vector<SystemId> ready;

            for (std::size_t i = 0; i < n; ++i)
            {
                if (in_phase[i] && indeg[i] == 0)
                {
                    ready.push_back(static_cast<SystemId>(i));
                }
            }

            std::vector<char> taken(n, 0);
            std::size_t processed = 0;

            while (!ready.empty())
            {
                std::vector<SystemId> wave_ids;

                if (pairwise_conflict_free(ready, writes, reads))
                {
                    wave_ids = std::move(ready);
                    ready.clear();
                }
                else
                {
                    std::vector<SystemId> rest;

                    for (SystemId id : ready)
                    {
                        bool ok = true;

                        for (SystemId taken_id : wave_ids)
                        {
                            if (systems_conflict(writes, reads, id, taken_id))
                            {
                                ok = false;
                                break;
                            }
                        }

                        if (ok)
                        {
                            wave_ids.push_back(id);
                        }
                        else
                        {
                            rest.push_back(id);
                        }
                    }

                    ready = std::move(rest);
                }

                ScheduleWave wave;
                wave.phase = static_cast<EPhase>(p);
                wave.systems.reserve(wave_ids.size());

                for (SystemId u : wave_ids)
                {
                    taken[u] = 1;
                    ++processed;
                    ScheduleEntry out = make_entry(u);
                    wave.systems.push_back(out);
                    order.push_back(out);

                    for (SystemId v : adj[u])
                    {
                        if (!in_phase[v] || taken[v] != 0)
                        {
                            continue;
                        }

                        --indeg[v];

                        if (indeg[v] == 0)
                        {
                            const auto it = std::lower_bound(ready.begin(), ready.end(), v);

                            if (it == ready.end() || *it != v)
                            {
                                ready.insert(it, v);
                            }
                        }
                    }
                }

                waves.push_back(std::move(wave));
            }

            if (processed != count)
            {
                std::vector<char> leftover(n, 0);

                for (std::size_t i = 0; i < n; ++i)
                {
                    if (in_phase[i] && taken[i] == 0)
                    {
                        leftover[i] = 1;
                    }
                }

                if (!find_cycle(leftover, adj, names, last_error_))
                {
                    last_error_.clear();
                }

                return EStatus::CycleDetected;
            }
        }

        order_ = std::move(order);
        waves_ = std::move(waves);
        return EStatus::Ok;
    }

    void Scheduler::clear()
    {
        order_.clear();
        waves_.clear();
        last_error_.clear();
    }
} // namespace ecs::detail
