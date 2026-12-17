#pragma once
// Level entities (ENTI v0): one entity per chunk, 10,890 chunks in 40 files
// (report 23).
//
//   u32 uniqueId      100001.. (a few 0..4 and 200000..)
//   u32 type          0x0001..0x0018 and 0x8000..0x801F; 0x8000 and 0x8006
//                     appear only in save games (the live player?)
//   ...               type-specific
//
// Many types carry the same placement block somewhere after the type:
//   u32 2, u32 (junk: 0x0012F7xx, a stack address left in the file), u32 6,
//   f32 position[3], f32 rotation[4] (x, y, z, w; unit length, mostly a
//   yaw such as (0, 0.707, 0, 0.707)), f32 (100.0 or 5.0, a radius?)
// The offset differs by type, so it is found by its shape. Everything else
// is undecoded.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>

namespace jddvd::asura {

struct Entity {
    std::uint32_t id = 0;
    std::uint32_t type = 0;
    bool placed = false;               // the placement block was found
    std::size_t placementOffset = 0;   // byte offset of its leading u32 2
    std::array<float, 3> position{};
    std::array<float, 4> rotation{0, 0, 0, 1}; // x, y, z, w
    float placementValue = 0;          // the float after the rotation
    std::string name;                  // the first embedded name, if any (e.g. "Hostage_CasualFemale")
};

// Throws std::runtime_error when the chunk is shorter than 8 bytes.
[[nodiscard]] Entity decodeENTI(std::span<const std::byte> payload);

// Yaw in radians of a rotation, as the angle of its rotated +z axis in the
// x/z plane (atan2(x, z)).
[[nodiscard]] float entityYaw(const std::array<float, 4>& q);

} // namespace jddvd::asura
