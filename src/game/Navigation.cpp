#include "game/Navigation.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <utility>

namespace jddvd::game {

namespace {
float distance(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
} // namespace

int nearestNavNode(const asura::NavGraph& graph, const std::array<float, 3>& p) {
    int inside = -1, nearest = -1;
    float bestDy = std::numeric_limits<float>::max(), bestD = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
        const auto& n = graph.nodes[i];
        const float dx = p[0] - n.position[0], dz = p[2] - n.position[2];
        const float dy = std::fabs(p[1] - n.position[1]);
        if (dx * dx + dz * dz <= n.radius * n.radius && dy < 2.5f && dy < bestDy) {
            bestDy = dy;
            inside = static_cast<int>(i);
        }
        const float d = distance(p, n.position);
        if (d < bestD) {
            bestD = d;
            nearest = static_cast<int>(i);
        }
    }
    return inside >= 0 ? inside : nearest;
}

std::vector<int> findNavPath(const asura::NavGraph& graph, int from, int to) {
    const auto n = graph.nodes.size();
    if (from < 0 || to < 0 || static_cast<std::size_t>(from) >= n || static_cast<std::size_t>(to) >= n) return {};
    const auto goal = graph.nodes[static_cast<std::size_t>(to)].position;
    std::vector<float> cost(n, std::numeric_limits<float>::max());
    std::vector<int> came(n, -1);
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
    cost[static_cast<std::size_t>(from)] = 0;
    open.push({distance(graph.nodes[static_cast<std::size_t>(from)].position, goal), from});
    while (!open.empty()) {
        const auto [f, at] = open.top();
        open.pop();
        const auto u = static_cast<std::size_t>(at);
        if (at == to) break;
        if (f - distance(graph.nodes[u].position, goal) > cost[u] + 1e-3f) continue; // stale
        for (const auto& l : graph.nodes[u].links) {
            if (l.node >= n) continue;
            const float c = cost[u] + distance(graph.nodes[u].position, graph.nodes[l.node].position);
            if (c < cost[l.node]) {
                cost[l.node] = c;
                came[l.node] = at;
                open.push({c + distance(graph.nodes[l.node].position, goal), l.node});
            }
        }
    }
    if (from != to && came[static_cast<std::size_t>(to)] < 0) return {};
    std::vector<int> path{to};
    while (path.back() != from) path.push_back(came[static_cast<std::size_t>(path.back())]);
    std::reverse(path.begin(), path.end());
    return path;
}

} // namespace jddvd::game
