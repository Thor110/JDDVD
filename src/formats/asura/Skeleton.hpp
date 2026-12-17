#pragma once
// HSKN: skeletons (and, from v3, per-bone hit shapes). Worked out from report 4:
//   u32 0
//   u32 boneCount
//   cstring name (pad 4)                      e.g. "Walter", "Lawmaster"
//   u32 parent[boneCount]                     bone 0 is the root (parent 0)
//   boneCount x {f32 pos[3], f32 rot[4]}      rotation quaternion x, y, z, w (all unit length)
//   v2:     boneCount x cstring boneName (pad 4)    EXACT on Walter (1604 bytes, 31 bones)
//   v3, v5: boneCount x {cstring boneName (pad 4), collision body (see Collision.hpp)}
//           v5 EXACT on "credit" (816 bytes); v3 checked by `asura-tool validate`
//
// Report 6/7: the first u32 is a count of skin records ("soft" vertices
// weighted to up to 4 bones), which follow the name directly; the skeleton
// comes after them.
//   v4, v5: 72 bytes  {f32 vec[6], u16 data[12], u16 bone[4], f32 weight[4]}
//   v2, v3: 160 bytes {f32 vec[6], 72 bytes ?, u32 bone[4], 16 bytes ?, f32 weight[4], 16 bytes ?}
// weight -1 = unused slot; the used weights sum to 1. The first record's
// unknown bytes often hold stray exporter text. Sizes fit exactly: 678/684
// (v4) and 983 (v5) records leave the same 27-bone skeleton; 821/770 (v2)
// records leave the same 26-bone skeleton.
// The per-bone tail (names only, or names + bodies) is chosen by which one
// consumes the chunk exactly; a body of size 0 means "no body". A 24-byte
// trailer after the bodies is accepted (see Skeleton::trailer).

#include "formats/asura/Collision.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace jddvd::asura {

struct Bone {
    std::string name;
    std::uint32_t parent = 0;
    std::array<float, 3> pos{};
    std::array<float, 4> rot{0, 0, 0, 1};
    std::optional<CollisionMesh> shape;
};

struct SkinRecord {
    std::array<std::uint32_t, 4> bone{};
    std::array<float, 4> weight{};
    std::array<float, 6> vec{};
};

struct Skeleton {
    std::string name;
    std::vector<Bone> bones;
    std::uint32_t skinRecordSize = 0; // 72 or 160 bytes
    std::vector<SkinRecord> skin;
    bool bodies = false; // bones carry collision bodies
    // Two v5 skeletons ('mall_lock', 'Psi_Cage') end with a bounding box
    // after the last body: minX, maxX, minY, maxY, minZ, maxZ (report 9).
    std::vector<float> trailer;
};

// Throws ParseError for unsupported versions or a payload that is not
// consumed exactly.
Skeleton decodeHSKN(std::uint32_t version, std::span<const std::byte> payload);

} // namespace jddvd::asura
