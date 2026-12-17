#include "frontend/Profile.hpp"

#include "core/FileSystem.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <sstream>
#include <system_error>

namespace jddvd::frontend {
namespace {

// SDL scancodes are USB HID usage ids, so they are fixed numbers.
namespace sc {
constexpr std::uint32_t A = 4, C = 6, D = 7, E = 8, F = 9, G = 10, Q = 20, R = 21, S = 22, T = 23, U = 24, W = 26, Y = 28;
constexpr std::uint32_t One = 30, Two = 31, Escape = 41, Tab = 43, Space = 44, Grave = 53, CapsLock = 57, LShift = 225;
} // namespace sc
constexpr std::uint32_t kLeft = kMouseBase + 1, kMiddle = kMouseBase + 2, kRight = kMouseBase + 3;

// The game's default tables, key for key (its codes are ASCII, Windows
// virtual keys + 0x100 and DirectInput mouse buttons; here as SDL codes).
// Slots 0..3 hold axis numbers, not keys. Slot 15 and slot 17 are both
// Space in both tables (17 is Jump).
constexpr std::array<std::uint32_t, kBindCount> kThreeButton{
    2, 1, 0, 0,
    kLeft, kWheelUp, kWheelDown, sc::R, sc::One, sc::Two, kMiddle,
    sc::W, sc::S, sc::A, sc::D, sc::Space, sc::LShift, sc::Space, sc::F, sc::E, sc::Q, kRight,
    sc::Escape, sc::Tab, sc::T, sc::Y, sc::U, sc::G, sc::Grave};
constexpr std::array<std::uint32_t, kBindCount> kTwoButton{
    2, 1, 0, 0,
    kLeft, 0, kRight, sc::R, sc::One, sc::Two, sc::Q,
    sc::W, sc::S, sc::A, sc::D, sc::Space, sc::LShift, sc::Space, sc::F, sc::E, sc::CapsLock, sc::C,
    sc::Escape, sc::Tab, sc::T, sc::Y, sc::U, sc::G, sc::Grave};

constexpr const char* kBindNames[kBindCount] = {
    "Look up/down", "Look left/right", "Move", "Strafe",
    "Primary fire", "Prev ammo type", "Next ammo type", "Reload", "Weapon 1", "Weapon 2", "Toggle aim mode",
    "Forward", "Backward", "Strafe left", "Strafe right", "(slot 15)", "Crouch", "Jump", "Action", "Challenge", "Grenade", "Melee",
    "Pause", "Scores", "Talk", "Team talk", "Tell", "Drop weapon", "Toggle console"};

bool parseBool(std::string_view v) { return v == "1" || v == "true" || v == "yes"; }

template <class T>
bool parseNum(std::string_view v, T& out) {
    T x{};
    const auto r = std::from_chars(v.data(), v.data() + v.size(), x);
    if (r.ec != std::errc{}) return false;
    out = x;
    return true;
}

} // namespace

const char* bindName(int slot) { return slot >= 0 && slot < kBindCount ? kBindNames[slot] : "?"; }

Profile::Profile() {
    resetBindings();
    for (auto& c : storyRank) c.fill(-1);
    arcadeBest.fill(-1.0f);
    arcadeUnlocked[0] = true;
}

void Profile::resetBindings(KeyPreset preset) { bindings = preset == KeyPreset::TwoButton ? kTwoButton : kThreeButton; }

int Profile::chaptersAvailable() const {
    int last = -1;
    for (int c = 0; c < kChapters; ++c)
        for (int r : storyRank[static_cast<std::size_t>(c)])
            if (r >= 0) last = c;
    return std::min(last + 2, kChapters);
}

std::string serialize(const Profile& p) {
    std::string s = std::format("# JDDVD profile\nversion = {}\nname = {}\n", Profile::kVersion, p.name);
    auto b = [&](const char* k, bool v) { s += std::format("{} = {}\n", k, v ? 1 : 0); };
    auto f = [&](const char* k, float v) { s += std::format("{} = {}\n", k, v); };
    auto i = [&](const char* k, int v) { s += std::format("{} = {}\n", k, v); };
    b("subtitles", p.subtitles);
    b("invert_mouse", p.invertMouse);
    b("look_spring", p.lookSpring);
    b("crouch_toggle", p.crouchToggle);
    b("auto_aim", p.autoAim);
    f("mouse_sensitivity_y", p.mouseSensitivityY);
    f("mouse_sensitivity_x", p.mouseSensitivityX);
    i("screen_width", p.screenWidth);
    i("screen_height", p.screenHeight);
    b("fullscreen", p.fullscreen);
    f("music_volume", p.musicVolume);
    f("sound_volume", p.soundVolume);
    i("speaker_mode", p.speakerMode);
    f("head_bob", p.headBob);
    i("texture_detail", p.textureDetail);
    b("trilinear", p.trilinear);
    i("anisotropy", p.anisotropy);
    i("anti_alias", p.antiAlias);
    f("brightness", p.brightness);
    for (int k = 0; k < kBindCount; ++k) s += std::format("bind{} = {}\n", k, p.bindings[static_cast<std::size_t>(k)]);
    for (int c = 0; c < Profile::kChapters; ++c) {
        const auto& r = p.storyRank[static_cast<std::size_t>(c)];
        s += std::format("story{} = {} {} {}\n", c, r[0], r[1], r[2]);
    }
    for (int a = 0; a < Profile::kArcadeLevels; ++a)
        s += std::format("arcade{} = {} {}\n", a, p.arcadeUnlocked[static_cast<std::size_t>(a)] ? 1 : 0, p.arcadeBest[static_cast<std::size_t>(a)]);
    std::string ex, ch;
    for (bool e : p.extras) ex += e ? '1' : '0';
    for (bool c : p.cheats) ch += c ? '1' : '0';
    s += std::format("extras = {}\ncheats = {}\n", ex, ch);
    return s;
}

Profile parseProfile(std::string_view text) {
    Profile p;
    int version = 0;
    std::istringstream in{std::string(text)};
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        auto trim = [](std::string t) {
            while (!t.empty() && t.back() == ' ') t.pop_back();
            while (!t.empty() && t.front() == ' ') t.erase(t.begin());
            return t;
        };
        const std::string key = trim(line.substr(0, eq)), val = trim(line.substr(eq + 1));
        if (key == "name") p.name = val.substr(0, 31);
        else if (key == "subtitles") p.subtitles = parseBool(val);
        else if (key == "invert_mouse") p.invertMouse = parseBool(val);
        else if (key == "look_spring") p.lookSpring = parseBool(val);
        else if (key == "crouch_toggle") p.crouchToggle = parseBool(val);
        else if (key == "auto_aim") p.autoAim = parseBool(val);
        else if (key == "version") parseNum(val, version);
        else if (key == "mouse_sensitivity_y") parseNum(val, p.mouseSensitivityY);
        else if (key == "mouse_sensitivity_x") parseNum(val, p.mouseSensitivityX);
        else if (key == "screen_width") parseNum(val, p.screenWidth);
        else if (key == "screen_height") parseNum(val, p.screenHeight);
        else if (key == "fullscreen") p.fullscreen = parseBool(val);
        else if (key == "music_volume") parseNum(val, p.musicVolume);
        else if (key == "sound_volume") parseNum(val, p.soundVolume);
        else if (key == "speaker_mode") parseNum(val, p.speakerMode);
        else if (key == "head_bob") parseNum(val, p.headBob);
        else if (key == "texture_detail") parseNum(val, p.textureDetail);
        else if (key == "trilinear") p.trilinear = parseBool(val);
        else if (key == "anisotropy") parseNum(val, p.anisotropy);
        else if (key == "anti_alias") parseNum(val, p.antiAlias);
        else if (key == "brightness") parseNum(val, p.brightness);
        else if (key.starts_with("bind")) {
            int k = -1;
            if (parseNum(std::string_view(key).substr(4), k) && k >= 0 && k < kBindCount) parseNum(val, p.bindings[static_cast<std::size_t>(k)]);
        } else if (key.starts_with("story")) {
            int c = -1;
            if (parseNum(std::string_view(key).substr(5), c) && c >= 0 && c < Profile::kChapters) {
                std::istringstream v(val);
                for (int& r : p.storyRank[static_cast<std::size_t>(c)]) v >> r;
            }
        } else if (key.starts_with("arcade")) {
            int a = -1;
            if (parseNum(std::string_view(key).substr(6), a) && a >= 0 && a < Profile::kArcadeLevels) {
                std::istringstream v(val);
                int u = 0;
                float best = -1;
                v >> u >> best;
                p.arcadeUnlocked[static_cast<std::size_t>(a)] = u != 0;
                p.arcadeBest[static_cast<std::size_t>(a)] = best;
            }
        } else if (key == "extras") {
            for (std::size_t k = 0; k < p.extras.size() && k < val.size(); ++k) p.extras[k] = val[k] == '1';
        } else if (key == "cheats") {
            for (std::size_t k = 0; k < p.cheats.size() && k < val.size(); ++k) p.cheats[k] = val[k] == '1';
        }
    }
    if (version < 2) p.resetBindings(); // version 1 had our own defaults
    p.textureDetail = std::clamp(p.textureDetail, 0, 3);
    p.mouseSensitivityX = std::clamp(p.mouseSensitivityX, 0.05f, 2.0f);
    p.mouseSensitivityY = std::clamp(p.mouseSensitivityY, 0.05f, 2.0f);
    p.antiAlias = std::clamp(p.antiAlias, 0, 4);
    p.musicVolume = std::clamp(p.musicVolume, 0.0f, 1.0f);
    p.soundVolume = std::clamp(p.soundVolume, 0.0f, 1.0f);
    p.brightness = std::clamp(p.brightness, 0.0f, 1.0f);
    // version 2 saved our old 800 x 600 window default without being asked
    if (version < 3 && p.screenWidth == 800 && p.screenHeight == 600 && !p.fullscreen) {
        p.screenWidth = p.screenHeight = 0;
        p.fullscreen = true;
    }
    if (p.screenWidth <= 0 || p.screenHeight <= 0) {
        p.screenWidth = p.screenHeight = 0; // desktop
    } else {
        p.screenWidth = std::max(p.screenWidth, 640);
        p.screenHeight = std::max(p.screenHeight, 480);
    }
    return p;
}

std::filesystem::path ProfileStore::path(int index) const { return dir_ / std::format("profile{}.cfg", index); }

std::vector<ProfileStore::Slot> ProfileStore::list() const {
    std::vector<Slot> out;
    for (int i = 0; i < kMaxProfiles; ++i)
        if (auto p = load(i)) out.push_back({i, p->name});
    return out;
}

std::optional<Profile> ProfileStore::load(int index) const {
    auto data = fs::readFile(path(index));
    if (!data) return std::nullopt;
    return parseProfile(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()));
}

bool ProfileStore::save(int index, const Profile& p) const {
    if (index < 0 || index >= kMaxProfiles) return false;
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    const auto s = serialize(p);
    return fs::writeFile(path(index), std::span(reinterpret_cast<const std::byte*>(s.data()), s.size()));
}

bool ProfileStore::remove(int index) const {
    std::error_code ec;
    return std::filesystem::remove(path(index), ec);
}

int ProfileStore::freeIndex() const {
    std::error_code ec;
    for (int i = 0; i < kMaxProfiles; ++i)
        if (!std::filesystem::exists(path(i), ec)) return i;
    return -1;
}

int ProfileStore::lastUsed() const {
    auto data = fs::readFile(dir_ / "last.txt");
    int i = -1;
    if (data) parseNum(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()), i);
    std::error_code ec;
    if (i >= 0 && i < kMaxProfiles && std::filesystem::exists(path(i), ec)) return i;
    const auto l = list();
    return l.empty() ? -1 : l.front().index;
}

void ProfileStore::setLastUsed(int index) const {
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    const auto s = std::to_string(index);
    fs::writeFile(dir_ / "last.txt", std::span(reinterpret_cast<const std::byte*>(s.data()), s.size()));
}

} // namespace jddvd::frontend
