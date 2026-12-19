#include "game/Lift.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace jddvd::game {

namespace {

// Units a second along segment k turned into stop indices a second (the
// original keeps 1 / length per segment, 0x450760, and scales by the speed,
// 0x450670; past the last stop it uses the last segment).
float rate(const LiftPath& p) {
    if (p.stops.size() < 2) return 0;
    auto k = static_cast<std::size_t>(std::max(0.0f, std::floor(p.position)));
    if (k >= p.stops.size() - 1) k = p.stops.size() - 2;
    const auto& a = p.stops[k];
    const auto& b = p.stops[k + 1];
    const float len = std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
    return len > 1e-6f ? p.speed / len : 0.0f;
}

void setMoving(LiftPath& p) {
    if (p.position != static_cast<float>(p.target)) p.flags |= 2;
}

} // namespace

bool LiftPath::message(std::uint16_t type, std::uint32_t stop) {
    switch (type) {
    case 3: flags |= 1; return true;
    case 4: flags &= ~1u; return true;
    case 5: // 0x4507E0: to the other end
        if (flags & 1) {
            target = target == 0 && !stops.empty() ? static_cast<std::uint32_t>(stops.size() - 1) : 0;
            setMoving(*this);
        }
        return true;
    case 0xD:
        target = stops.empty() ? 0 : std::min<std::uint32_t>(stop, static_cast<std::uint32_t>(stops.size() - 1));
        setMoving(*this);
        return true;
    default: return false;
    }
}

int LiftPath::step(float dt, bool blocked) {
    int event = 0;
    if ((flags & 1) && (flags & 2) && !blocked) {
        const float goal = static_cast<float>(target);
        const float r = rate(*this) * dt;
        if (goal <= position) {
            position -= r;
            if (position <= goal) { position = goal; flags &= ~2u; }
        } else {
            position += r;
            if (position >= goal) { position = goal; flags &= ~2u; }
        }
    }
    if ((flags & 4) && !(flags & 2)) message(5);
    if (moving() && std::fabs(position - previous) < 1e-5f) {
        stuck += dt;
        if (stuck >= 1.0f) {
            // 0x450BC0: back the way it came (it sends itself 0xD).
            const auto back = position <= static_cast<float>(target) ? static_cast<int>(target) - 1 : static_cast<int>(target) + 1;
            message(0xD, static_cast<std::uint32_t>(std::max(0, back)));
            stuck = 0;
        }
    } else stuck = 0;
    if (moving() && (flags & 1) && !running) { running = true; event = 1; }
    else if (!moving() && running) { running = false; event = -1; }
    previous = position;
    return event;
}

std::array<float, 3> LiftPath::point() const {
    if (stops.empty()) return {};
    const float p = std::clamp(position, 0.0f, static_cast<float>(stops.size() - 1));
    auto k = static_cast<std::size_t>(std::floor(p));
    if (k >= stops.size() - 1) return stops.back();
    const float t = p - static_cast<float>(k);
    const auto& a = stops[k];
    const auto& b = stops[k + 1];
    return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
}

} // namespace jddvd::game
