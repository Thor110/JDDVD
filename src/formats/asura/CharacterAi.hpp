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
// Order data (each class's reader, vtable slot 3, in the report's order
// table). Most orders carry none: their reader is a bare `ret 4` (0, 2, 3,
// 4, 6, 15 and the rest not listed). The others:
//   1   six words (0x532980).
//   5   "say a line" (0x5332A0, writer 0x533230): version 3: flags (bit 0),
//       target (1000 = player 1), a (+0x48), b (+0x4C), c (+0x38), line
//       (+0x50); version 2: five words, a fixed at 4.
//   10  version 0: ten words.
//   11  a route (0x533C50): version 0, then w0, count (+0x44), w2 (+0x48),
//       w3 (+0x4C, +0x38), w4, then count points of 3 floats in level
//       data space. SP_00's first judge ("FollowRoute") walks one.
//   14  one word (+0x40, flags).
//   0x17 version 1: 13 words; version 0: 9 words.
//   28  a route (0x5383E0): version 0, count, three words, count points.
//   30  version 1: 31 words.
//   31  version, then one word when the version is 0.
//   33  version 1: two words; version 0: one.
// Reading stops at a version whose branch is not traced; the rest of the
// record is kept raw for the report.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace jddvd::asura {

inline constexpr std::uint32_t kSayOrder = 5;
inline constexpr std::uint32_t kRouteOrder = 11;
inline constexpr std::uint32_t kRouteOrderB = 28;
// Order 0xE, "follower" (constructor 0x533FA0..): Action toggles following
// the player (0x535810); its byte +0x40 bit 0 is "following", bit 1
// "released" (no toggling).
inline constexpr std::uint32_t kFollowOrder = 14;

struct AiOrder {
    std::uint32_t type = 0;
    std::size_t offset = 0;              // byte offset of the type word in the record
    std::vector<std::uint32_t> words;    // the order's data after the type, when its layout is known
    // Order 5 fields.
    std::uint32_t version = 0, flags = 0, target = 1000, line = 0;
    float a = 0, b = 0, c = 0;
    // Orders 11 and 28: the route's points, level data space.
    std::vector<std::array<float, 3>> route;
};

struct CharacterAi {
    std::size_t offset = 0;              // byte offset of the version word in the record
    std::uint32_t version = 0, hasLinks = 0;
    // The word two before the version (the one before the u32 4): the
    // character's starting flags. Bit 2 (4) is the active flag the handler
    // 0x4D0830 sets on message 3 and clears on 4 (+0x5D4); SP_00's judges
    // hold 12 or 13, its holograms 0, its second Tek Judge (100017, swapped
    // in by list 57) 9. Bits 0 and 3 are not traced.
    std::uint32_t startFlags = 0;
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

// The character's own words at the end of its record, just before the
// 76-byte placement (ours, from the report's 128 SP_00/SP_01 records, which
// all fit; the reader is not in the export):
//   u32 lists[4]      message lists the character sends on events, 0xFFFF
//                     for none. lists[2] is set on vampires the player
//                     kills and on the hostage Tek Judge (inferred: on
//                     death); lists[3] on the tutorial's serving droid
//                     (list 57, which starts "Perfect! ..." and moves Tek
//                     Judge Bellis on) and on graffiti artists (inferred:
//                     on arrest). lists[0] and [1] are unused there.
//   u32 6, u32 class (the NPC template's word at +24), u32 character
//   (model number), u32 0, 0, 0, f32 health, u32, f32 2.5, u32 0,
//   u32 n, n x {u32 crime, u32 count} (the perp's rap sheet as
//   FUN_00562540 reads one: version 0, then n pairs), u32 0, u32 2, u32.
struct CharacterTail {
    static constexpr std::uint32_t kNoList = 0xFFFF;
    std::array<std::uint32_t, 4> lists{kNoList, kNoList, kNoList, kNoList};
    std::uint32_t npcClass = 0, character = 0;
    float health = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> charges;
    [[nodiscard]] std::uint32_t onDeath() const { return lists[2]; }
    [[nodiscard]] std::uint32_t onArrest() const { return lists[3]; }
};
// nullopt when the end of the record does not fit that layout.
[[nodiscard]] std::optional<CharacterTail> decodeCharacterTail(std::span<const std::byte> payload);

// The order the NPC runs first (the top of its stack), or nullptr.
[[nodiscard]] inline const AiOrder* topOrder(const CharacterAi& ai) { return ai.orders.empty() ? nullptr : &ai.orders.back(); }

} // namespace jddvd::asura
