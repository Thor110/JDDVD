#pragma once
// Objectives (`objs` chunks) and objective marker points (ENTI 0x800B).
// docs/OBJECTIVES.md has the layout and where each part was found; the
// summary:
//
// objs (loader 0x552590, version 4 in every file): u32 owner entity (1000,
// player 1), then the node list (0x55EB20): u32 mode, u32 count, then per
// node u32 kind, u32 id (mode 1), and the kind's data. After the list, for
// version > 1, u32 hasNames, and for version > 3 when it is set, u32 count
// and that many {u32 index, cstring name, cstring description} (padded to
// 4; editor names the game reads and drops).
//
// Shared parts of the node data:
//   counter (0x55F890): u32 ver; v1 target, progress, reward per unit;
//     v0 target, progress; then base. Another version stops the node.
//   base (0x55F600): u32 ver; v2 count, d4, d8, then count 16-byte action
//     slots {when, target, action, arg}; v1 count and 16-byte slots; v0
//     count and 12-byte slots; then tail. Another version stops the node.
//   tail (0x55F280): u32 ver; v5+ state, order, title, description,
//     reward, flags, marker id, marker state (v5 clears the fatal bit); v4
//     the same without reward; v3 state, order, title, description, flags.
//     Only flag bits 0..2 mean anything (latch, active, fatal): the game's
//     writer leaves the rest as stack junk.
// Kinds: 0 base; 2 four words then counter; 4 {ver, trigger entity, e0, e4}
// then base; 5 {ver, n, minimum, arrest flag} and n {entity, status} then
// counter; 6 three words then counter; 7 {ver, n, a, b, c} and n
// {entity, status} then counter; 8 counter; 9 three words then counter.
// Kinds 2, 4, 6, 8 and 9 match the arcade levels byte for byte; 0, 5 and 7
// are read from save games (inferred field order); 1 and 3 are not read.
//
// Marker point (ENTI 0x800B, reader 0x4DD8D0): after id and type, u32
// version; v1 position xyz, offset xyz, attach entity, colour 0xRRGGBB,
// flags; v0 the same without the colour (white). Flags: bit 0 visible,
// bit 2 use its own colour (else the HUD's).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace jddvd::asura {

inline constexpr std::uint32_t kNoEntity = 999;
inline constexpr std::uint16_t kMarkerEntity = 0x800B;

struct ObjectiveSlot {
    std::uint32_t when = 2, target = 0, action = 0, arg = 0;
};

struct ObjectiveEntry {
    std::uint32_t entity = kNoEntity, status = 0;
};

struct ObjectiveNode {
    std::uint32_t kind = 0, id = 0;
    // tail
    std::uint32_t state = 2, order = 0, title = 1, description = 1, reward = 0;
    bool latch = false, active = true, fatal = false;
    std::uint32_t markerId = kNoEntity, markerState = 2;
    // base
    std::vector<ObjectiveSlot> slots;
    std::uint32_t d4 = 1, d8 = 0;
    // counter
    bool counter = false;
    std::uint32_t target = 0, progress = 0, perUnitReward = 0;
    // kind's own words (kind 4: ver, trigger entity, e0, e4)
    std::vector<std::uint32_t> own;
    std::uint32_t trigger = kNoEntity; // kind 4
    // kinds 5 and 7
    std::vector<ObjectiveEntry> entries;
};

struct ObjectiveList {
    std::uint32_t owner = 0, mode = 0;
    std::vector<ObjectiveNode> nodes; // in file order
    struct Name {
        std::uint32_t index = 0;
        std::string name, description;
    };
    std::vector<Name> names;
};

// `payload`: the chunk's data after its 16-byte header (starts with the
// owner id). Throws ParseError on data that does not fit.
[[nodiscard]] ObjectiveList decodeObjectives(std::uint32_t version, std::span<const std::byte> payload);

struct MarkerRecord {
    std::uint32_t version = 0;
    std::array<float, 3> position{}, offset{};
    std::uint32_t attach = kNoEntity, colour = 0xFFFFFF, flags = 1;
    [[nodiscard]] bool visible() const { return flags & 1; }
    [[nodiscard]] bool ownColour() const { return flags & 4; }
};

// `data`: the whole ENTI record (id, type word, ...); nullopt when it is not
// a marker point or is too short.
[[nodiscard]] std::optional<MarkerRecord> decodeMarker(std::span<const std::byte> data);

} // namespace jddvd::asura
