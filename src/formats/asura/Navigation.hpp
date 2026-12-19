#pragma once
// NAV1 (versions 4..8; the game's 38 chunks are all v8): the level's
// navigation graph for the AI, read by 0x439420 (chunk tag 0x3156414E, in
// the level loader's tag switch). Our reading of that reader, in our words:
//
//   u32 nodeCount, u32 recordCount
//   nodeCount x 0x24-byte nodes:     f32 x, y, z (data space), f32 radius,
//                                     u32 (a pointer, 0 in the file),
//                                     u32 linkCount, u32 (pointer, 0),
//                                     u32 listCount, u32 flags
//                                     (v4 has 0x20-byte nodes, no flags)
//   recordCount x 0x14 bytes         (meaning not traced)
//   v8: u32 totalLinks, u32 totalList (the two pools' sizes)
//   per node: linkCount x 8 bytes {u16 node, u16 b, u32 c}
//             (v4/v5: u16 b is not stored: {u16 node, u16 pad, u32 c}
//             with b set to 0), then listCount x u16
//   v7, v8 and nodes: 0x18 bytes, then (nodeCount - 1) x 12 bytes (a
//             tree over the nodes; v4..v6 store 0x18 + (n - 1) x 0x20
//             that the loader skips)
//
// What b, c, the u16 lists, the flags and the tree mean is not traced: the
// link's node is the neighbour (inferred from the graph being symmetric
// in the report).

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace jddvd::asura {

struct NavLink {
    std::uint16_t node = 0;
    std::uint16_t b = 0;
    std::uint32_t c = 0;
};

struct NavNode {
    std::array<float, 3> position{}; // data space
    float radius = 0;
    std::uint32_t flags = 0;
    std::vector<NavLink> links;
    std::vector<std::uint16_t> list;
};

struct NavGraph {
    std::uint32_t version = 0;
    std::uint32_t recordCount = 0;
    std::vector<NavNode> nodes;
    std::vector<std::array<std::uint32_t, 5>> records;
    std::array<std::uint32_t, 6> treeHeader{};
    std::vector<std::array<std::uint32_t, 3>> tree;
    std::size_t badLinks = 0; // links whose node is not one of the graph's
};

// Throws ParseError for versions outside 4..8, counts that run past the
// payload, or bytes left over.
NavGraph decodeNAV1(std::uint32_t version, std::span<const std::byte> payload);

} // namespace jddvd::asura
