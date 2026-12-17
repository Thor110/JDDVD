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
    e.type = u32(p, 4);
    // Placement block: 2, junk, 6, position[3], rotation[4], value: 44 bytes.
    for (std::size_t at = 8; at + 44 <= p.size(); at += 4) {
        if (u32(p, at) != 2 || u32(p, at + 8) != 6) continue;
        std::array<float, 3> pos{f32(p, at + 12), f32(p, at + 16), f32(p, at + 20)};
        std::array<float, 4> q{f32(p, at + 24), f32(p, at + 28), f32(p, at + 32), f32(p, at + 36)};
        bool ok = true;
        for (float v : pos) ok &= std::isfinite(v) && std::fabs(v) < 1e5f;
        float n = 0;
        for (float v : q) { ok &= std::isfinite(v); n += v * v; }
        if (!ok || std::fabs(n - 1.0f) > 0.02f) continue;
        e.placed = true;
        e.placementOffset = at;
        e.position = pos;
        e.rotation = q;
        e.placementValue = f32(p, at + 40);
        break;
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

float entityYaw(const std::array<float, 4>& q) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    // The rotated +z axis: (2(xz + wy), 2(yz - wx), 1 - 2(x^2 + y^2)).
    return std::atan2(2 * (x * z + w * y), 1 - 2 * (x * x + y * y));
}

} // namespace jddvd::asura
