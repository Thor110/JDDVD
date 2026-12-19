#pragma once
// Finding a way across the level's navigation graph (asura::NavGraph,
// NAV1). Ours: the original's path search is not in the export; this is a
// plain A* over the links, by straight-line distance between nodes.

#include "formats/asura/Navigation.hpp"

#include <array>
#include <cstddef>
#include <vector>

namespace jddvd::game {

// The node for a point (data space): one whose circle holds it and whose
// height is within 2.5 units, the closest in height; else the nearest
// node. -1 for an empty graph.
[[nodiscard]] int nearestNavNode(const asura::NavGraph& graph, const std::array<float, 3>& point);

// The nodes from `from` to `to`, both included; empty when there is no way
// (or either is not a node).
[[nodiscard]] std::vector<int> findNavPath(const asura::NavGraph& graph, int from, int to);

} // namespace jddvd::game
