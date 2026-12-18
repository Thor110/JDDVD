#pragma once
// Cutscenes: the CUTS, CTAC, CTTR, CTAT and CTEV level chunks
// (docs/FORMATS.md "Cutscenes"). Layout as the original's readers take it
// (the chunk dispatcher around 0x438B00 and the per-type readers reached
// through their vtables), checked against real chunks from ar_03.
//
// The chunks come in file order and belong together: a CUTS, then for each
// of its actors a CTAC followed by that actor's CTTR tracks and CTAT
// attachments, then the cutscene's CTEV events. A CUTS whose name was seen
// already is skipped with everything after it until the next CUTS.
//
// Strings are NUL-terminated and padded to 4 bytes, always with at least one
// NUL ((length + 4) & ~3 bytes). Positions are in the data's space (y down).

#include "formats/asura/Animation.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace jddvd::asura {

// One motion track (CTTR): keys with absolute cutscene times.
struct CutsceneTrack {
    std::string name;                // the actor's name again
    std::vector<Vec3> positions;
    std::vector<float> times;        // seconds on the cutscene clock, ascending
    std::vector<std::uint32_t> keyFlags; // bit 0: the segment from this key is linear
    std::vector<float> holds;        // seconds the actor stays at each key (header flag bit 0), else empty
    std::uint32_t flags = 0;         // 1 blend into the next track, 2 key rotations only, 4 roll from keys,
                                     // 8 keep the tangent's pitch, 0x10 looping time, 0x20 closed path
    std::vector<Quat> rotations;     // x, y, z, w per key
};

// An attachment (CTAT) on its actor's bone.
struct CutsceneAttachment {
    std::uint32_t type = 0;          // 0 model, 1 mesh, 2 another actor, 3 a level object, 4 corona
    std::string bone, label;
    std::uint32_t id = 0;            // named by CTEV 6/7
    std::uint32_t flags = 0;         // bit 0: attached when the cutscene starts
    std::uint32_t value0 = 0, value1 = 0; // type 0: char and anim index; 1: mesh; 3: level object id
    std::string actor;               // type 2
};

// An actor (CTAC).
struct CutsceneActor {
    enum Type : std::uint32_t { Camera = 0, CameraTarget = 1, Model = 2, Prop = 3 };
    std::uint32_t type = 0;
    std::string name;
    std::uint32_t objectId = 999;
    // Model actors: indices into the cutscene's tables (-1 none), the
    // default clip's flags (bit 0 loop) and parameter, the attachment count.
    std::int32_t charIndex = -1, animIndex = -1;
    std::uint32_t animFlags = 0, animParam = 0, attachCount = 0;
    std::uint32_t propHash = 0;      // prop actors
    std::uint32_t declaredTracks = 0;
    std::vector<CutsceneTrack> tracks;
    std::vector<CutsceneAttachment> attachments;
};

// A timed event (CTEV).
struct CutsceneEvent {
    std::uint32_t type = 0;          // 0 play a clip, 2 camera field of view, 3 layered clip, 4 logic signal, 6/7 attachment on/off
    float time = 0;
    std::string actor;
    std::uint32_t animFlags = 0;     // types 0 and 3
    float blend = 0;
    std::int32_t animIndex = -1;
    float speed = 1, duration = 0;   // type 3
    std::uint32_t value = 0;         // type 4 signal id, types 6/7 attachment id
    float fovBlend = 0, fovDegrees = 0; // type 2: the camera's field of view (full horizontal angle) over fovBlend seconds
    // Type 9, a beam (the original's beam pool, 0x41D6B0; docs/CUTSCENES.md):
    // from and to in data space, a mode word (meaning unknown), then the
    // beam's parameters as the pool takes them: width at full life and at
    // the end, speeds of the two ends along the beam, fade rate, texture
    // quarter, then colours (start and end of the beam, at full life and
    // at the end). Unread entries keep the original's defaults.
    std::array<float, 3> beamFrom{}, beamTo{};
    std::uint32_t beamMode = 0;
    std::array<float, 22> beam{0.1f, 0.1f, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
};

struct Cutscene {
    std::string name, folder, audio;
    std::uint32_t declaredActors = 0, declaredEvents = 0;
    float length = 0;                // seconds; 0 runs until stopped
    // Index tables: entry i is empty when the data has none.
    std::vector<std::string> charNames, charPaths, animNames, animPaths;
    std::uint32_t flags = 0;         // 1 length from the last tracks, 2 loop, 4 letterbox, 8 may autoplay
    float fov = 1.309f;              // full angle, radians
    std::vector<CutsceneActor> actors;
    std::vector<CutsceneEvent> events;

    [[nodiscard]] const CutsceneActor* actor(std::string_view name) const; // case-insensitive
};

// One chunk as the index gives it: tag, version, the header's fourth word,
// and the payload (after the 16-byte header).
struct CutsceneChunk {
    std::string tag;
    std::uint32_t version = 0;
    std::uint32_t headerFlags = 0;
    std::span<const std::byte> payload;
};

// Builds the cutscenes from the chunks of one level, in file order. Chunks
// that do not decode are skipped; `errors` counts them when given.
[[nodiscard]] std::vector<Cutscene> decodeCutscenes(std::span<const CutsceneChunk> chunks, std::size_t* errors = nullptr);

} // namespace jddvd::asura
