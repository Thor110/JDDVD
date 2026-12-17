#include "formats/asura/Animation.hpp"

#include "core/BinaryReader.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>

namespace jddvd::asura {

Quat unpackRotation(std::uint32_t word) {
    constexpr float k = 0.70710678f;
    Quat q{};
    float s = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const auto f = static_cast<float>((word >> (2 + 9 * i)) & 511u);
        q[i] = (f / 511.0f * 2.0f - 1.0f) * k;
        s += q[i] * q[i];
    }
    q[3] = std::sqrt(std::max(0.0f, 1.0f - s));
    return q;
}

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

bool Animation::sample(std::size_t bone, float seconds, Quat& rot, Vec3& pos, bool& hasPos) const {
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
    const auto q0 = unpackRotation(rotationWords[t.rotStart + k]);
    rot = k + 1 < t.rotCount ? nlerp(q0, unpackRotation(rotationWords[t.rotStart + k + 1]), u) : q0;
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
    for (std::uint32_t i = 0; i < bones; ++i) {
        auto& t = a.tracks[i];
        t.rotCount = r.u32();
        if (t.rotCount == 0) {
            const auto pose = r.bytes(28);
            std::memcpy(t.constantPose.data(), pose.data(), 28);
            t.rotStart = rotSum;
            t.posStart = posSum;
            continue;
        }
        t.rotStart = r.u32();
        t.posCount = r.u32();
        t.posStart = r.u32();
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
    if (a.dataFits(6, 12, 12)) {
        BinaryReader k(a.data);
        a.rotationWords.resize(a.rotKeys);
        for (auto& w : a.rotationWords) w = k.u32();
        a.times.resize(a.rotKeys);
        for (auto& t : a.times) t = k.u16();
        a.positions.resize(a.posKeys);
        for (auto& p : a.positions)
            for (auto& f : p) f = k.f32();
    }
    return a;
}

} // namespace jddvd::asura
