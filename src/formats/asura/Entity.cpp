#include "formats/asura/Entity.hpp"

#include <cctype>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace jddvd::asura {

namespace {

std::uint32_t u32(std::span<const std::byte> p, std::size_t at) {
    std::uint32_t v = 0;
    std::memcpy(&v, p.data() + at, 4);
    return v;
}

float f32(std::span<const std::byte> p, std::size_t at) {
    float v = 0;
    std::memcpy(&v, p.data() + at, 4);
    return v;
}

} // namespace

Entity decodeENTI(std::span<const std::byte> p) {
    if (p.size() < 8) throw std::runtime_error("ENTI: shorter than 8 bytes");
    Entity e;
    e.id = u32(p, 0);
    const auto typeWord = u32(p, 4);
    e.type = static_cast<std::uint16_t>(typeWord & 0xFFFF);
    e.flags = static_cast<std::uint16_t>(typeWord >> 16);
    // Placement block: 6, position[3], rotation[4], value: 36 bytes.
    for (std::size_t at = 8; at + 36 <= p.size(); at += 4) {
        if (u32(p, at) != 6) continue;
        std::array<float, 3> pos{f32(p, at + 4), f32(p, at + 8), f32(p, at + 12)};
        std::array<float, 4> q{f32(p, at + 16), f32(p, at + 20), f32(p, at + 24), f32(p, at + 28)};
        bool ok = true;
        for (float v : pos) ok &= std::isfinite(v) && std::fabs(v) < 1e5f;
        float n = 0;
        for (float v : q) { ok &= std::isfinite(v); n += v * v; }
        if (!ok || std::fabs(n - 1.0f) > 0.02f) continue;
        e.placed = true;
        e.placementOffset = at;
        e.position = pos;
        e.rotation = q;
        e.placementValue = f32(p, at + 32);
        break;
    }
    if (e.type == kMoverEntity && p.size() >= 52 && u32(p, 8) == 1) {
        const auto version = u32(p, 16);
        for (std::size_t i = 0; i < 3; ++i) {
            e.moverStart[i] = f32(p, 20 + i * 4);
            e.moverEnd[i] = f32(p, 32 + i * 4);
        }
        e.moverTime = f32(p, 44);
        e.moverFlags = u32(p, 48) & 0x3F;
        std::size_t at = 52;
        bool ok = version <= 4 && std::isfinite(e.moverTime);
        for (std::size_t i = 0; i < 3; ++i) ok &= std::isfinite(e.moverStart[i]) && std::isfinite(e.moverEnd[i]);
        auto list = [&](std::vector<std::uint32_t>& out) {
            if (!ok || at + 4 > p.size()) { ok = false; return; }
            const auto n = u32(p, at);
            at += 4;
            if (n > 64 || at + n * 4 > p.size()) { ok = false; return; }
            for (std::uint32_t i = 0; i < n; ++i, at += 4) out.push_back(u32(p, at));
        };
        if (version == 0) e.moverFlags &= ~0x8u;
        else if (at + 36 <= p.size()) {
            for (std::size_t i = 0; i < 9; ++i) e.moverSounds[i] = u32(p, at + i * 4);
            at += 36;
        } else ok = false;
        if (version >= 2) list(e.moverLinked);
        if (version >= 3) list(e.moverPortals);
        if (version < 3) e.moverFlags = (e.moverFlags | 0x10) & ~0x20u;
        if (version == 3) e.moverPortals.clear(); // read and dropped, as the original
        e.mover = ok;
    }
    if (e.type == kMusicEntity && p.size() >= 28 && u32(p, 8) != 1) {
        e.musicEnabled = (u32(p, 12) & 1) != 0;
        const auto version = u32(p, 16);
        e.musicTrack = u32(p, 20);
        e.musicFade = f32(p, 24);
        e.musicLoop = (version > 0 && p.size() >= 32) ? (u32(p, 28) & 0xFF) != 0 : true;
        e.musicCue = std::isfinite(e.musicFade) && e.musicTrack < 256;
    }
    // Every placed object carries a 40-byte block after its placement that
    // opens with its model hash: hash, 0, 0, 0, 1, -1, 64 or 65, 2, 0, count
    // (the round 29 report, across types 7, 8, 0x13, 0x15, 0x17, 0x8004 and
    // 0x8009). Searched for, since what comes before it varies in length.
    if (e.placed) {
        for (std::size_t t = e.placementOffset + 36; t + 40 <= p.size(); t += 4) {
            if (u32(p, t + 4) != 0 || u32(p, t + 8) != 0 || u32(p, t + 12) != 0 || u32(p, t + 16) != 1 || u32(p, t + 20) != 0xFFFFFFFFu) continue;
            e.modelHash = u32(p, t);
            const auto n = u32(p, t + 36);
            if (n > 0 && n <= 64 && t + 40 + n * 4 == p.size())
                for (std::uint32_t i = 0; i < n; ++i) {
                    const auto w = u32(p, t + 40 + i * 4);
                    e.events.emplace_back(static_cast<std::uint16_t>(w & 0xFFFF), static_cast<std::uint16_t>(w >> 16));
                }
            break;
        }
    }
    // First run of 6+ name characters.
    std::string cur;
    for (std::size_t i = 8; i <= p.size() && e.name.empty(); ++i) {
        const int ch = i < p.size() ? static_cast<unsigned char>(p[i]) : 0;
        if (std::isalnum(ch) || ch == '_' || ch == ' ' || ch == '-' || ch == '\\' || ch == '.') cur += static_cast<char>(ch);
        else {
            if (ch == 0 && cur.size() >= 6) e.name = cur;
            cur.clear();
        }
    }
    return e;
}

StartPoint decodeSTPS(std::uint32_t version, std::span<const std::byte> p) {
    if (version != 3 || p.size() != 56) throw std::runtime_error("STPS: expected version 3, 56 bytes");
    StartPoint s;
    for (std::size_t i = 0; i < 9; ++i) s.rotation[i] = f32(p, i * 4);
    for (std::size_t i = 0; i < 3; ++i) s.position[i] = f32(p, 36 + i * 4);
    s.index = u32(p, 48);
    return s;
}

// Same as the game's matrix-to-angles routine: yaw from the third column.
float StartPoint::yaw() const { return std::atan2(rotation[2], rotation[8]); }

float entityYaw(const std::array<float, 4>& q) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    // The rotated +z axis: (2(xz + wy), 2(yz - wx), 1 - 2(x^2 + y^2)).
    return std::atan2(2 * (x * z + w * y), 1 - 2 * (x * x + y * y));
}

} // namespace jddvd::asura
