#pragma once
// HCAN v1: skeletal animation. Confirmed on all 1,801 chunks (reports 9-11)
// unless marked otherwise.
//   u32 boneCount             = the skeleton's bone count (31 for "Walter_Walk")
//   f32 duration              seconds
//   f32 a                     0.3..8 when set (blend time?)
//   f32 turn                  0, pi/2, pi or 3pi/2 (turn animations?)
//   u32 rotKeyCount, posKeyCount
//   u32 extraCount            0..11 (2 in a walk cycle: footsteps?)
//   cstring name (pad 4)
//   boneCount x entry:
//     u32 rotCount
//     rotCount > 0: u32 rotStart, posCount, posStart   (starts are running sums)
//     rotCount = 0: 28 bytes, a constant pose for the bone (layout unknown; report 11)
//   key data (report 11: times rise in 6,325 of 6,325 bones with this layout):
//     u32 rotation[rotKeyCount]       packed; see unpackRotation (NOT confirmed)
//     u16 time[rotKeyCount]           0..65535 = 0..duration; starts at 0, rises per bone
//     f32 position[posKeyCount][3]    per bone: 1 key (constant) or one per rotation key
//     extraCount x 12 bytes           unknown
//   (+ up to 3 bytes of padding)

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace jddvd::asura {

using Quat = std::array<float, 4>; // x, y, z, w
using Vec3 = std::array<float, 3>;

struct AnimationTrack {
    std::uint32_t rotCount = 0, rotStart = 0, posCount = 0, posStart = 0;
    std::array<std::byte, 28> constantPose{}; // when rotCount == 0
};

struct Animation {
    std::string name;
    float duration = 0, blend = 0, turn = 0;
    std::uint32_t rotKeys = 0, posKeys = 0, extraCount = 0;
    std::vector<AnimationTrack> tracks; // one per bone
    std::size_t dataOffset = 0;         // where the key data starts in the payload
    std::vector<std::byte> data;        // the key data, raw

    // Decoded keys (filled when the key data fits the layout above).
    std::vector<std::uint32_t> rotationWords;
    std::vector<std::uint16_t> times;
    std::vector<Vec3> positions;
    [[nodiscard]] bool hasKeys() const { return !times.empty() || rotKeys == 0; }

    // True when the key data is exactly rotKeys*rot + posKeys*pos + extraCount*extra
    // bytes, allowing up to 3 bytes of padding.
    [[nodiscard]] bool dataFits(std::size_t rot, std::size_t pos, std::size_t extra) const {
        const std::size_t need = rotKeys * rot + posKeys * pos + extraCount * extra;
        return data.size() >= need && data.size() - need < 4;
    }

    // Pose of bone `bone` at `seconds` (clamped). False when the bone has no keys.
    bool sample(std::size_t bone, float seconds, Quat& rot, Vec3& pos, bool& hasPos) const;
};

// The packing that fits best so far (report 11, not confirmed): three 9-bit
// unsigned fields at bits 2, 11 and 20 for x, y, z, mapped to +-1/sqrt(2);
// w derived (positive).
Quat unpackRotation(std::uint32_t word);

// Throws ParseError when the header or bone table does not check out.
Animation decodeHCAN(std::span<const std::byte> payload);

} // namespace jddvd::asura
