#pragma once
// Mesh data stored as RSCF type-0 resources. The RSCF `id` field selects the
// kind (observed on GOG 2.0.0.11):
//   id 1  skinned mesh   cstring name (pad 4); u32 triangles, vertices, indices, flags;
//                        vertices x 64 bytes {pos3, normal3, uv2, bone4 (f32), weight4};
//                        the stored bone values are vertex-shader register offsets,
//                        3 x the bone number (each bone matrix is 3 rows from c9 in
//                        the game's skinning shader: "mov a0.x, v3.x" then
//                        "dp4 r1.x, c[a0.x+9], r0"; report 34: every model's
//                        largest value is 3 x (bones - 1)). decodeMesh divides by 3.
//                        u16 indices (triangle strip: triangles = indices - 2)
//         EXACT size match on the "casual_male" sample (77066 bytes).
//   id 2  rigid mesh     u32 hash; u32 triangles, vertices, indices, flags;
//                        vertices x 32 bytes {pos3, normal3, uv2}; u16 strip indices;
//                        806/806 decode; 563 have 8 trailing bytes (a u32, then a
//                        resource hash, 0x483BF0). `flags` is the material: an entry
//                        of the last MTRL before the mesh in its file (0x4045C0).
//   id 4  WAV audio (speech).
//   id 5  multi-part mesh (HUD weapons, props): cstring name (pad 4);
//         u32 partCount, vertexCount, indexCount;
//         partCount x {u32 indexCount, indexStart, material, vertexStart, vertexCount};
//         vertices x 32 bytes (as rigid); u16 indices. Parts are strips laid end
//         to end with 2 joining indices between them. EXACT size match on both
//         report samples. Whether part indices are relative to vertexStart is
//         worked out per part (see Mesh::partIndicesRelative). A part with no
//         indices and no vertices is empty (particle_bloke has only those).
//         The original (0x483D80 loads, 0x4726D0 draws) draws part i at bone
//         i of the model's skeleton: each part's vertices are about its bone.
//         The part's material is an entry of the last MTRL chunk before
//         the mesh in its file (each MTRL replaces the material table,
//         0x404590; each TEXT the texture table, 0x4067C0).
// All mesh layouts are checked against every resource by `asura-tool validate`.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace jddvd::asura {

struct MeshVertex {
    std::array<float, 3> pos{}, normal{};
    std::array<float, 2> uv{};
    std::array<float, 4> bones{}, weights{}; // skinned meshes only; bones are bone numbers (stored x 3)
};

struct MeshPart {
    std::uint32_t indexCount = 0, indexStart = 0, material = 0, vertexStart = 0, vertexCount = 0;
};

struct Mesh {
    enum class Kind { Skinned, Rigid, Multi } kind = Kind::Rigid;
    std::string name;
    std::uint32_t nameHash = 0;   // rigid meshes
    std::uint32_t triangleCount = 0, flags = 0;
    std::vector<MeshVertex> vertices;
    std::vector<std::uint16_t> indices; // triangle strip(s)
    std::vector<MeshPart> parts;        // multi-part meshes only
    bool partIndicesRelative = false;   // part indices count from the part's vertexStart
    std::size_t trailingBytes = 0;

    // Strip(s) -> triangle list, skipping degenerate (restart) triangles.
    [[nodiscard]] std::vector<std::array<std::uint32_t, 3>> triangles() const;
    // One part's triangles (vertex numbers into `vertices`); none for an
    // empty part or a part number out of range.
    [[nodiscard]] std::vector<std::array<std::uint32_t, 3>> partTriangles(std::size_t part) const;
};

constexpr std::uint32_t kMeshIdSkinned = 1, kMeshIdRigid = 2, kResourceIdWav = 4, kMeshIdMulti = 5;

[[nodiscard]] constexpr bool isMeshId(std::uint32_t id) { return id == kMeshIdSkinned || id == kMeshIdRigid || id == kMeshIdMulti; }

// Throws ParseError when the data does not fit the layout for `id`.
Mesh decodeMesh(std::uint32_t id, std::span<const std::byte> data);

} // namespace jddvd::asura
