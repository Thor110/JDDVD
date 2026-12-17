#pragma once
// HCAN v1: skeletal animation (report 9 samples; key data still being worked out).
//   u32 boneCount             = the skeleton's bone count (31 for "Walter_Walk")
//   f32 duration              seconds (1.367 for a walk cycle)
//   f32 a                     0.3..8 when set (blend time?)
//   f32 turn                  0, pi/2, pi or 3pi/2 (turn animations?)
//   u32 rotKeyCount           total rotation keys (sum of the bones' counts)
//   u32 posKeyCount           total position keys
//   u32 extraCount            0..11 (events? 2 in a walk cycle)
//   cstring name (pad 4)
//   boneCount x {u32 rotCount, rotStart, posCount, posStart}   starts are running sums
//   key data                  unknown layout; sizes suggest 6-byte rotation keys,
//                             12-byte position keys and 12-byte extras
//                             (`asura-tool validate` tests this on every chunk).

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace jddvd::asura {

struct AnimationTrack {
    std::uint32_t rotCount = 0, rotStart = 0, posCount = 0, posStart = 0;
};

struct Animation {
    std::string name;
    float duration = 0, blend = 0, turn = 0;
    std::uint32_t rotKeys = 0, posKeys = 0, extraCount = 0;
    std::vector<AnimationTrack> tracks; // one per bone
    std::size_t dataOffset = 0;         // where the key data starts in the payload
    std::vector<std::byte> data;        // the key data, raw

    // True when the key data is exactly rotKeys*rot + posKeys*pos + extraCount*extra
    // bytes, allowing up to 3 bytes of padding.
    [[nodiscard]] bool dataFits(std::size_t rot, std::size_t pos, std::size_t extra) const {
        const std::size_t need = rotKeys * rot + posKeys * pos + extraCount * extra;
        return data.size() >= need && data.size() - need < 4;
    }
};

// Throws ParseError when the header or bone table does not check out.
Animation decodeHCAN(std::span<const std::byte> payload);

} // namespace jddvd::asura
