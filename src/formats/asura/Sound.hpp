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
//
// Speech list (RSCF type 0 id 3, "en_sound_list_speech.ini"; report 16):
//   u32 0, u32 count, count x {u32 id, u32 offset, u32 size}
//   offsets rise; they are absolute offsets into the list's own container,
//   Sounds\en_gmsnd.asr, landing on its speech WAVs (report 17). See SoundBank.
// Sound mappings (RSCF type 5, "Sound Mappings"; report 16):
//   u32 0, u32 count, count x {u32 from, u32 to}
// esfx: a per-level environment effect, probably not audio (report 18):
//   v2: u32 type, f32 size
//   v3: u32 type, f32 size, f32 colour[3], f32 param        (24 bytes; type 0, 1, 2 seen)
//   v3, type 6: the same 24 bytes, then u32 pointCount, u32 objectCount
//       (= the level's EMOD object count), pointCount x f32[4] (x, y, z, w),
//       u32 start[objectCount], u32 end[objectCount]: object k owns points
//       [start[k], end[k]) (report 22: 75-94% of points lie inside their
//       object's box under this reading, 1-7% under any other).
//   The points lie on floors; w spans about +-144: an angle in degrees?
//   Colours such as (0.7, 0.5, 0.3): dust or debris?
// MRVB v0: u32 count, u32 unknown, count x i32 (-1 or a small index 0..6).
//   count 0 in 37 levels; 535 in SP_02 = its EMOD object count (report 19),
//   so one value per level object: a reverb zone per room?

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

struct SpeechEntry {
    std::uint32_t id = 0, offset = 0, size = 0;
};

struct SoundMapping {
    std::uint32_t from = 0, to = 0;
};

std::vector<SoundName> decodeSNDN(std::span<const std::byte> payload);
std::vector<SpeechEntry> decodeSpeechList(std::span<const std::byte> data);
std::vector<SoundMapping> decodeSoundMappings(std::span<const std::byte> data);
// esfx: the payload as floats (v2: 2, v3: 6). MRVB: as u32 words.
struct EnvEffect {
    std::uint32_t type = 0;
    float size = 0;
    std::array<float, 3> colour{};
    float param = 0;
    std::vector<std::array<float, 4>> points;
    std::vector<std::array<std::uint32_t, 2>> objectRanges; // per level object (EMOD): points [start, end)
};
EnvEffect decodeEnvEffect(std::uint32_t version, std::span<const std::byte> payload);
std::vector<float> decodeESFX(std::span<const std::byte> payload);
std::vector<std::uint32_t> decodeMRVB(std::span<const std::byte> payload);
std::vector<SoundEmitter> decodePHON(std::span<const std::byte> payload);

} // namespace jddvd::asura
