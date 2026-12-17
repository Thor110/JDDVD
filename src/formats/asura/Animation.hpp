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
//   boneCount x 16-byte entry: u32 rotCount, rotStart, posCount, posStart
//     (starts are running sums). rotCount 0 = static bone: the other three
//     words are stale leftovers and are ignored (report 13).
//   key data (report 11: times rise in 6,325 of 6,325 bones with this layout):
//     u32 rotation[rotKeyCount]       packed; see unpackRotation (NOT confirmed)
//     u16 time[rotKeyCount]           0..65535 = 0..duration; starts at 0, rises per bone
//     f32 position[posKeyCount][3]    per bone: 1 key (constant) or one per rotation key
//     extraCount x 12 bytes           unknown
//     (some animations carry more after this; kept as trailingBytes)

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
};

struct Animation {
    std::string name;
    float duration = 0, blend = 0, turn = 0;
    std::uint32_t rotKeys = 0, posKeys = 0, extraCount = 0;
    std::vector<AnimationTrack> tracks; // one per bone
    std::uint32_t staticTracks = 0;     // bones with rotCount 0 (bind pose)
    std::size_t trailingBytes = 0;      // key data left after rotations, times and positions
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
    bool sample(std::size_t bone, float seconds, Quat& rot, Vec3& pos, bool& hasPos, std::size_t packing = 0) const;
};

// Rotation words (report 16, checked against 400 skeleton rest rotations
// and the walk cycle): w and a rotation axis in spherical coordinates.
//   bits  0-10  w * 1024 (0..1024; w >= 0)
//   bits 11-19  axis latitude toward y: 0..256 = 0..90 degrees
//   bits 20-28  axis longitude from z toward x: 0..256 = 0..90 degrees
//   bit  29     z negative
//   bit  30     y negative
//   bit  31     x negative
// axis = (cos lat sin lon, sin lat, cos lat cos lon), xyz = axis * sqrt(1 - w^2).
// The fields' largest values over the samples are exactly 1024, 256 and 256.
// Earlier readings stay selectable in the browser (K) for comparison.
struct RotationPacking {
    enum Encoding : std::uint8_t { Offset, SignMagnitude };
    struct Field {
        std::uint8_t shift, bits;
        Encoding encoding;
        std::int8_t signBit; // for SignMagnitude
        float scale;         // the value at full range
    };
    const char* name;
    std::array<Field, 3> fields; // x, y, z; w is derived (positive)
    bool wAxis = false;          // the report 16 packing above; fields unused
};
const std::vector<RotationPacking>& rotationPackings();
Quat unpackRotation(std::uint32_t word, const RotationPacking& packing);
Quat unpackRotation(std::uint32_t word); // the w + axis packing

// Throws ParseError when the header or bone table does not check out.
Animation decodeHCAN(std::span<const std::byte> payload);

} // namespace jddvd::asura
