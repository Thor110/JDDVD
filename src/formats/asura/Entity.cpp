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
    if (e.type == kGlassEntity && p.size() >= 116 && u32(p, 12) == 4) {
        e.glassWidth = f32(p, 16);
        e.glassHeight = f32(p, 20);
        for (std::size_t i = 0; i < 3; ++i) {
            e.glassAlong[i] = f32(p, 24 + i * 12);     // column 0
            e.glassUp[i] = f32(p, 24 + i * 12 + 4);    // column 1
            e.glassCorner[i] = f32(p, 60 + i * 4);
        }
        e.glassColour = u32(p, 72);
        for (std::size_t i = 0; i < 8; ++i) e.glassUv[i] = f32(p, 76 + i * 4);
        for (std::size_t at = 112; at < p.size() && p[at] != std::byte{0}; ++at) e.glassTexture.push_back(static_cast<char>(p[at]));
        bool ok = std::isfinite(e.glassWidth) && std::isfinite(e.glassHeight) && e.glassWidth > 0 && e.glassHeight > 0 && e.glassWidth < 1000 && e.glassHeight < 1000;
        for (std::size_t i = 0; i < 3; ++i) ok &= std::isfinite(e.glassCorner[i]) && std::fabs(e.glassAlong[i]) <= 1.01f && std::fabs(e.glassUp[i]) <= 1.01f;
        for (float v : e.glassUv) ok &= std::isfinite(v);
        e.glass = ok && !e.glassTexture.empty();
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
        // Object flags (0x4B7510): u32 count; a flags word if count >= 1;
        // with flags bit 0 an 11-word block follows. Bit 0 is the wrapper's
        // "usable" bit (+0x28): a count of 0 clears it. In every SP_00 and
        // SP_02 door the words before the placement leave no room for the
        // 11-word block, so none of them is usable: the level script drives
        // them, as in the original.
        if (ok && e.placed && at + 4 <= e.placementOffset) {
            if (u32(p, at) >= 1 && at + 8 <= e.placementOffset) e.objectFlags = u32(p, at + 4);
            e.usable = (e.objectFlags & 1) != 0;
        }
        e.mover = ok;
    }
    if (e.type == kLiftEntity && p.size() >= 16 && (u32(p, 12) == 1 || u32(p, 12) == 2)) {
        // The path follower's block (0x450910); version 1 is 8 words, with
        // the position doubling as the previous one and no timer.
        const auto version = u32(p, 12);
        const std::size_t words = version == 2 ? 10 : 8;
        std::size_t at = 16;
        if (at + words * 4 <= p.size()) {
            const auto count = u32(p, at);
            e.liftSpeed = f32(p, at + 4);
            e.liftFlags = u32(p, at + 8);
            e.liftTarget = u32(p, at + 12);
            e.liftPosition = f32(p, at + 16);
            const std::size_t sounds = at + (version == 2 ? 28 : 20);
            for (std::size_t i = 0; i < 3; ++i) e.liftSounds[i] = u32(p, sounds + i * 4);
            at += words * 4;
            bool ok = count >= 1 && count <= 64 && at + count * 12 <= p.size() && std::isfinite(e.liftSpeed) && std::isfinite(e.liftPosition);
            for (std::uint32_t i = 0; ok && i < count; ++i, at += 12) {
                std::array<float, 3> s{f32(p, at), f32(p, at + 4), f32(p, at + 8)};
                for (float v : s) ok &= std::isfinite(v) && std::fabs(v) < 1e5f;
                e.liftStops.push_back(s);
            }
            if (ok && e.liftTarget >= count) e.liftTarget = count - 1;
            e.lift = ok;
            if (!ok) e.liftStops.clear();
        }
    }
    if (e.type == kButtonEntity && p.size() >= 36) {
        // 0x4B80D0 skips the own word (8), 0x4530B0 the version (12).
        e.buttonTimer = f32(p, 16);
        e.buttonSound = u32(p, 20);
        e.buttonFlags = u32(p, 28);
        const auto lists = u32(p, 32);
        e.buttonList = static_cast<std::uint16_t>(lists & 0xFFFF);
        e.buttonListOff = static_cast<std::uint16_t>(lists >> 16);
        e.button = std::isfinite(e.buttonTimer);
    }
    if (e.type == kPickupEntity && p.size() >= 16) {
        const auto version = u32(p, 8);
        std::size_t at = 12;
        if (version == 3 && p.size() >= 20) {
            e.pickupRounds = static_cast<std::int32_t>(u32(p, 12));
            at = 20;
        } else if (version == 2) {
            e.pickupRounds = static_cast<std::int32_t>(u32(p, 12));
            at = 16;
        } else if (version > 3) {
            at = p.size();
        }
        if (at + 8 <= p.size() && u32(p, at) <= 2) {
            e.pickupVersion = version;
            e.pickupKind = u32(p, at + 4);
            e.pickup = true;
        }
    }
    if (e.type == kSpawnerEntity && !e.placed && p.size() >= 32 && u32(p, 8) <= 2) {
        const std::array<float, 3> pos{f32(p, p.size() - 12), f32(p, p.size() - 8), f32(p, p.size() - 4)};
        bool ok = true;
        for (float v : pos) ok &= std::isfinite(v) && std::fabs(v) < 1e5f;
        if (ok) {
            e.spawner = true;
            e.spawnerKind = u32(p, 12);
            e.position = pos;
        }
    }
    if (e.type == kTargetEntity && p.size() >= 52 && u32(p, 8) == 1) {
        const auto count = u32(p, 24);
        if (count > 0 && count <= 64 && 52 + 16ull * count <= p.size()) {
            e.target = true;
            e.targetMode = u32(p, 12);
            e.targetPoint = u32(p, 16);
            for (std::uint32_t i = 0; i < count; ++i) {
                const std::size_t at = 52 + 16ull * i;
                e.targetPoints.push_back({f32(p, at), f32(p, at + 4), f32(p, at + 8), f32(p, at + 12)});
            }
        }
    }
    if (e.type == kMusicEntity && p.size() >= 28 && u32(p, 8) != 1) {
        e.musicEnabled = (u32(p, 12) & 1) != 0;
        const auto version = u32(p, 16);
        e.musicTrack = u32(p, 20);
        e.musicFade = f32(p, 24);
        e.musicLoop = (version > 0 && p.size() >= 32) ? (u32(p, 28) & 0xFF) != 0 : true;
        e.musicCue = std::isfinite(e.musicFade) && e.musicTrack < 256;
    }
    if (e.type == kCutsceneEntity) {
        for (std::size_t at = 8; at <= 16 && at + 8 <= p.size() && !e.cutsceneTrigger; at += 4) {
            const auto version = u32(p, at);
            if (version > 4) continue;
            std::string name;
            std::size_t k = at + 4;
            for (; k < p.size() && p[k] != std::byte{0}; ++k) {
                const auto ch = static_cast<unsigned char>(p[k]);
                if (ch < 32 || ch >= 127) { name.clear(); break; }
                name += static_cast<char>(ch);
            }
            if (name.empty() || k >= p.size()) continue;
            std::size_t next = at + 4 + ((name.size() + 4) & ~std::size_t{3});
            std::uint32_t flags = 1;
            if (version >= 1) {
                if (next + 4 > p.size()) continue;
                flags = u32(p, next);
                next += 4;
                if (version == 1) flags &= 1;
                if (version == 2) flags &= ~4u;
            }
            if (version >= 4 && next + 4 <= p.size()) e.cutsceneTime = f32(p, next);
            flags = (flags & ~0x10u) | ((flags & 8) << 1); // bit 4 follows bit 3
            e.cutsceneTrigger = true;
            e.cutsceneName = name;
            e.cutsceneFlags = flags;
        }
    }
    // Every placed object carries a 40-byte block after its placement that
    // opens with its model hash: hash, 0, 0, 0, 1, -1, 64 or 65, 2, 0, count
    // (the round 29 report, across types 7, 8, 0x13, 0x15, 0x17, 0x8004 and
    // 0x8009). Searched for, since what comes before it varies in length.
    if (e.placed) {
        for (std::size_t t = e.placementOffset + 36; t + 40 <= p.size(); t += 4) {
            if (u32(p, t + 16) != 1 || u32(p, t + 20) != 0xFFFFFFFFu) continue;
            // Right after the placement the three words may be anything
            // (an animated object's model and clip hashes); further on,
            // only zeros, as before.
            const bool zeros = u32(p, t + 4) == 0 && u32(p, t + 8) == 0 && u32(p, t + 12) == 0;
            const bool direct = t == e.placementOffset + 36 && t + 40 + std::size_t{u32(p, t + 36)} * 4 == p.size();
            if (!zeros && !direct) continue;
            e.modelHash = u32(p, t);
            e.modelHier = u32(p, t + 4);
            e.modelAnim = u32(p, t + 8);
            e.modelExtra = u32(p, t + 12);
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

PlayerData decodePLRD(std::span<const std::byte> p) {
    if (p.size() < 24) throw std::runtime_error("plrd: too short");
    PlayerData d;
    const float health = f32(p, 0), meter = f32(p, 4);
    const auto lives = u32(p, 8);
    const auto count = u32(p, 12);
    d.player = u32(p, 16);
    d.flags = u32(p, 20);
    if (d.flags & 1) d.health = health;
    if (d.flags & 2) d.meter = meter;
    if (d.flags & 4) d.lives = lives;
    std::size_t at = 24;
    if (d.flags & 8) {
        if (count > 16 || at + count * 12 > p.size()) throw std::runtime_error("plrd: weapons past the end");
        for (std::uint32_t i = 0; i < count; ++i, at += 12) d.weapons.push_back({u32(p, at), u32(p, at + 4), u32(p, at + 8)});
    }
    if (d.flags & 0x10) {
        if (at + 4 > p.size()) throw std::runtime_error("plrd: word past the end");
        d.word24 = u32(p, at);
        at += 4;
    }
    if (d.flags & 0x20) {
        if (at + 4 > p.size()) throw std::runtime_error("plrd: word past the end");
        d.word28 = u32(p, at);
    }
    return d;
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
