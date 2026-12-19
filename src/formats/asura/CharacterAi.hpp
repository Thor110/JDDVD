#pragma once
// The AI block of a character entity (ENTI 0x8001): what the NPC knows and
// the orders it starts with. Read by the AI's reader 0x549380 (docs/
// SCRIPTING.md section 6a); the character record holds it after its name
// and bounds:
//
//   u32 id, u32 type, u32 10, char name[32] (the NPC template), f32 box[6],
//   u32, u32 4, then the AI block, ..., and the 76-byte placement at the end.
//   (The words before the AI block are read by the character's own reader,
//   not in the export: the AI block is found by its version word, 11 or 12,
//   after that u32 4: ours, from the report's samples.)
//
// AI block, versions 11 and 12 (the shipped levels use these; 9 and 10 read
// fewer fields; others are refused):
//   u32 version
//   u32 hasLinks       gates the 11-word entries further on
//   u32 block[62]      fields of the AI; the ones the reader counts with:
//                        [11] number of words in `words`
//                        [16] number of points (3 floats each)
//                        [59] number of orders
//                        [60] number of 11-word link entries (if hasLinks)
//                        [61] number of words in `tailWords`
//   u32 words[block[11]]
//   f32 points[block[16]][3]
//   orders[block[59]]  each u32 type (0..0x27, the factory 0x5473F0), then
//                      the order's own data (its class's reader, vtable
//                      slot 3). They are pushed in the order read, so the
//                      LAST one read is on top: the one the NPC does first.
//   if hasLinks: 11-word entries[block[60]]
//   u32 tailWords[block[61]]
//   then two more readers (0x54C700, 0x53A710), not decoded.
//
// Order data we know: only the layouts whose writer is in the export.
//   5 "say a line" (writer 0x533230): u32 3, u32 flags (bit 0), u32 target
//     (+0x44, 1000 = player 1), f32 a (+0x48), f32 b (+0x4C), f32 c (+0x38),
//     u32 line (+0x50).
//   0x17 (writer 0x5353E0): u32 1, then 13 words.
// Reading stops at the first order whose layout is unknown; the rest of the
// record is kept raw for the report.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace jddvd::asura {

inline constexpr std::uint32_t kSayOrder = 5;

struct AiOrder {
    std::uint32_t type = 0;
    std::size_t offset = 0;              // byte offset of the type word in the record
    std::vector<std::uint32_t> words;    // the order's data after the type, when its layout is known
    // Order 5 fields.
    std::uint32_t version = 0, flags = 0, target = 1000, line = 0;
    float a = 0, b = 0, c = 0;
};

struct CharacterAi {
    std::size_t offset = 0;              // byte offset of the version word in the record
    std::uint32_t version = 0, hasLinks = 0;
    std::array<std::uint32_t, 62> block{};
    std::vector<std::uint32_t> words;
    std::vector<std::array<float, 3>> points;
    std::uint32_t orderCount = 0;
    std::vector<AiOrder> orders;         // in the order read (the last is on top)
    bool ordersComplete = false;         // every order's layout was known
    std::uint32_t stoppedAt = 0;         // the order type reading stopped at, when not complete
    std::size_t rawOffset = 0;           // where the undecoded part starts
};

// Finds and reads the AI block of a 0x8001 record (the whole ENTI payload,
// id first). nullopt when no block of version 11 or 12 is found or its
// counts run past the record.
[[nodiscard]] std::optional<CharacterAi> decodeCharacterAi(std::span<const std::byte> payload);

// The order the NPC runs first (the top of its stack), or nullptr.
[[nodiscard]] inline const AiOrder* topOrder(const CharacterAi& ai) { return ai.orders.empty() ? nullptr : &ai.orders.back(); }

} // namespace jddvd::asura
