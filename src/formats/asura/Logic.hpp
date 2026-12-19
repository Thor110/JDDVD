#pragma once
// Level logic records: the ENTI types the original builds on its logic
// base (0x446AC0) and trigger base (0x4482F0). Layouts from the executable's
// readers, checked against the report's ENTI samples (report 37).
//
// After the ENTI id and type word the stream holds:
//   base:    u32 version; if version != 1: u32 enabled (bit 0)
//            (version 1 is an old record: nothing is read, enabled 0)
//   trigger: u32 version; u16 lists A (on enable), B (on disable),
//            C (on trigger), D (on reset); version >= 3: u16 E (on the
//            second trigger), else none; version > 3: u16 pad;
//            version 1: u32 enabled (replaces the base's)
// then per type:
//   1  timer    (0x448150): u32 version, f32 duration, version > 0: f32
//                           remaining (else = duration)
//   11 relay    (0x447E10, base only, no trigger part): u32 version, u32
//                           flags, u32 count, count x {u16 list, u16
//                           enabled (bit 0), u32 weight}
//   13 counter  (0x446ED0): u32 version, i32 initial, version > 0: i32
//                           current (else = initial)
//   14 ambient switch (0x447AF0, base only): u32 version, u32 ambient id
//   0x14 volume (0x446CA0): u32 version, f32 box min x, max x, min y,
//                           max y, min z, max z (data space), u32 who,
//                           u32 flags, version 1: u32 entity id (else 999)
//   0x1C        (0x4476E0): u32 version, u32 value, padded string
//   0x8017 follower zone (0x4DD030: the volume's reader, then u32 +0x44
//                           into `value`): triggers when a character whose
//                           current order is a follower (0xE) not yet
//                           released stands in the box, and releases it
//                           (0x4DD0A0, 0x535F40); `who` is not used
// 0xFFFF is "no list".

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace jddvd::asura {

namespace logic {
inline constexpr std::uint16_t kTimer = 1, kRelay = 11, kCounter = 13, kAmbientSwitch = 14, kVolume = 0x14, kText = 0x1C, kFollowerZone = 0x8017;
}

struct LogicRecord {
    std::uint32_t id = 0;
    std::uint16_t type = 0;
    bool enabled = false;
    // A on enable, B on disable, C on trigger, D on reset, E on the second
    // trigger; 0xFFFF = none.
    std::array<std::uint16_t, 5> lists{0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF};

    float duration = 0, remaining = 0;          // timer
    std::int32_t initial = 0, current = 0;      // counter
    struct RelayEntry {
        std::uint16_t list = 0xFFFF;
        bool enabled = false;
        std::uint32_t weight = 0;
    };
    std::uint32_t relayFlags = 0;               // bit 0 pick one by weight, bit 1 disable an entry once fired
    std::vector<RelayEntry> relay;
    std::uint32_t ambientId = 0;                // ambient switch
    std::array<float, 6> box{};                 // volume: min x, max x, min y, max y, min z, max z (data space)
    std::uint32_t who = 0;                      // volume: bit 0 a player, 1 any character, 2 all players, 3 the entity below
    std::uint32_t volumeFlags = 0;
    std::uint32_t volumeEntity = 999;
    std::uint32_t value = 0;                    // 0x1C
    std::string text;                           // 0x1C
};

// The record when `payload` (an ENTI chunk's payload) is one of the types
// above and reads cleanly; nullopt otherwise.
[[nodiscard]] std::optional<LogicRecord> decodeLogic(std::span<const std::byte> payload);

} // namespace jddvd::asura
