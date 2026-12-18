#pragma once
// Tannoys (ENTI type 0x8016): a spoken announcement or a line of Control's
// voice, played when the level script sends message 3 (docs/SCRIPTING.md).
//
// Constructor 0x4B8370, record reader 0x4B86B0, message handler 0x4B8500.
// The record, after the id and the type word: u32 version, then
//   v4: u32 line, f32 a0, f32 a1, f32 b0, f32 b1, u32 bits (bit 0 a-on,
//       bit 1 b-on, bit 2 flag c, bit 3 playing)
//   v3: u32 line, u32 a-on, f32 a0, f32 a1, u32 b-on, f32 b0, f32 b1,
//       u32 bytes (c, playing)
//   v2: as v3, the last word only c
//   v1: u32 line, u32 a-on, f32 a0, f32 a1
//   v0: u32 (unused), f32 a0, f32 a1; the line is 0x150 and a is on
// then the object-flags block (0x4B7510) and the placement.
//
// The line numbers the tannoy text table ("tannoy",
// misc\l_text\tannoy\t_En.asr) and the speech id 22000 + line: the level loader 0x515890
// preloads exactly the speech ids 22000 + n that the level's tannoys use
// (SP_00, level 0: 22094..22122 and 22171..22175, Control's training
// lines), and those speech resources are named
// "\sounds\spch_en\scripted\00_training\...\justice_dep_control_scripted00_*"
// and "...\vo\tannoys\...". Message 3 starts it once (sets "playing" and
// posts 0x8067 with every field), 4 stops it (0x806C). What the two
// distance pairs and flag c do is in the 0x8067 handler, which the export
// lacks; we take a pair that is on as the near / far distances of the
// sound (inferred).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace jddvd::asura {

constexpr std::uint16_t kTannoyEntity = 0x8016;
constexpr std::uint32_t kTannoySpeechBase = 22000;
constexpr std::uint32_t kScriptedSpeechBase = 24000; // NPC script lines (0x8008/0x8009): 24000 + line

struct TannoyRecord {
    std::uint32_t version = 0;
    std::uint32_t line = 0;
    bool aOn = false;
    float a0 = 0, a1 = 0;
    bool bOn = false;
    float b0 = 0, b1 = 0;
    bool c = false;
    bool playing = false;
};

// Null when `p` is not a type 0x8016 record or is too short.
std::optional<TannoyRecord> decodeTannoy(std::span<const std::byte> p);

} // namespace jddvd::asura
