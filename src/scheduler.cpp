#include "scheduler.hpp"

#include <algorithm>
#include <cstdint>
#include <string_view>

namespace ecs::detail {
namespace {

std::string format_cycle(const std::vector<SystemId>& cycle,
                         const std::vector<const char*>& names) {
    if (cycle.empty()) {
        return {};
    }

    std::size_t start = 0;
    for (std::size_t i = 1; i < cycle.size(); ++i) {
        const std::string_view a{names[cycle[i]] != nullptr ? names[cycle[i]] : ""};
        const std::string_view b{names[cycle[start]] != nullptr ? names[cycle[start]] : ""};
        if (a < b) {
            start = i;
        }
    }

    std::string out;
    for (std::size_t k = 0; k <= cycle.size(); ++k) {
        if (k != 0) {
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
                std::string& out) {
    const std::size_t n = active.size();
    std::vector<std::uint8_t> color(n, 0);
    std::vector<int> parent(n, -1);
    std::vector<std::size_t> next_edge(n, 0);
    std::vector<SystemId> stack;
    std::vector<SystemId> cycle;

    for (std::size_t start = 0; start < n && cycle.empty(); ++start) {
        if (!active[start] || color[start] != 0) {
            continue;
        }
        const auto start_id = static_cast<SystemId>(start);
        stack.push_back(start_id);
        color[start] = 1;
        while (!stack.empty() && cycle.empty()) {
            const SystemId u = stack.back();
            bool pushed = false;
            while (next_edge[u] < adj[u].size()) {
                const SystemId v = adj[u][next_edge[u]++];
                if (v >= n || !active[v]) {
                    continue;
                }
                if (color[v] == 1) {
                    cycle.push_back(u);
                    SystemId x = u;
                    while (x != v) {
                        x = static_cast<SystemId>(parent[x]);
                        cycle.push_back(x);
                    }
                    std::reverse(cycle.begin(), cycle.end());
                    break;
                }
                if (color[v] == 0) {
                    parent[v] = static_cast<int>(u);
                    color[v] = 1;
                    stack.push_back(v);
                    pushed = true;
                    break;
                }
            }
            if (cycle.empty() && !pushed) {
                color[u] = 2;
                stack.pop_back();
            }
        }
    }

    if (cycle.empty()) {
        return false;
    }
    out = format_cycle(cycle, names);
    return true;
}

} // namespace

Status Scheduler::bake(std::vector<ScheduleEntry> entries) {
    last_error_.clear();
    order_.clear();

    const std::size_t n = entries.size();
    if (n == 0) {
        return Status::Ok;
    }

    std::vector<Phase> phases(n, Phase::Update);
    std::vector<std::size_t> indices(n, 0);
    std::vector<const char*> names(n, "");
    std::vector<std::vector<SystemId>> deps(n);
    std::vector<char> seen(n, 0);

    for (ScheduleEntry& e : entries) {
        if (e.id >= n || seen[e.id] != 0) {
            return Status::Internal;
        }
        seen[e.id] = 1;
        phases[e.id] = e.phase;
        indices[e.id] = e.index;
        names[e.id] = e.name != nullptr ? e.name : "";
        std::sort(e.depends_on.begin(), e.depends_on.end());
        e.depends_on.erase(std::unique(e.depends_on.begin(), e.depends_on.end()),
                           e.depends_on.end());
        deps[e.id] = std::move(e.depends_on);
    }

    for (std::size_t i = 0; i < n; ++i) {
        const auto id = static_cast<SystemId>(i);
        for (SystemId dep : deps[id]) {
            if (dep >= n) {
                return Status::Internal;
            }
            if (static_cast<std::uint8_t>(phases[dep]) > static_cast<std::uint8_t>(phases[id])) {
                last_error_ = format_cycle({id, dep}, names);
                return Status::CycleDetected;
            }
        }
    }

    std::vector<std::vector<SystemId>> adj(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto id = static_cast<SystemId>(i);
        for (SystemId dep : deps[id]) {
            if (phases[dep] == phases[id]) {
                adj[dep].push_back(id);
            }
        }
    }
    for (std::vector<SystemId>& list : adj) {
        std::sort(list.begin(), list.end());
        list.erase(std::unique(list.begin(), list.end()), list.end());
    }

    std::vector<ScheduleEntry> order;
    order.reserve(n);

    for (std::uint8_t p = 0; p < 3; ++p) {
        std::vector<char> in_phase(n, 0);
        std::vector<int> indeg(n, 0);
        std::size_t count = 0;
        for (std::size_t i = 0; i < n; ++i) {
            if (static_cast<std::uint8_t>(phases[i]) != p) {
                continue;
            }
            in_phase[i] = 1;
            ++count;
        }
        if (count == 0) {
            continue;
        }

        for (std::size_t i = 0; i < n; ++i) {
            if (!in_phase[i]) {
                continue;
            }
            for (SystemId v : adj[i]) {
                if (in_phase[v]) {
                    ++indeg[v];
                }
            }
        }

        std::vector<SystemId> ready;
        for (std::size_t i = 0; i < n; ++i) {
            if (in_phase[i] && indeg[i] == 0) {
                ready.push_back(static_cast<SystemId>(i));
            }
        }

        std::vector<char> taken(n, 0);
        std::size_t processed = 0;
        while (!ready.empty()) {
            const SystemId u = ready.front();
            ready.erase(ready.begin());
            taken[u] = 1;
            ++processed;
            ScheduleEntry out;
            out.id = u;
            out.phase = phases[u];
            out.index = indices[u];
            out.name = names[u];
            order.push_back(out);
            for (SystemId v : adj[u]) {
                if (!in_phase[v] || taken[v] != 0) {
                    continue;
                }
                --indeg[v];
                if (indeg[v] == 0) {
                    const auto it = std::lower_bound(ready.begin(), ready.end(), v);
                    ready.insert(it, v);
                }
            }
        }

        if (processed != count) {
            std::vector<char> leftover(n, 0);
            for (std::size_t i = 0; i < n; ++i) {
                if (in_phase[i] && taken[i] == 0) {
                    leftover[i] = 1;
                }
            }
            if (!find_cycle(leftover, adj, names, last_error_)) {
                last_error_.clear();
            }
            return Status::CycleDetected;
        }
    }

    order_ = std::move(order);
    return Status::Ok;
}

void Scheduler::clear() {
    order_.clear();
    last_error_.clear();
}

} // namespace ecs::detail
