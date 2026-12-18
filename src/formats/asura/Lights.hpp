#pragma once
// Level lights: the LITE chunk (one per level, v4 in all 38 shipped).
// Loaded by the original's chunk reader 0x437DB0 and turned into model
// lights by 0x43B5D0. Payload (after the 16-byte chunk header):
//   u32 count
//   f32 colourA[3]           (0..255; header words +0x14..+0x1C)
//   v>=4: f32 colourB[3], u32 flag
//   count x 108-byte records (v>=3; older versions have 96-byte ones):
//     +0x00 f32 position[3]   data space
//     +0x0C f32 direction[3]  unit vector
//     +0x18 f32 rgb[3]        0..255
//     +0x24 f32 intensity
//     +0x28 f32 radius        a light with radius <= 0 lights nothing
//     +0x38..+0x4C six words  (a box or cone, used when flags bit 5)
//     +0x50 u32 flags         bit 2 lights models; bit 5 the six words apply
//   (ar_01: 37 records, 32 + 37 x 108 = 4028 bytes, as the report shows.)
// The two header colours are kept but the original's renderer does not read
// them for models (only its reset and save code touch them).

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace jddvd::asura {

struct LevelLight {
    std::array<float, 3> position{}, direction{}, rgb{};
    float intensity = 0, radius = 0;
    std::uint32_t flags = 0;
    std::array<std::uint32_t, 27> raw{};
};

struct LevelLights {
    std::array<float, 3> colourA{}, colourB{};
    std::uint32_t flag = 0;
    std::vector<LevelLight> lights;
};

// Throws ParseError when the payload does not fit the layout.
[[nodiscard]] LevelLights decodeLITE(std::uint32_t version, std::span<const std::byte> payload);

} // namespace jddvd::asura
