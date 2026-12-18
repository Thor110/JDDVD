#include "game/ViewArms.hpp"

#include <cctype>
#include <cmath>
#include <numbers>

namespace jddvd::game {

namespace {

bool equalNoCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    return true;
}

} // namespace

int hudLayer(std::string_view stance) {
    if (stance == "RIGHT ARM") return kHudRightArm;
    if (stance == "LEFT ARM") return kHudLeftArm;
    if (stance == "WEAPON") return kHudWeapon;
    return -1;
}

std::string HudClipTable::clip(int layer, std::uint32_t action, std::uint32_t weapon) const {
    if (layer < 0 || layer > 2 || !layers[static_cast<std::size_t>(layer)]) return {};
    const auto& t = *layers[static_cast<std::size_t>(layer)];
    if (action == 12) action = 0;
    if (action >= t.rows) action = 0;
    if (weapon >= t.columns) weapon = 0;
    auto name = t.cell(action, weapon);
    if (name.empty() || name == "0") name = t.cell(0, weapon);
    if (name == "0") name.clear();
    return name;
}

HudClipTable hudClipTable(const std::vector<ClipLibrary::Table>& tables) {
    HudClipTable out;
    for (const auto& t : tables) {
        if (t.table.slave() || !equalNoCase(t.table.set, "HUD") || t.table.cells.empty()) continue;
        const int layer = hudLayer(t.table.stance);
        if (layer >= 0 && !out.layers[static_cast<std::size_t>(layer)]) out.layers[static_cast<std::size_t>(layer)] = &t.table;
    }
    return out;
}

void ViewBob::step(float dt, float speed) {
    constexpr float kTwoPi = 2 * std::numbers::pi_v<float>;
    float rate = speed * 1.3f + 0.5f;
    if (phase > std::numbers::pi_v<float> * 0.5f && phase < std::numbers::pi_v<float> * 1.5f) rate *= 1.3f;
    phase += rate * dt;
    if (phase > kTwoPi) phase -= kTwoPi;
}

float ViewBob::lift() const { return std::sin(phase) * 0.015f; }

} // namespace jddvd::game
