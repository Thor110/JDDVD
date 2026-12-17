#pragma once
// The textured level mesh: RSCF type 0 id 0, named "Env", one per level.
// Worked out from 64 KiB of DM_Block's Env (report 4); CONFIRMED on all 38
// levels in report 5. Objects match EMOD objects one to one; Env positions are
// world space (= EMOD vertex + EMOD pivot).
//
//   u32 objectCount              (= the level's EMOD object count)
//   u32 partCount
//   u32 groupCount               (= objectCount)
//   groupCount x {u32 partCount, u32 firstPart, u32 objectIndex}
//   partCount x {u32 indexCount, indexStart, material, vertexStart, vertexCount}
//                                (as multi-part meshes; starts restart per object,
//                                 strips joined with 2 indices; material 0..78, or 0xFFFFFFFF = none)
//   objectCount x {
//       u32 vertexCount, indexCount   (= the sums over the object's parts)
//       vertexCount x 36 bytes {f32 pos[3], f32 normal[3], u32 colour (B,G,R,A bytes), f32 uv[2]}
//       indexCount x u16              triangle strips, indices local to the object
//   }

#include "formats/asura/Mesh.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace jddvd::asura {

struct LevelVertex {
    std::array<float, 3> pos{}, normal{};
    std::uint32_t colour = 0xFFFFFFFF; // little-endian bytes B, G, R, A
    std::array<float, 2> uv{};
};

struct LevelObject {
    std::vector<MeshPart> parts;
    std::vector<LevelVertex> vertices;
    std::vector<std::uint16_t> indices;
    bool partIndicesRelative = false;
    bool paddedIndices = false; // an odd index count was followed by 2 padding bytes

    struct Triangle { std::array<std::uint32_t, 3> v; std::uint32_t material; };
    [[nodiscard]] std::vector<Triangle> triangles() const;
};

struct LevelGroup { std::uint32_t partCount = 0, firstPart = 0, objectIndex = 0; };

struct LevelMesh {
    std::vector<LevelGroup> groups;
    std::vector<LevelObject> objects;
    std::uint32_t maxMaterial = 0; // highest material other than kNoMaterial
};

constexpr std::uint32_t kResourceIdLevelMesh = 0;
constexpr std::uint32_t kNoMaterial = 0xFFFFFFFF; // parts drawn without a texture (seen in 22 of 38 levels)

// Throws ParseError unless the payload is consumed exactly.
LevelMesh decodeLevelMesh(std::span<const std::byte> data);

} // namespace jddvd::asura
