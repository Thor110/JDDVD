#pragma once
// Mesh data stored as RSCF type-0 resources. The RSCF `id` field selects the
// kind (observed on GOG 2.0.0.11):
//   id 1  skinned mesh   cstring name; u32 triangles, vertices, indices, flags;
//                        vertices x 64 bytes {pos3, normal3, uv2, bone4 (f32), weight4};
//                        u16 indices (triangle strip: triangles = indices - 2)
//         EXACT size match on the "casual_male" sample (77066 bytes).
//   id 2  rigid mesh     u32 hash; u32 triangles, vertices, indices, flags;
//                        vertices x 32 bytes {pos3, normal3, uv2}; u16 strip indices;
//                        8 trailing bytes in the one sample seen (meaning unknown).
//   id 4  WAV audio (speech).
// Both mesh layouts are checked against every resource by `asura-tool validate`.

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
    std::array<float, 4> bones{}, weights{}; // skinned meshes only
};

struct Mesh {
    enum class Kind { Skinned, Rigid } kind = Kind::Rigid;
    std::string name;
    std::uint32_t nameHash = 0;   // rigid meshes
    std::uint32_t triangleCount = 0, flags = 0;
    std::vector<MeshVertex> vertices;
    std::vector<std::uint16_t> indices; // triangle strip
    std::size_t trailingBytes = 0;

    // Strip -> triangle list, skipping degenerate (restart) triangles.
    [[nodiscard]] std::vector<std::array<std::uint16_t, 3>> triangles() const;
};

constexpr std::uint32_t kMeshIdSkinned = 1, kMeshIdRigid = 2, kResourceIdWav = 4;

// Throws ParseError when the data does not fit the layout for `id`.
Mesh decodeMesh(std::uint32_t id, std::span<const std::byte> data);

} // namespace jddvd::asura
