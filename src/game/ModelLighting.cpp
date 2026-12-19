#include "game/ModelLighting.hpp"

#include <algorithm>
#include <cmath>

namespace jddvd::game {

std::vector<ModelLight> modelLights(const asura::LevelLights& lite) {
    std::vector<ModelLight> out;
    for (const auto& l : lite.lights) {
        if (!(l.flags & 4) || l.radius <= 0) continue;
        const float k = l.intensity * (1.0f / 255.0f) * 0.5f;
        out.push_back({l.position, {l.rgb[0] * k, l.rgb[1] * k, l.rgb[2] * k}, l.radius});
    }
    return out;
}

std::vector<ShadeLight> lightsAt(const std::vector<ModelLight>& lights, const std::array<float, 3>& at, std::size_t most) {
    struct Pick {
        const ModelLight* light;
        float weight, distance;
    };
    std::vector<Pick> picks;
    for (const auto& l : lights) {
        const float dx = l.position[0] - at[0], dy = l.position[1] - at[1], dz = l.position[2] - at[2];
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (d >= l.radius) continue;
        const float w = std::max(0.0f, 1.0f - d / l.radius) * (l.colour[0] + l.colour[1] + l.colour[2]);
        picks.push_back({&l, w, d});
    }
    std::stable_sort(picks.begin(), picks.end(), [](const Pick& a, const Pick& b) { return a.weight > b.weight; });
    if (picks.size() > most) picks.resize(most);
    std::vector<ShadeLight> out;
    for (const auto& p : picks) {
        const auto& l = *p.light;
        ShadeLight s;
        const float inv = p.distance > 1e-6f ? 1.0f / p.distance : 0.0f;
        s.direction = {(l.position[0] - at[0]) * inv, (l.position[1] - at[1]) * inv, (l.position[2] - at[2]) * inv};
        const float f = std::max(0.0f, 1.0f - p.distance / l.radius);
        s.colour = {l.colour[0] * f, l.colour[1] * f, l.colour[2] * f};
        out.push_back(s);
    }
    return out;
}

std::array<float, 3> shade(const std::vector<ShadeLight>& lights, const std::array<float, 3>& n) {
    std::array<float, 3> c{};
    for (const auto& l : lights) {
        const float d = std::max(0.0f, n[0] * l.direction[0] + n[1] * l.direction[1] + n[2] * l.direction[2]);
        for (std::size_t i = 0; i < 3; ++i) c[i] += l.colour[i] * d;
    }
    for (auto& v : c) v = std::min(1.0f, v);
    return c;
}

std::array<float, 2> glossCoords(const std::vector<ShadeLight>& lights, const std::array<float, 3>& normal, const std::array<float, 3>& toEye) {
    const float ne = normal[0] * toEye[0] + normal[1] * toEye[1] + normal[2] * toEye[2];
    std::array<float, 3> h = toEye;
    if (!lights.empty())
        for (std::size_t i = 0; i < 3; ++i) h[i] += lights.front().direction[i];
    for (auto& v : h) v *= 0.5f;
    const float nh = normal[0] * h[0] + normal[1] * h[1] + normal[2] * h[2];
    const float nh2 = nh * nh;
    return {ne, nh2 * nh2 * nh};
}

} // namespace jddvd::game
