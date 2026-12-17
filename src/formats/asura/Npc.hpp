#pragma once
// NPC templates (chunk "npct", Misc/NPCTemps.asr). A character entity
// (ENTI type 0x8001) names one of these, such as "HoloHoodF_Pistol_Loiter":
// <character>_<weapon>_<behaviour>.
//
// Version 2 (the only one shipped, 57,804 bytes):
//   u32 count (289)
//   count x 200-byte records:
//     char name[32]          NUL-terminated
//     u32  character         index into the executable's character name
//                            table (13 = business_female); the model is
//                            PCChars/<that name>.asr
//     u32  +0x24             6 in the civilians seen; meaning not known yet
//     f32  +0x28             30.0 in the samples
//     ...                    undecoded, kept in `raw`
// The original copies v2 records as they are. Older versions (never seen):
// v0 has 20-byte records {char name[16], u32}; v1 192-byte records.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace jddvd::asura {

struct NpcTemplate {
    static constexpr std::size_t kRecordSize = 200;
    std::string name;
    std::uint32_t character = 0;
    std::uint32_t field24 = 0;
    float field28 = 0;
    std::array<std::byte, kRecordSize> raw{};
};

// Throws std::runtime_error for a version other than 2 or a size that does
// not match the count.
[[nodiscard]] std::vector<NpcTemplate> decodeNPCT(std::uint32_t version, std::span<const std::byte> payload);

} // namespace jddvd::asura
