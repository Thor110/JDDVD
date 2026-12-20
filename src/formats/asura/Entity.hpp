#pragma once
// Level entities (ENTI v0): one entity per chunk, 10,890 chunks in 40 files
// (report 23).
//
//   u32 uniqueId      100001.. (a few 0..4 and 200000..)
//   u16 type          0x0001..0x001C and 0x8000..0x801F; 0x8000 and 0x8006
//                     appear only in save games (game state, no position)
//   u16 flags         0 in most; other values in a few (report 24)
//   ...               type-specific
//
// Many types carry the same placement block somewhere after the type:
//   u32 2, u32 (junk: 0x0012F7xx, a stack address left in the file), u32 6,
//   f32 position[3], f32 rotation[4] (x, y, z, w; unit length, mostly a
//   yaw such as (0, 0.707, 0, 0.707)), f32 (100.0, 30.0, 20.0 or 5.0)
// The first two words differ (saves hold 3, 999), so the block is found by
// the 6 followed by a position and a unit quaternion. Everything else is
// undecoded.
//
// STPS v3 (56 bytes, 291 chunks in 37 levels): start points.
//   f32 rotation[9]   a 3x3 matrix, rows, yaw only (the middle row is about
//                     0,1,0); yaw = atan2(m[2], m[8]), as the game computes it
//   f32 position[3]
//   u32 index         0..30; story levels have 0 and 1 (players 1 and 2)
//   u32 0

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace jddvd::asura {

struct Entity {
    std::uint32_t id = 0;
    std::uint16_t type = 0;
    std::uint16_t flags = 0;
    bool placed = false;               // the placement block was found
    std::size_t placementOffset = 0;   // byte offset of the u32 6 before the position
    std::array<float, 3> position{};
    std::array<float, 4> rotation{0, 0, 0, 1}; // x, y, z, w
    float placementValue = 0;          // the float after the rotation
    // The first word of the 40-byte tail every placed object ends in (props,
    // doors and other movers alike): the hash a rigid mesh carries (its SHAP
    // source path), so the model it shows. 0 when the tail is not there.
    // Check it against the meshes before using it.
    std::uint32_t modelHash = 0;
    // The model block's next three words (0x4513B0 keeps them with the
    // hash; props leave them 0). An animated object names its multi-part
    // model by its name's hash (asura::textHash: SP_00's lift buttons
    // "door_button") and the clip it starts in ("door_button_off"); the
    // third word is not identified yet.
    std::uint32_t modelHier = 0, modelAnim = 0, modelExtra = 0;
    std::string name;                  // the first embedded name, if any (e.g. "Hostage_CasualFemale")

    // Movers (type 0x13: doors, lifts), as the original reads them (0x44F790,
    // docs/SCRIPTING.md "Movers"). After the id and type: u32 1 and u32 0 or 1
    // (the base entity), u32 version (4 in the shipped data), the closed
    // position, the open position, f32 travel time in seconds, u32 flags
    // (only bits 0-5 mean anything: the rest is uninitialised in the data),
    // then nine sound ids (version 1 and up: open start, loop, stop; close
    // start, loop, stop; lock, unlock, denied), a counted list of linked
    // mover ids (version 2 and up) and a counted list of portal ids
    // (versions 3 and 4). Data space, as stored.
    bool mover = false;
    std::array<float, 3> moverStart{}, moverEnd{};
    float moverTime = 0;
    std::uint32_t moverFlags = 0; // masked with 0x3F: 1 locked, 2 open, 4 moving, 8 denied, 0x10/0x20 portals
    // The object-flags block after the mover record (reader 0x4B7510): u32
    // count, then a flags word when count >= 1. Bit 0 lets the player use
    // the door (getter 0x4B5250, use 0x4B51F0); a count of 0 clears it.
    std::uint32_t objectFlags = 0;
    bool usable = false;
    std::array<std::uint32_t, 9> moverSounds{};
    std::vector<std::uint32_t> moverLinked, moverPortals;

    // Lifts (type 0x15; built by 0x4B5B70, class 0x4B5920, 0xB4 bytes).
    // The lift carries a path follower (0x450500, docs/SCRIPTING.md
    // "Lifts") whose reader (0x450910) takes, after the id, the type and
    // the lift's own u32 0: u32 version (2 in the shipped data; 1 has no
    // separate previous position, timer or third sound), then u32 stop
    // count, f32 speed (units a second), u32 flags (bit 0 enabled, bit 1
    // moving, bit 2 goes back and forth by itself), u32 the stop it heads
    // for, f32 where it is (a stop index, fractional between stops), f32
    // where it was, f32 a timer and three sound ids, then the stops (data
    // space). SP_00's lift: two stops, speed 1, enabled, at stop 1 (the
    // top), sounds 506 507 508.
    bool lift = false;
    std::vector<std::array<float, 3>> liftStops;
    float liftSpeed = 1, liftPosition = 0;
    std::uint32_t liftFlags = 0, liftTarget = 0;
    std::array<std::uint32_t, 3> liftSounds{};

    // Buttons (type 0x17, 0xA8 bytes; built by 0x4B8180, class 0x4B7EC0 on
    // the placed-object base 0x4B79D0; vtable 0x5EF640). Its switch part
    // (engine class 0x17, 0x452E20; reader 0x4530B0) follows the lift-like
    // own word and a version word: f32 a timer (100), u32 a sound id (505
    // in SP_00, inferred: played when pressed), u32 (0), u32 flags (bit 0
    // enabled, bit 2 toggles between two lists, bit 3 the toggle's state),
    // then u16 the list it sends when pressed and u16 the list a toggle's
    // second press sends (0xFFFF none). docs/SCRIPTING.md 5b.
    bool button = false;
    float buttonTimer = 0;
    std::uint32_t buttonSound = 0, buttonFlags = 0;
    std::uint16_t buttonList = 0xFFFF, buttonListOff = 0xFFFF;

    // Pickups (type 8, built by 0x4B62A0, class 0x4B5F80; reader 0x4B6320
    // from byte 8): u32 version; version 3: i32 rounds, u32 (999 in every
    // sample; not identified); version 2: i32 rounds; version 0/1: no
    // rounds (the gun's clip size, 0x4EEF60). Then the item block
    // (0x4520E0): u32 version 0..2, u32 the item kind, and with version >= 1
    // and 2 one and two more words (two hashes in ar_01; not identified).
    // The kind maps to a weapon (pickupWeapon, game/Weapons.hpp).
    bool pickup = false;
    std::uint32_t pickupVersion = 0, pickupKind = 0;
    std::int32_t pickupRounds = -1; // -1: the gun's clip size

    // Item spawners (type 0x801C, 68 bytes; built by 0x4DA960 on the
    // placed-object base 0x455740, whose constructor sets a 30.0 at +0x24):
    // from byte 8 the item block (0x4520E0: u32 version 0..2, u32 the item
    // kind, then one or two words), then u32 1, two words (hashes or
    // leftovers), u32 0, u32 0, u32 1, u32 0, a word, f32 1.0, u32 0 (not
    // identified), and the position (data space) in the last 12 bytes.
    // SP_00's three stand at the weapon table's markers with kinds 1, 3
    // and 8 (Lawgiver, shotgun, Law Rod), as the tannoys name them; the
    // deathmatch and arcade levels hold 7..56 each. The position goes into
    // `position` (`placed` stays false).
    bool spawner = false;
    std::uint32_t spawnerKind = 0;

    // Moving targets (type 0x8007, 0xAC bytes; built by 0x4B1C50, class
    // 0x4B1730 on the placed-object base; four in SP_00's firing range).
    // From byte 8, in the order its save writer 0x4B1FF0 keeps them: u32
    // version 1, u32 mode (0 still, 1 to a point then still, 2 round the
    // points: its update 0x4B1D20), u32 the point it heads for, u32 the
    // last point reached, u32 the point count, a word, five words (four
    // -999.9 and one not identified), then per point x, y, z (data space)
    // and a speed (units a second); the placed-object block follows, whose
    // float after the rotation is its health (20 in SP_00).
    bool target = false;
    std::uint32_t targetMode = 0, targetPoint = 0;
    std::vector<std::array<float, 4>> targetPoints;

    // A placed object's event table: (event, stored-message list) pairs.
    // Read after the 40-byte block that holds the model hash: its last word
    // is the count (ours: inferred from the layout, see docs/SCRIPTING.md).
    // Movers fire 5 open started, 6 opened, 7 close started, 8 closed.
    std::vector<std::pair<std::uint16_t, std::uint16_t>> events;

    // Glass panes (type 6, 0x140 bytes in memory; 345 in 16 files). After
    // the id and type: u32 0, u32 4, f32 width, f32 height, a 3x3 matrix
    // (row by row) whose first column runs along the pane's width and whose
    // second along its height, the corner it starts from (data space), a
    // colour (0xAARRGGBB: SP_00's are 0x80AFAFFF, half see-through and
    // bluish), eight floats (0 1 0 1 0 0 1 1 in every sample: read here as
    // the u and v ranges, inferred), u32 1, then the texture's path.
    // Checked on two samples: corner + width/2 * column 0 + height/2 *
    // column 1 is the placement position, the pane's middle. Not traced in
    // the export (the reader is a virtual call): ours, from the data.
    bool glass = false;
    float glassWidth = 0, glassHeight = 0;
    std::array<float, 3> glassCorner{}, glassAlong{}, glassUp{};
    std::uint32_t glassColour = 0xFFFFFFFF;
    std::array<float, 8> glassUv{};
    std::string glassTexture;

    // Music cues (type 0x18, 32 bytes, 106 in 37 files; built by 0x447930
    // from the loader 0x435C70). After the id and type the original reads
    // the base entity (0x446AC0): u32 version, then (unless the version is
    // 1) u32 "starts enabled"; then u32 version, u32 track, f32 fade and,
    // when that version is above 0, u32 loop (else loop = 1). On message 5
    // ("trigger", 0x446900), when enabled, it sends itself message 0x35
    // (0x4479A0): the fade is copied from the f32; track and loop from the
    // other two words (their order in the message is read in report 37).
    // Enable and disable are messages 3 and 4. Example, ar_01: track 35,
    // fade 0.5, loop 1, enabled.
    bool musicCue = false;
    bool musicEnabled = false;
    std::uint32_t musicTrack = 0;
    float musicFade = 0;
    bool musicLoop = true;

    // Cutscene trigger (type 3, 0x4459B0; docs/SCRIPTING.md): u32 version,
    // the cutscene's name, flags (version >= 1; version 0 means 1), a time
    // (version >= 4). Flags bit 0: play at level start (when the cutscene
    // allows autoplay). Where the version word sits is found by looking
    // for a name after it (0x4459B0 reads from its own data start, which
    // the report's dump of SP_Menu pins down).
    bool cutsceneTrigger = false;
    std::string cutsceneName;
    std::uint32_t cutsceneFlags = 0;
    float cutsceneTime = 0;
};

inline constexpr std::uint16_t kCutsceneEntity = 3;
inline constexpr std::uint16_t kMoverEntity = 0x13;
inline constexpr std::uint16_t kLiftEntity = 0x15;
inline constexpr std::uint16_t kButtonEntity = 0x17;
inline constexpr std::uint16_t kPickupEntity = 8;
inline constexpr std::uint16_t kSpawnerEntity = 0x801C;
inline constexpr std::uint16_t kTargetEntity = 0x8007;
inline constexpr std::uint16_t kGlassEntity = 6;
inline constexpr std::uint16_t kMusicEntity = 0x18;

// Throws std::runtime_error when the chunk is shorter than 8 bytes.
[[nodiscard]] Entity decodeENTI(std::span<const std::byte> payload);

struct StartPoint {
    std::array<float, 9> rotation{1, 0, 0, 0, 1, 0, 0, 0, 1}; // rows
    std::array<float, 3> position{};
    std::uint32_t index = 0;
    // Yaw in radians: the matrix's third row as the forward direction.
    [[nodiscard]] float yaw() const;
};

// Player data (plrd v3, two per level: player 0 and 1), read by 0x551ED0
// into the table at 0x67D3A0 (11 words per player; defaults 0x4ABA90: a
// Lawgiver with {4, 64, 5}, health 100, the meter 25, lives 0, the word
// at +0x24 3). After the chunk header: f32 health, f32 the 0..25 meter,
// u32 lives (player +0x5C), u32 weapon count, u32 player index, u32 flags
// (bit 0 health, 1 meter, 2 lives, 3 weapons, 4 a word (+0x24: 3 by
// default, 0 in SP_00; not identified), 5 a word (+0x28: varies in the
// arena levels; not identified)), then per weapon {u32 weapon id (3 =
// none), u32 rounds in the clip, u32 spare clips}, then the flag-4 and
// flag-5 words when set. The player constructor (0x4ABD80) gives slot i
// its weapon, clip-size x spare clips rounds and the clip's rounds.
struct PlayerData {
    float health = 100, meter = 25;
    std::uint32_t lives = 0, player = 0, flags = 0;
    struct Slot {
        std::uint32_t weapon = 3, rounds = 0, clips = 0;
    };
    std::vector<Slot> weapons;
    std::uint32_t word24 = 3, word28 = 0;
};
// Throws std::runtime_error when the payload is too short for its flags.
[[nodiscard]] PlayerData decodePLRD(std::span<const std::byte> payload);

// Throws std::runtime_error unless version 3 with 56 bytes.
[[nodiscard]] StartPoint decodeSTPS(std::uint32_t version, std::span<const std::byte> payload);

// Yaw in radians of a rotation, as the angle of its rotated +z axis in the
// x/z plane (atan2(x, z)).
[[nodiscard]] float entityYaw(const std::array<float, 4>& q);

} // namespace jddvd::asura
