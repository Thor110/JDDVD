#pragma once
// Polygon soups used for level structure (EMOD) and per-mesh hit shapes (HSKN).
// Positions only: no normals or UVs, so this is collision/structure geometry,
// not the textured render mesh.
//
// Collision body (shared by EMOD v6 and HSKN v5; sizes checked EXACTLY on
// every object of the report samples):
//   u32 size                 bytes that follow, to the end of the body
//   u32 unknown              always 3 so far
//   u32 vertexCount, polyCount
//   u32 hasExtra             0/1: an extra u16 per polygon at the end
//   u32 boundsCount          always 1 so far
//   boundsCount x {u16 0, u16 0xFFFF, f32 minX, maxX, minY, maxY, minZ, maxZ, radius}
//   vertexCount x vec3
//   polyCount x u16[4]       polygon in winding (fan) order; [3] = 0xFFFF for a triangle
//   polyCount x u16          material / surface index
//   polyCount x u16          only when hasExtra
//   size == 20 + 32 * boundsCount + 12 * vertexCount + 10 * polyCount (+ 2 * polyCount)
//
// EMOD v6 (one per level):
//   u32 objectCount
//   objectCount x { cstring name (pad 4); [a second cstring on the first object
//                   of ar_01, meaning unknown]; f32 pivot[3]; u32 a, b, c; body }

// SHAP v0 (one per rigid mesh; both report samples match EXACTLY):
//   u32 meshHash             = the rigid mesh resource's hash (RSCF type 0 id 2)
//   u32 a, b                 3, 3 so far
//   u32 vertexCount, polyCount
//   u32 c, d                 0, 0 so far
//   bounds {u16, u16, f32 minX, maxX, minY, maxY, minZ, maxZ, radius}
//   vertexCount x vec3, polyCount x u16[4] (no materials)
//   char sourcePath[260]     e.g. "objects/weapons/lawgiver_shell.asr"
// SHPD v0: u32 meshHash, u32 0.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace jddvd { class BinaryReader; }

namespace jddvd::asura {

struct CollisionBounds {
    std::uint16_t a = 0, b = 0;
    std::array<float, 6> minMax{}; // minX, maxX, minY, maxY, minZ, maxZ
    float radius = 0;
};

struct CollisionMesh {
    std::uint32_t unknown = 0;
    std::vector<CollisionBounds> bounds;
    std::vector<std::array<float, 3>> vertices;
    std::vector<std::array<std::uint16_t, 4>> polygons;
    std::vector<std::uint16_t> materials, extra;

    [[nodiscard]] std::vector<std::array<std::uint32_t, 3>> triangles() const;
};

// Reads a body starting at its size field. Throws ParseError.
CollisionMesh readCollisionBody(BinaryReader& r);

struct EmodObject {
    std::string name, extraName;
    std::array<float, 3> pivot{};
    std::array<std::uint32_t, 3> fields{};
    CollisionMesh mesh;
};

struct Emod { std::vector<EmodObject> objects; };

// EMOD v6 payload; must be consumed exactly.
Emod decodeEMOD(std::span<const std::byte> payload);

struct Shape {
    std::uint32_t meshHash = 0;
    std::array<std::uint32_t, 4> fields{};
    std::string sourcePath;
    CollisionMesh mesh; // materials empty
};

// SHAP v0 payload; must be consumed exactly.
Shape decodeSHAP(std::span<const std::byte> payload);

} // namespace jddvd::asura
