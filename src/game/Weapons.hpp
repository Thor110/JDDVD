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

// Per type, from the original's tables (read by the report tool): the
// rounds one shot takes (0x5F293C; 0x4F68A0 takes them, and fewer left
// than that means a reload) and the seconds between shots (0x5F2924, the
// gun's +0x30, which its fire timer must pass).
inline constexpr std::array<int, 6> kLawgiverRoundsPerShot{1, 2, 2, 8, 8, 8};
inline constexpr std::array<float, 6> kLawgiverInterval{0.105f, 0.2f, 0.15f, 0.6f, 0.8f, 0.3f};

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

// A weapon by the original's id (3 = none; 5..9 are the Lawgiver with its
// other ammunition types, kept as the Lawgiver; 13 the Law Rod's second
// mode). None for ids that are not guns.
[[nodiscard]] constexpr Weapon weaponFromId(std::uint32_t id) {
    if (id >= 4 && id <= 9) return Weapon::Lawgiver;
    if (id == 13) return Weapon::LawRod;
    for (const auto& i : kWeapons)
        if (static_cast<std::uint32_t>(i.id) == id) return i.id;
    return Weapon::None;
}

// A gun's clip, as 0x4EEF60 reads it from each weapon's data (the words at
// 0x5F2984 for the Lawgiver's ids 4..9, 0x5F2200 the pistol, 0x5F1D80 the
// shotgun, 0x5F2104 the Law Rod's 12 and 13, 0x5F23B8 the Spit Gun, 0x5F2000
// the Las Rifle, 0x5F2498 the Stump Gun, 0x5F1CA0 the grenade launcher,
// 0x5F22E8 id 20, 0x5F1F18 the Las Pistol; read by the report tool).
[[nodiscard]] constexpr int clipSize(Weapon w) {
    switch (w) {
    case Weapon::Lawgiver: return 64;
    case Weapon::PerpPistol: return 12;
    case Weapon::JudgeShotgun: return 12;
    case Weapon::LawRod: return 32;
    case Weapon::SpitGun: return 99;
    case Weapon::LasRifle: return 50;
    case Weapon::StumpGun: return 4;
    case Weapon::GrenadeLauncher: return 1;
    case Weapon::LasPistol: return 12;
    case Weapon::None: return 0;
    }
    return 0;
}

// The gun a pickup's item kind gives (ENTI 8; the switch in 0x4B6320):
// 1 the Lawgiver, 2 the pistol, 3 the Judge shotgun, 5 the grenade
// launcher, 6 the Spit Gun, 7 the Las Rifle, 8 the Law Rod, 12 the Stump
// Gun, 18 the Las Pistol. The other kinds (4, 9, 10, 11, ...) map to 3, no
// gun: items whose effect is not traced yet.
[[nodiscard]] constexpr Weapon pickupWeapon(std::uint32_t kind) {
    switch (kind) {
    case 1: return Weapon::Lawgiver;
    case 2: return Weapon::PerpPistol;
    case 3: return Weapon::JudgeShotgun;
    case 5: return Weapon::GrenadeLauncher;
    case 6: return Weapon::SpitGun;
    case 7: return Weapon::LasRifle;
    case 8: return Weapon::LawRod;
    case 0xC: return Weapon::StumpGun;
    case 0x12: return Weapon::LasPistol;
    default: return Weapon::None;
    }
}

// The gun an NPC template's weapon part names ("Pistol", "LawGiver",
// "Shotgun", "Lawrod", "LasRifle", "SpitGun", "Stumpgun", "GrenLaunch"),
// case ignored. Unarmed, SprayCan and anything else are no gun.
[[nodiscard]] Weapon weaponFromTemplate(std::string_view weaponPart);

} // namespace jddvd::game
