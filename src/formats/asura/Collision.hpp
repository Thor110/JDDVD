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
//   u32 field4, field5       0/1 each; field4 + field5 = number of u16 arrays below
//   {u16 0, u16 0xFFFF, f32 minX, maxX, minY, maxY, minZ, maxZ, radius}   one bounds record
//   vertexCount x vec3
//   polyCount x u16[4]       polygon in winding (fan) order; [3] = 0xFFFF for a triangle
//   (field4 + field5) x polyCount x u16   per-polygon values (the first taken as material)
//   size == 20 + 32 + 12 * vertexCount + 8 * polyCount + 2 * (field4 + field5) * polyCount
// HSKN v3 uses a second layout (report 6, exact on "Bike Body": 11064 bytes):
//   u32 size, u32 0, vertexCount, polyCount, u32 nVec, u32 arrays
//   f32 minX, maxX, minY, maxY, minZ, maxZ, radius      (no u16 pair)
//   vertexCount x vec3, polyCount x {u16 a, b, c, material}, nVec x vec3, arrays x polyCount x u16
//   size == 20 + 28 + 12 * vertexCount + 8 * polyCount + 12 * nVec + 2 * arrays * polyCount
// readCollisionBody picks the layout whose size formula matches exactly.
//
// EMOD v6 (one per level; 29/38 levels decode in report 4, the rest fail
// part-way and the next report shows the failing object):
//   u32 objectCount
//   cstring levelName (pad 4)    e.g. "SP_00", "dm_01"
//   objectCount x { cstring name (pad 4); f32 pivot[3]; u32 a, b, c; body }

// SHAP v0 (one per rigid mesh; 339/811 fit with no optional arrays in report
// 4; the optional parts below fit the three failing samples):
//   u32 meshHash             = the rigid mesh resource's hash (RSCF type 0 id 2)
//   u32 flags                3 or 7; bit 4 adds the FRAG key after the path
//   u32 3
//   u32 vertexCount, polyCount
//   u32 hasMaterials, hasExtra  0/1 each: a u16 per polygon after the polygons
//   bounds {u16, u16, f32 minX, maxX, minY, maxY, minZ, maxZ, radius}
//   vertexCount x vec3, polyCount x u16[4], [materials], [extra]
//   char sourcePath[260]     e.g. "objects/weapons/lawgiver_shell.asr"
//   [u32 the FRAG key, when flags has bit 4]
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
    std::vector<std::uint16_t> materials;
    std::vector<std::uint16_t> extra; // extraArrays x polyCount values, array after array
    std::uint32_t extraArrays = 0;
    std::uint32_t field4 = 0, field5 = 0; // raw header fields (meaning depends on the layout)
    // Layout 0: bounds with the u16 pair, field4 + field5 u16 arrays (EMOD, HSKN v5).
    // Layout 1: bounds without the pair, polygons are {a, b, c, material},
    //           field4 vec3 after the polygons (normals?), field5 u16 arrays (HSKN v3).
    // Layout 2: as 0, plus field4 vec3 and field5 arrays (tried last; not seen yet).
    std::uint8_t layout = 0;
    std::vector<std::array<float, 3>> normals;

    [[nodiscard]] std::vector<std::array<std::uint32_t, 3>> triangles() const;
};

// Reads a body starting at its size field. Throws ParseError.
CollisionMesh readCollisionBody(BinaryReader& r);

struct EmodObject {
    std::string name;
    std::array<float, 3> pivot{};
    std::array<std::uint32_t, 3> fields{};
    CollisionMesh mesh;
};

struct Emod {
    std::string levelName;
    std::vector<EmodObject> objects;
};

// EMOD v6 payload; must be consumed exactly.
Emod decodeEMOD(std::span<const std::byte> payload);

struct Shape {
    std::uint32_t meshHash = 0;
    std::array<std::uint32_t, 4> fields{};
    std::string sourcePath;
    std::uint32_t tail = 0; // the FRAG key: after the path when fields[0] has bit 4 (value 7 seen)
    CollisionMesh mesh;
};

// SHAP v0 payload; must be consumed exactly.
Shape decodeSHAP(std::span<const std::byte> payload);

// What breaking an object needs from its mesh's SHAP, without the hull:
// the mesh hash, the hull's bounds (minX, maxX, minY, maxY, minZ, maxZ,
// data space, about the mesh's origin) and the FRAG key, the payload's
// last word when the flags have bit 4 (0x46A4D0 keeps it at +0xC; 0 when
// absent). Throws ParseError on a payload too short to hold them.
struct ShapeBreak {
    std::uint32_t meshHash = 0, fragKey = 0;
    std::array<float, 6> bounds{};
};
ShapeBreak shapeBreak(std::span<const std::byte> payload);

// FRAG v0 (62 chunks in 16 files; read by 0x4369B0, kept by key in the
// table 0x633330): a set of pieces an object breaks into.
//   u32 key, u32 count
//   count x { u32 meshHash, f32 offset[3] (data space, about the object),
//             u32 flags, u32 pieces }
// Flags bit 1: the piece starts at its offset (else at a random point in
// the object's SHAP bounds). Bit 2: not a piece but the model the object
// turns into when it dies (0x41F9A0 picks the first; 0x4511C0 swaps it in).
// Each other entry throws `pieces` copies of its mesh (0x41F9E0).
struct FragmentPiece {
    std::uint32_t meshHash = 0;
    std::array<float, 3> offset{};
    std::uint32_t flags = 0, pieces = 0;
};
struct FragmentSet {
    std::uint32_t key = 0;
    std::vector<FragmentPiece> entries;
    // The model it turns into (bit 2), or 0.
    [[nodiscard]] std::uint32_t replacement() const;
};
// Must be consumed exactly.
FragmentSet decodeFRAG(std::span<const std::byte> payload);

} // namespace jddvd::asura
