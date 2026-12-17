#include "formats/asura/Animation.hpp"

#include "core/BinaryReader.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>

namespace jddvd::asura {

const std::vector<RotationPacking>& rotationPackings() {
    using E = RotationPacking::Encoding;
    constexpr float k = 0.70710678f;
    static const std::vector<RotationPacking> list = {
        {"w + spherical axis (report 16)", {}, true},
        {"11/9/9, x offset, y z sign bits 30 31", {{{0, 11, E::Offset, 0, 1.0f}, {11, 9, E::SignMagnitude, 30, k}, {20, 9, E::SignMagnitude, 31, k}}}},
        {"11/9/9, x offset, y sign bit 30, z offset", {{{0, 11, E::Offset, 0, k}, {11, 9, E::SignMagnitude, 30, k}, {20, 9, E::Offset, 0, k}}}},
        {"11/9/9, sign bits 29 30 31", {{{0, 11, E::SignMagnitude, 29, 1.0f}, {11, 9, E::SignMagnitude, 30, k}, {20, 9, E::SignMagnitude, 31, k}}}},
        {"9/9/9 at bit 2, offset (report 11)", {{{2, 9, E::Offset, 0, k}, {11, 9, E::Offset, 0, k}, {20, 9, E::Offset, 0, k}}}},
    };
    return list;
}

Quat unpackRotation(std::uint32_t word, const RotationPacking& packing) {
    Quat q{};
    if (packing.wAxis) {
        constexpr float quarter = 1.57079633f / 256.0f;
        const float w = std::min(1.0f, static_cast<float>(word & 2047u) / 1024.0f);
        const float lat = static_cast<float>((word >> 11) & 511u) * quarter;
        const float lon = static_cast<float>((word >> 20) & 511u) * quarter;
        const float sinHalf = std::sqrt(std::max(0.0f, 1.0f - w * w));
        q = {std::cos(lat) * std::sin(lon) * sinHalf, std::sin(lat) * sinHalf, std::cos(lat) * std::cos(lon) * sinHalf, w};
        if (word & (1u << 31)) q[0] = -q[0];
        if (word & (1u << 30)) q[1] = -q[1];
        if (word & (1u << 29)) q[2] = -q[2];
        return q;
    }
    float s = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const auto& f = packing.fields[i];
        const std::uint32_t max = (1u << f.bits) - 1;
        const auto raw = static_cast<float>((word >> f.shift) & max);
        float v = 0;
        if (f.encoding == RotationPacking::Offset) v = (raw / static_cast<float>(max)) * 2.0f - 1.0f;
        else {
            v = raw / static_cast<float>(max);
            if ((word >> f.signBit) & 1u) v = -v;
        }
        q[i] = v * f.scale;
        s += q[i] * q[i];
    }
    if (s > 1.0f) {
        const float n = std::sqrt(s);
        for (std::size_t i = 0; i < 3; ++i) q[i] /= n;
        s = 1.0f;
    }
    q[3] = std::sqrt(std::max(0.0f, 1.0f - s));
    return q;
}

Quat unpackRotation(std::uint32_t word) { return unpackRotation(word, rotationPackings()[0]); }

namespace {

Quat nlerp(Quat a, const Quat& b, float t) {
    const float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    const float sign = d < 0 ? -1.0f : 1.0f;
    float len = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        a[i] = a[i] * (1 - t) + b[i] * sign * t;
        len += a[i] * a[i];
    }
    len = std::sqrt(len);
    if (len > 0)
        for (auto& v : a) v /= len;
    return a;
}

} // namespace

bool Animation::sample(std::size_t bone, float seconds, Quat& rot, Vec3& pos, bool& hasPos, std::size_t packing) const {
    const auto& pk = rotationPackings()[std::min(packing, rotationPackings().size() - 1)];
    hasPos = false;
    if (bone >= tracks.size() || times.empty()) return false;
    const auto& t = tracks[bone];
    if (t.rotCount == 0) return false;
    const float frac = duration > 0 ? std::clamp(seconds / duration, 0.0f, 1.0f) : 0.0f;
    const auto now = frac * 65535.0f;
    // Find the keys either side of `now`.
    std::uint32_t k = 0;
    while (k + 1 < t.rotCount && static_cast<float>(times[t.rotStart + k + 1]) <= now) ++k;
    float u = 0;
    if (k + 1 < t.rotCount) {
        const float t0 = times[t.rotStart + k], t1 = times[t.rotStart + k + 1];
        u = t1 > t0 ? (now - t0) / (t1 - t0) : 0.0f;
    }
    const auto q0 = unpackRotation(rotationWords[t.rotStart + k], pk);
    rot = k + 1 < t.rotCount ? nlerp(q0, unpackRotation(rotationWords[t.rotStart + k + 1], pk), u) : q0;
    if (t.posCount == 1) {
        pos = positions[t.posStart];
        hasPos = true;
    } else if (t.posCount == t.rotCount && t.posCount > 0) {
        const auto& p0 = positions[t.posStart + k];
        const auto& p1 = k + 1 < t.posCount ? positions[t.posStart + k + 1] : p0;
        for (std::size_t i = 0; i < 3; ++i) pos[i] = p0[i] + (p1[i] - p0[i]) * u;
        hasPos = true;
    }
    return true;
}

Animation decodeHCAN(std::span<const std::byte> payload) {
    BinaryReader r(payload);
    Animation a;
    const std::uint32_t bones = r.u32();
    if (bones == 0 || bones > 512) throw ParseError(std::format("HCAN: implausible bone count {}", bones));
    a.duration = r.f32();
    a.blend = r.f32();
    a.turn = r.f32();
    a.rotKeys = r.u32();
    a.posKeys = r.u32();
    a.extraCount = r.u32();
    a.name = r.cString(4);
    a.tracks.resize(bones);
    std::uint32_t rotSum = 0, posSum = 0;
    // Every bone has a 16-byte entry. rotCount 0 marks a static bone, whose
    // other three words are stale (report 13: leftovers such as earlier running
    // sums); it keeps the bind pose and takes no keys.
    for (std::uint32_t i = 0; i < bones; ++i) {
        auto& t = a.tracks[i];
        t.rotCount = r.u32();
        const auto rotStart = r.u32();
        const auto posCount = r.u32();
        const auto posStart = r.u32();
        if (t.rotCount == 0) {
            t.rotStart = rotSum;
            t.posStart = posSum;
            ++a.staticTracks;
            continue;
        }
        t.rotStart = rotStart;
        t.posCount = posCount;
        t.posStart = posStart;
        if (t.rotStart != rotSum || t.posStart != posSum)
            throw ParseError(std::format("HCAN '{}': bone {} starts at {}/{}, expected {}/{}", a.name, i, t.rotStart, t.posStart, rotSum,
                                         posSum));
        rotSum += t.rotCount;
        posSum += t.posCount;
    }
    if (rotSum != a.rotKeys || posSum != a.posKeys)
        throw ParseError(std::format("HCAN '{}': bones hold {}/{} keys, header says {}/{}", a.name, rotSum, posSum, a.rotKeys, a.posKeys));
    a.dataOffset = r.tell();
    const auto rest = r.bytes(r.remaining());
    a.data.assign(rest.begin(), rest.end());
    // Keys: u32 rotation x R, u16 time x R, f32 position[3] x P, then
    // extraCount x 12 bytes. Some animations carry more after that (report 13:
    // "corpse_still" has 108 = 4 x bones more); it is kept as trailingBytes.
    const std::size_t keyBytes = std::size_t{a.rotKeys} * 6 + std::size_t{a.posKeys} * 12;
    if (a.data.size() >= keyBytes) {
        BinaryReader k(a.data);
        a.rotationWords.resize(a.rotKeys);
        for (auto& w : a.rotationWords) w = k.u32();
        a.times.resize(a.rotKeys);
        for (auto& t : a.times) t = k.u16();
        a.positions.resize(a.posKeys);
        for (auto& p : a.positions)
            for (auto& f : p) f = k.f32();
        a.trailingBytes = a.data.size() - keyBytes;
    }
    return a;
}

} // namespace jddvd::asura
