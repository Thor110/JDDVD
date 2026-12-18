#pragma once
// The first-person view: Dredd's arms and the gun in hand, as the original
// draws them (docs/HUD.md "First-person arms").
//
// From the executable:
//   * the HUD object (ctor 0x4E9860) holds three animated models drawn in
//     camera space: HUD_DreddLeftArm, HUD_DreddRightArm and the gun model
//     of the weapon in hand (0x4E77C0 picks it: none for fists, id 3);
//   * their clips come from the animation table set "HUD" (0x4E0A10 gun,
//     0x4E0AA0 left arm, 0x4E0B30 right arm). Its stances are numbered by
//     the name table at 0x613E50: RIGHT ARM 0, LEFT ARM 1, WEAPON 2. The row
//     is the weapon manager's action (0x4EECD0), the column the HUD weapon
//     id (0x4F0950: 3 with nothing in hand). Action 12 reads row 0; a row or
//     column past the table's reads 0; an empty cell falls back to row 0 of
//     the same column, and when that is empty too nothing new is played;
//   * actions: 0 rest, 1 and 2 firing, 3 reload, 7 melee (the flag that
//     0x4EFFF0 sets when the melee key is pressed at rest), 8 arrest
//     (HUD_Manacles), 9 and 10 the weapon change (0x7C timer, 9 while the
//     old gun goes), 11 a 0.35 s timed action with sound 0x17FF;
//   * the models sit at the camera plus (0.1, 0.2, -0.5) in camera axes
//     (0x615B74; the data's axes: x right, y down, z ahead), lifted by
//     sin(phase) x 0.015 (0x5F1154), where the phase runs at
//     (ground speed x 1.3 + 0.5) per second, times 1.3 again between pi/2
//     and 3 pi/2 (0x4E6EF0).

#include "formats/asura/Chunks.hpp"
#include "game/ActorClips.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace jddvd::game {

namespace HudAction {
inline constexpr std::uint32_t Rest = 0, Shoot = 1, Reload = 3, Melee = 7, Arrest = 8, Holster = 9, Draw = 10;
}

inline constexpr int kHudRightArm = 0, kHudLeftArm = 1, kHudWeapon = 2;

// The HUD weapon id with nothing in hand (0x4F0950).
inline constexpr std::uint32_t kHudFists = 3;

// A stance name's layer in the HUD set: RIGHT ARM 0, LEFT ARM 1, WEAPON 2;
// -1 for any other.
[[nodiscard]] int hudLayer(std::string_view stance);

struct HudClipTable {
    std::array<const asura::AnimationTable*, 3> layers{};
    [[nodiscard]] bool loaded() const { return layers[0] || layers[1] || layers[2]; }
    // The clip name a layer plays for an action and weapon; "" for none.
    [[nodiscard]] std::string clip(int layer, std::uint32_t action, std::uint32_t weapon) const;
};

// The master tables of set "HUD" among `tables` (case ignored).
[[nodiscard]] HudClipTable hudClipTable(const std::vector<ClipLibrary::Table>& tables);

// The camera-space offset of the models, in the data's axes.
inline constexpr std::array<float, 3> kViewModelOffset{0.1f, 0.2f, -0.5f};

struct ViewBob {
    float phase = 0;
    // `speed`: the player's ground speed, units per second.
    void step(float dt, float speed);
    // How far the models rise (data units; the original subtracts it from y,
    // which points down).
    [[nodiscard]] float lift() const;
};

} // namespace jddvd::game
