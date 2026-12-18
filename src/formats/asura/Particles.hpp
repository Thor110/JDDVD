#pragma once
// Particle emitters (ENTI type 0xA) and their templates, as the original
// reads them (docs/EFFECTS.md).
//
// The record, after the id and the type word: u32 version (4: 0x40 words
// follow, 268 bytes in all; 3: 0x3F words, the last one then 0). The
// entity (0x454670) and the proxy the factory builds beside it in single
// player (0x453900, which makes the particle system in 0x453760) both read
// it. Words p0.. after the version:
//
//   p0..p2   position (data space)
//   p3..p5   direction
//   p6       speed along the direction
//   p7       particles per second
//   p8       how long the system emits, in seconds (unless endless)
//   p9       spread: random velocity added on each axis, (r - 0.5) x spread
//   p10      bytes: endless (b0), unknown (b1), starts on (b2)
//   p11      template word 0 (use unknown)
//   p12..p15 texture rectangle on specialfx\partclfx.tga: u0, v0, u1, v1
//   p16      life lost per second (life starts at 1)
//   p17,p18  size (half the quad's side) at birth and at death
//   p19      blend mode (0x478940; 5 = source alpha, one)
//   p20..p23 colour at birth (r, g, b, a)
//   p24..p27 colour at death
//   p28..p35 template flags, one word each: 8 colour fades, 0x40 particles
//            collide (cleared for an unnamed template by 0x454670), 1, 0x20
//            stretched along the motion, 0x100 random spin, 0x10 size
//            fades, 2 gravity, 0x80 drag
//   p36      bytes: wind on (b0), gusts (b1), turbulence (b2)
//   p37..p39 wind direction
//   p40,p41  wind speed: start and lowest, highest
//   p42      object the emitter follows (999: none)
//   p43..p45 offset from that object
//   p46..p54 rotation from that object (3x3)
//   p55      byte: spawn by chance
//   p56      the chance (0..1)
//   p57..p61 byte: named template; then its 16-character name
//   p62      gravity (data space: + is down)
//   p63      seconds already gone at the start (version 4)

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace jddvd::asura {

struct ParticleTemplate {
    std::uint32_t word0 = 0;
    std::array<float, 4> uv{0, 0, 1, 1};     // u0, v0, u1, v1
    std::uint32_t blend = 5;
    float lifeRate = 1;                      // life lost per second
    float startSize = 1, endSize = 1;
    std::array<float, 4> startColour{1, 1, 1, 1}, endColour{1, 1, 1, 1};
    std::uint32_t flags = 0;

    static constexpr std::uint32_t kGravity = 2, kColourFades = 8, kSizeFades = 0x10, kStretch = 0x20, kCollide = 0x40,
                                   kDrag = 0x80, kRandomSpin = 0x100;
};

struct ParticleEmitterRecord {
    std::uint32_t version = 4;
    std::array<float, 3> position{}, direction{};
    float speed = 0, rate = 0, lifetime = 0, spread = 0;
    bool endless = false, unknownB1 = false, startsOn = false;
    bool wind = false, gusts = false, turbulence = false;
    std::array<float, 3> windDirection{};
    float windSpeed = 0, windSpeedMax = 0;
    std::uint32_t attachTo = 999;
    std::array<float, 3> attachOffset{};
    std::array<float, 9> attachRotation{1, 0, 0, 0, 1, 0, 0, 0, 1};
    bool byChance = false;
    float chance = 1;
    bool named = false;
    std::string templateName;
    float gravity = 0;
    float startAge = 0;
    ParticleTemplate templ;
};

inline constexpr std::uint16_t kParticleEntity = 0xA;

// The record from an ENTI payload (id and type word first). Empty when the
// type is not 0xA, the version is not 3 or 4, or the payload is short.
[[nodiscard]] std::optional<ParticleEmitterRecord> decodeParticleEmitter(std::span<const std::byte> payload);

} // namespace jddvd::asura
