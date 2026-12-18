#pragma once
// The weapons, as the original numbers them.
//
// The numbers are the ones the first-person weapon code switches on
// (FUN_004e77c0, docs/EXECUTABLE_MAP.md "Weapons"): 3 is nothing in hand
// (fists: 0x4F0950 returns it for an empty slot, and the HUD animation
// table's WEAPON column 3 is empty), 4..9 the Lawgiver with each of its six
// ammunition types (the code turns
// the gun's "bits" model to frame (id - 4) of HUD_Lawgiver_bits_cycle),
// 10 the perps' pistol, 11 the Judge shotgun, 12 and 13 the Law Rod (two
// fire modes), 14 the Spit Gun, 15 the Las Rifle, 16 the Stump Gun, 17 the
// grenade launcher and 22 the Las Pistol. Our Weapon::None (0) is
// nothing in hand; the Lawgiver is kept as 4 (standard rounds).
//
// The names are the game's own, from its string table (English.asr, ids
// 0x249..0x251 and 0x369..0x36E).

#include <array>
#include <cstdint>
#include <string_view>

namespace jddvd::game {

enum class Weapon : std::uint8_t {
    None = 0,
    Lawgiver = 4,
    PerpPistol = 10,
    JudgeShotgun = 11,
    LawRod = 12,
    SpitGun = 14,
    LasRifle = 15,
    StumpGun = 16,
    GrenadeLauncher = 17,
    LasPistol = 22,
};

struct WeaponInfo {
    Weapon id;
    std::string_view name;      // as the game shows it
    std::string_view hudModel;  // the first-person model's name in PCChars
    std::string_view file;      // PCChars/<file>.asr
};

inline constexpr std::array<WeaponInfo, 9> kWeapons{{
    {Weapon::Lawgiver, "Law Giver", "HUD_Lawgiver", "Lawgiver"},
    {Weapon::PerpPistol, "Pistol", "HUD_Perp_Pistol", "PerpPistol"},
    {Weapon::JudgeShotgun, "Judge Pump", "HUD_JudgeShotgun", "JudgeShotgun"},
    {Weapon::LawRod, "Law Rod", "HUD_LawRod", "LawRod"},
    {Weapon::SpitGun, "Spit Gun", "HUD_SpitGun", "SpitGun"},
    {Weapon::LasRifle, "Las Rifle", "HUD_LasRifle", "LasRifle"},
    {Weapon::StumpGun, "Stump Gun", "HUD_StumpGun", "StumpGun"},
    {Weapon::GrenadeLauncher, "Grenade Launcher", "HUD_Grenade_Launcher", "GrenadeLauncher"},
    {Weapon::LasPistol, "Las Pistol", "HUD_LasPistol", "LasPistol"},
}};

// The Lawgiver's six ammunition types, as the string table lists them
// (0x36E down to 0x369). Which HUD id (4..9) each one is is not traced yet.
inline constexpr std::array<std::string_view, 6> kLawgiverAmmo{"Standard", "Ricochet", "Incendiary", "High Ex", "Heat Seeker",
                                                                 "Armour Piercing"};

[[nodiscard]] constexpr const WeaponInfo* weaponInfo(Weapon w) {
    for (const auto& i : kWeapons)
        if (i.id == w) return &i;
    return nullptr;
}

[[nodiscard]] constexpr std::string_view weaponName(Weapon w) {
    const auto* i = weaponInfo(w);
    return i ? i->name : std::string_view{"None"};
}

// The id the HUD code uses for what is in hand (0x4F0950): 3 for nothing
// (fists), else the gun's id (the Lawgiver as standard rounds until its
// ammunition types are modelled).
[[nodiscard]] constexpr std::uint32_t hudWeaponId(Weapon w) { return w == Weapon::None ? 3u : static_cast<std::uint32_t>(w); }

// The gun an NPC template's weapon part names ("Pistol", "LawGiver",
// "Shotgun", "Lawrod", "LasRifle", "SpitGun", "Stumpgun", "GrenLaunch"),
// case ignored. Unarmed, SprayCan and anything else are no gun.
[[nodiscard]] Weapon weaponFromTemplate(std::string_view weaponPart);

} // namespace jddvd::game
