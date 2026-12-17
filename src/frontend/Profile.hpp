#pragma once
// Player profiles: every setting the original keeps per player.
//
// Dredd.exe stores a profile as a raw 656-byte struct in save<N>.dsg (up to
// 10, the last used one marked) and keeps nothing else but the language in
// the registry (docs/FRONTEND.md, "Settings"). We keep the same fields, with
// the same defaults, in our own text file per profile (profile<N>.cfg in the
// user's settings folder), so nothing of the original's format is needed to
// play. Key codes are SDL scancodes (kMouseBase + n for mouse buttons).

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace jddvd::frontend {

// The 29 binding slots, in the original's order. Slots 0..3 are analogue axes
// (mouse look and movement), the rest are buttons.
enum class Bind : int {
    LookY = 0, LookX, MoveAxis, StrafeAxis,
    Fire = 4, PrevAmmo, NextAmmo, Reload, Weapon1, Weapon2, ToggleAim,
    // Rows matched by the keys the original's controls page shows (Jump
    // Space, Challenge E, Grenade Q) and by the code that reads each slot.
    // Slot 15 is also Space by default; what reads it is not found yet.
    Forward, Backward, StrafeLeft, StrafeRight, Slot15, Crouch, Jump, Action, Challenge, Grenade, Melee,
    Pause, Scores, Talk, TeamTalk, Tell, DropWeapon, Console,
    Count
};
constexpr int kBindCount = static_cast<int>(Bind::Count);
constexpr int kFirstButtonBind = 4;
// Mouse buttons and the wheel, above every SDL scancode.
constexpr std::uint32_t kMouseBase = 1000; // + SDL button index (1 left, 2 middle, 3 right, 4, 5)
constexpr std::uint32_t kWheelUp = 1010, kWheelDown = 1011;

// The game's two default layouts ("Set to 3 button default" and "Set to 2
// button default", tables at 0x5F7740 and 0x5F77B4, report 27).
enum class KeyPreset { ThreeButton = 0, TwoButton = 1 };

// English names for the slots (the menu shows the game's own labels).
const char* bindName(int slot);

struct Profile {
    // 2: bindings follow the game's default tables (version 1 had our own).
    static constexpr int kVersion = 3;
    static constexpr int kChapters = 12, kDifficulties = 3, kArcadeLevels = 12;

    std::string name = "Judge Dredd";
    bool subtitles = false;
    std::array<std::uint32_t, kBindCount> bindings{};
    bool invertMouse = false;
    bool lookSpring = false;   // re-centre the view when moving
    bool crouchToggle = false; // crouch toggles instead of being held
    bool autoAim = false;
    bool gamespyDefault = false; // options row; online play is gone      // "Auto aim" (controls page; default not confirmed)
    float mouseSensitivityY = 1.0f, mouseSensitivityX = 1.0f;
    // 0 x 0 = the desktop's resolution, filled in when the profile is used.
    int screenWidth = 0, screenHeight = 0;
    bool fullscreen = true;    // the original was always full screen
    float musicVolume = 1.0f, soundVolume = 1.0f;
    int speakerMode = 0;
    float headBob = 0.5f;
    int textureDetail = 3;     // 0..3, 3 = full
    bool trilinear = true;
    int anisotropy = 0;
    int antiAlias = 0;         // 0 none, 1..4 = 2x, 4x, 6x, 8x
    float brightness = 0.5f;
    // Best rank per story chapter and difficulty; -1 = not completed.
    std::array<std::array<int, kDifficulties>, kChapters> storyRank{};
    std::array<bool, kArcadeLevels> arcadeUnlocked{};
    std::array<float, kArcadeLevels> arcadeBest{};
    std::array<bool, 13> extras{};
    std::array<bool, 64> cheats{};

    Profile();
    void resetBindings(KeyPreset preset = KeyPreset::ThreeButton);
    // Chapters the level select offers: up to one past the last completed.
    [[nodiscard]] int chaptersAvailable() const;
};

std::string serialize(const Profile& p);
// Unknown keys are ignored and missing ones keep their defaults.
Profile parseProfile(std::string_view text);

// The profiles in one folder: profile0.cfg .. profile9.cfg, plus last.txt
// naming the one used last.
class ProfileStore {
public:
    static constexpr int kMaxProfiles = 10;
    explicit ProfileStore(std::filesystem::path dir) : dir_(std::move(dir)) {}

    struct Slot { int index; std::string name; };
    [[nodiscard]] std::vector<Slot> list() const;
    [[nodiscard]] std::optional<Profile> load(int index) const;
    bool save(int index, const Profile& p) const;
    bool remove(int index) const;
    // The first free index, or -1 when all ten are used.
    [[nodiscard]] int freeIndex() const;
    [[nodiscard]] int lastUsed() const;
    void setLastUsed(int index) const;
    [[nodiscard]] const std::filesystem::path& dir() const { return dir_; }

private:
    [[nodiscard]] std::filesystem::path path(int index) const;
    std::filesystem::path dir_;
};

} // namespace jddvd::frontend
