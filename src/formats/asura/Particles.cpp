#include "formats/asura/Particles.hpp"

#include <cstring>

namespace jddvd::asura {

std::optional<ParticleEmitterRecord> decodeParticleEmitter(std::span<const std::byte> p) {
    if (p.size() < 12) return std::nullopt;
    auto u32 = [&](std::size_t at) {
        std::uint32_t v = 0;
        std::memcpy(&v, p.data() + at, 4);
        return v;
    };
    if ((u32(4) & 0xFFFF) != kParticleEntity) return std::nullopt;
    ParticleEmitterRecord r;
    r.version = u32(8);
    const std::size_t words = r.version == 4 ? 0x40 : r.version == 3 ? 0x3F : 0;
    if (words == 0 || p.size() < 12 + words * 4) return std::nullopt;
    auto w = [&](std::size_t i) { return i < words ? u32(12 + i * 4) : 0u; };
    auto f = [&](std::size_t i) {
        const auto v = w(i);
        float x = 0;
        std::memcpy(&x, &v, 4);
        return x;
    };
    auto byte = [&](std::size_t i, int b) { return ((w(i) >> (8 * b)) & 0xFF) != 0; };
    for (int i = 0; i < 3; ++i) {
        r.position[i] = f(i);
        r.direction[i] = f(3 + i);
        r.windDirection[i] = f(37 + i);
        r.attachOffset[i] = f(43 + i);
    }
    r.speed = f(6);
    r.rate = f(7);
    r.lifetime = f(8);
    r.spread = f(9);
    r.endless = byte(10, 0);
    r.unknownB1 = byte(10, 1);
    r.startsOn = byte(10, 2);
    auto& t = r.templ;
    t.word0 = w(11);
    for (int i = 0; i < 4; ++i) {
        t.uv[i] = f(12 + i);
        t.startColour[i] = f(20 + i);
        t.endColour[i] = f(24 + i);
    }
    t.lifeRate = f(16);
    t.startSize = f(17);
    t.endSize = f(18);
    t.blend = w(19);
    // One word per flag, in the order 0x454670 packs them.
    constexpr std::uint32_t bits[8] = {8, 0x40, 1, 0x20, 0x100, 0x10, 2, 0x80};
    for (int i = 0; i < 8; ++i)
        if (w(28 + i) & 1) t.flags |= bits[i];
    r.wind = byte(36, 0);
    r.gusts = byte(36, 1);
    r.turbulence = byte(36, 2);
    r.windSpeed = f(40);
    r.windSpeedMax = f(41);
    r.attachTo = w(42);
    for (int i = 0; i < 9; ++i) r.attachRotation[i] = f(46 + i);
    r.byChance = byte(55, 0);
    r.chance = f(56);
    r.named = byte(57, 0);
    if (r.named) {
        // 16 characters from the second byte of p57.
        const std::size_t at = 12 + 57 * 4 + 1;
        for (std::size_t k = 0; k < 16 && at + k < p.size(); ++k) {
            const auto ch = static_cast<char>(p[at + k]);
            if (ch == 0) break;
            r.templateName += ch;
        }
    }
    r.gravity = f(62);
    r.startAge = words > 63 ? f(63) : 0.0f;
    // An unnamed template never collides (0x454670 clears the bit).
    if (!r.named) t.flags &= ~ParticleTemplate::kCollide;
    return r;
}

} // namespace jddvd::asura
