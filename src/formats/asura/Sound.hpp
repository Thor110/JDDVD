#pragma once
// Level sound chunks (report 9 samples; sizes fit exactly).
//
// SNDN v1: the level's sound list.
//   u32 count, count x {u32 id, cstring path (pad 4)}     e.g. "sounds\environments\...\x.wav"
// PHON v6: ambient sound emitters placed in the level.
//   u32 count, count x 84-byte record:
//     u32 soundId                (an SNDN id)
//     f32 position[3]
//     f32 minDistance, maxDistance
//     f32 unknown[3]             0 in the samples
//     f32 volume[2]              (min/max? equal in most samples)
//     f32 pitch[2]
//     f32 unknown2
//     f32 delayA[3], delayB[3]   5,5,5 and 10,10,10 in most samples
//     u32 uniqueId               100000 + index

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace jddvd::asura {

struct SoundName {
    std::uint32_t id = 0;
    std::string path;
};

struct SoundEmitter {
    std::uint32_t soundId = 0;
    std::array<float, 3> position{};
    float minDistance = 0, maxDistance = 0;
    std::array<float, 3> unknown{};
    std::array<float, 2> volume{}, pitch{};
    float unknown2 = 0;
    std::array<float, 6> delays{};
    std::uint32_t uniqueId = 0;
};

std::vector<SoundName> decodeSNDN(std::span<const std::byte> payload);
std::vector<SoundEmitter> decodePHON(std::span<const std::byte> payload);

} // namespace jddvd::asura
