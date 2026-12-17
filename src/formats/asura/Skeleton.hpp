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
// Report 6: the first u32 is a count of 72-byte skin records ("soft" vertices
// weighted to up to 4 bones). When it is nonzero, the name is followed by
//   f32 a[3], f32 b[3], 24 bytes the exporter left uninitialised (stray text),
//   count x {u16 bone[4], f32 weight[4] (-1 = unused slot, the rest sum to 1),
//            f32 vec[6], u16 data[12]}
// and then the skeleton as above. 678/684 records with 27 bones fit both
// v4 sizes exactly; v2/v3/v4/v5 all carry it.
// The per-bone tail (names only, or names + bodies) is chosen by which one
// consumes the chunk exactly; the version only sets the order tried.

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
    std::array<std::uint16_t, 4> bone{};
    std::array<float, 4> weight{};
    std::array<float, 6> vec{};
    std::array<std::uint16_t, 12> data{};
};

struct Skeleton {
    std::string name;
    std::vector<Bone> bones;
    std::array<float, 6> skinVectors{};
    std::vector<SkinRecord> skin;
    bool bodies = false; // bones carry collision bodies
};

// Throws ParseError for unsupported versions or a payload that is not
// consumed exactly.
Skeleton decodeHSKN(std::uint32_t version, std::span<const std::byte> payload);

} // namespace jddvd::asura
