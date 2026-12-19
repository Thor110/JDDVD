#include "frontend/FrontEnd.hpp"

#include "core/FileSystem.hpp"
#include "core/Log.hpp"
#include "formats/asura/AsuraArchive.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <numeric>
#include <format>
#include <set>
#include <utility>

namespace jddvd::frontend {
namespace {

// String ids (Misc/English.asr), from Dredd.exe (docs/FRONTEND.md).
namespace txt {
constexpr int kBack = 0x5D, kNoRank = 0x5F, kSelect = 0x5C, kYes = 109, kNo = 110;
constexpr int kExit = 0x1EA, kResume = 0x202, kRestart = 0x203, kSave = 0x204, kLoad = 0x205, kQuitGame = 0x206;
constexpr int kLoading = 0x208, kStoryTitle = 0x209, kSelectProfile = 0x20A, kNewProfile = 0x20B, kPauseTitle = 0x20D;
constexpr int kMainTitle = 0x253, kProfilesTitle = 0x280;
constexpr int kYesNoTitle = 0x294, kBattleTitle = 0x298, kControlsTitle = 0x2B7, kChapterName = 0x30E;
constexpr int kArcadeName = 0x2DE, kArcadeTitle = 0x32A, kBestRank = 0x336, kPressKey = 0x337, kKeysTitle = 0x33C;
constexpr int kAudioVideoTitle = 0x34B, kOptionsTitle = 0x352, kAreYouSure = 0x359, kLoadSaveTitle = 0x35E;
constexpr int kEmptySlot = 0x37B, kCreditsTitle = 0x3D2, kGraphicsTitle = 0x3FF, kOptions = 0x115;
constexpr int kDifficulty[3] = {597, 598, 599}; // table 0x614798
constexpr int kRank = 729;                      // 729..733 Cadet .. Judge Dredd (table 0x5ECB8C)
constexpr int kTextureDetail[4] = {0x432, 0x3F9, 0x433, 0x3FA};
constexpr int kBilinear = 0x3FB, kTrilinear = 0x3FC;
constexpr int kAntiAlias[5] = {0x3F7, 0x434, 0x435, 0x436, 0x437};
} // namespace txt

// Arcade index -> level number (table 0x5E9FC4).
constexpr int kArcadeLevel[12] = {11, 9, 5, 6, 4, 2, 3, 0, 8, 10, 7, 1};

constexpr float kLoadingSeconds = 1.2f;
// Front-end music. A page update at 0x490FE0 (code the Ghidra export does
// not hold; found by the report's machine-code scan) plays track 24
// (tension\orchstr1), looped, fading over 0.5 s, whenever the page is
// active or opening and no track is playing (FUN_00426cb0 returns 0).
// Starting a game (FUN_00491880, action 100) fades the music out over
// DAT_00613eb0, which holds 1.0 in the file (report 36); FUN_0049e170
// later stores 0.75 there (when is not traced), so the first game started
// fades over 1 s.
constexpr std::uint32_t kMenuTrack = 24;
constexpr float kMenuTrackFade = 0.5f, kStartGameFade = 1.0f;
constexpr int kBlinkMs = 500;

std::string percent(float v) { return std::format("{:.0f}%", v * 100.0f); }

} // namespace

FrontEnd::FrontEnd(SDL_Window* window, SDL_Renderer* renderer, const asura::ResourceIndex& index, std::filesystem::path dataRoot,
                   std::filesystem::path profileDir, Hooks hooks)
    : window_(window), renderer_(renderer), index_(index), dataRoot_(std::move(dataRoot)), store_(std::move(profileDir)),
      hooks_(std::move(hooks)), textures_(renderer, index) {
    textures_.setDataRoot(dataRoot_);
    loadText();
    loadFonts();
    mixer_ = std::make_unique<AudioMixer>();
    if (!mixer_->ok()) log::warn("front end: no audio device ({})", SDL_GetError());
    bank_.build(index_);
    menus_.playSound = [this](std::uint32_t id, float volume) { playSound(id, volume); };
    menus_.backLabel = str(txt::kBack, "Back");

    // Resolutions offered: the original listed the display's 4:3 modes from
    // 640 x 480 up. We offer every mode the display reports, plus the common
    // modern sizes (16:9, 16:10, 21:9) and classic 4:3 ones that fit the
    // desktop, which the window can use whatever the display lists.
    const SDL_DisplayID display = SDL_GetPrimaryDisplay();
    if (const SDL_DisplayMode* d = SDL_GetDesktopDisplayMode(display); d && d->w >= 640 && d->h >= 480) desktop_ = {d->w, d->h};
    std::set<std::pair<int, int>> modes{desktop_};
    int n = 0;
    if (SDL_DisplayMode** list = SDL_GetFullscreenDisplayModes(display, &n)) {
        for (int i = 0; i < n; ++i)
            if (list[i]->w >= 640 && list[i]->h >= 480) modes.insert({list[i]->w, list[i]->h});
        SDL_free(list);
    }
    static constexpr std::pair<int, int> kCommon[] = {
        {640, 480},   {800, 600},   {1024, 768},  {1280, 960},  {1600, 1200}, {1280, 720},  {1366, 768},  {1600, 900},
        {1920, 1080}, {2560, 1440}, {3200, 1800}, {3840, 2160}, {5120, 2880}, {1280, 800},  {1440, 900},  {1680, 1050},
        {1920, 1200}, {2560, 1600}, {2560, 1080}, {3440, 1440}, {3840, 1600}, {5120, 2160}};
    for (const auto& m : kCommon)
        if (m.first <= desktop_.first && m.second <= desktop_.second) modes.insert(m);
    resolutions_.assign(modes.begin(), modes.end());
    build();
}

FrontEnd::~FrontEnd() {
    if (window_) SDL_StopTextInput(window_);
}

std::string FrontEnd::str(int id, const char* fallback) const {
    const auto& s = text_.get(static_cast<std::size_t>(id));
    return s.empty() ? std::string(fallback) : s;
}

std::string FrontEnd::fmt(int id, const std::string& arg, const char* fallback) const {
    std::string s = str(id, fallback);
    for (const char* spec : {"%ls", "%s", "%d", "%i", "%u"})
        if (auto at = s.find(spec); at != std::string::npos) return s.replace(at, std::string_view(spec).size(), arg);
    return s.empty() ? arg : s + " " + arg;
}

void FrontEnd::loadText() {
    // The game reads the language from the registry; English unless only
    // another language's file is installed.
    for (const char* name : {"Misc/English.asr", "Misc/French.asr", "Misc/Italian.asr", "Misc/Spanish.asr", "Misc/German.asr"}) {
        auto p = fs::resolveCaseInsensitive(dataRoot_, name);
        if (!p) continue;
        try {
            auto d = fs::readFile(*p);
            if (!d) continue;
            const auto a = asura::load(*d);
            for (const auto& c : a.chunks)
                if (c.tagString() == "LTXT") text_ = asura::decodeLTXT(c);
            if (!text_.strings.empty()) {
                log::info("front end: {} strings from {}", text_.strings.size(), name);
                return;
            }
        } catch (const std::exception& e) {
            log::warn("{}: {}", name, e.what());
        }
    }
    log::warn("front end: no string table (Misc/English.asr); using built-in labels");
}

void FrontEnd::loadFonts() {
    auto load = [&](const char* file, ui::UiFont& font) {
        auto p = fs::resolveCaseInsensitive(dataRoot_, file);
        if (!p) { log::warn("front end: {} not found", file); return; }
        try {
            auto d = fs::readFile(*p);
            if (!d) return;
            const auto a = asura::load(*d);
            for (const auto& c : a.chunks)
                if (c.tagString() == "FONT") { font.load(asura::decodeFONT(c), textures_); return; }
        } catch (const std::exception& e) {
            log::warn("{}: {}", file, e.what());
        }
    };
    load("Fonts/Dredds32.asr", itemFont_);  // "Dredd1_28": menu rows
    load("Fonts/Dreddf24.asr", titleFont_); // "Dredd1_24_Outline": titles and prompts
}

void FrontEnd::playSound(std::uint32_t id, float volume) {
    if (!mixer_ || !mixer_->ok()) return;
    auto it = clips_.find(id);
    if (it == clips_.end()) {
        std::shared_ptr<const AudioClip> clip;
        if (const auto* e = bank_.sound(id))
            if (auto d = asura::ResourceIndex::readData(*e)) clip = AudioMixer::loadWav(*d);
        it = clips_.emplace(id, clip).first;
    }
    if (it->second) mixer_->play(it->second, false, volume * profile_.soundVolume);
}

void FrontEnd::saveProfile() {
    if (profileIndex_ >= 0) store_.save(profileIndex_, profile_);
}

void FrontEnd::selectProfile(int index) {
    if (auto p = store_.load(index)) {
        profile_ = *p;
        profileIndex_ = index;
        store_.setLastUsed(index);
        useDesktopIfUnset();
        applyVideo();
    }
}

void FrontEnd::confirm(std::function<void()> yes) {
    yesAction_ = std::move(yes);
    menus_.open(screen::kYesNo);
}

std::string FrontEnd::keyName(std::uint32_t code) const {
    if (code == 0) return str(300, "None");
    if (code == kWheelUp) return str(0x358, "Wheel up");
    if (code == kWheelDown) return str(0x357, "Wheel down");
    if (code >= kMouseBase && code < kMouseBase + 8) {
        // The game numbers DirectInput buttons: 1 left, 2 right, 3 middle.
        const std::uint32_t b = code - kMouseBase;
        const std::uint32_t n = b == 2 ? 3 : b == 3 ? 2 : b;
        return fmt(0x12A, std::to_string(n), "Mouse button");
    }
    const auto s = static_cast<SDL_Scancode>(code);
    switch (s) {
    case SDL_SCANCODE_BACKSPACE: return str(0x118, "Backspace");
    case SDL_SCANCODE_TAB: return str(0x119, "Tab");
    case SDL_SCANCODE_RETURN: return str(0x11A, "Enter");
    case SDL_SCANCODE_ESCAPE: return str(0x11B, "Esc");
    case SDL_SCANCODE_SPACE: return str(0x11C, "Space");
    case SDL_SCANCODE_PAUSE: return str(0x464, "Pause");
    case SDL_SCANCODE_CAPSLOCK: return str(0x356, "Caps Lock");
    case SDL_SCANCODE_PAGEUP: return str(0x120, "Page Up");
    case SDL_SCANCODE_PAGEDOWN: return str(0x121, "Page Down");
    case SDL_SCANCODE_END: return str(0x122, "End");
    case SDL_SCANCODE_HOME: return str(0x123, "Home");
    case SDL_SCANCODE_LEFT: return str(0x124, "Left");
    case SDL_SCANCODE_UP: return str(0x125, "Up");
    case SDL_SCANCODE_RIGHT: return str(0x126, "Right");
    case SDL_SCANCODE_DOWN: return str(0x127, "Down");
    case SDL_SCANCODE_INSERT: return str(0x128, "Insert");
    case SDL_SCANCODE_DELETE: return str(0x129, "Delete");
    case SDL_SCANCODE_SCROLLLOCK: return str(0x3EE, "Scroll Lock");
    case SDL_SCANCODE_NUMLOCKCLEAR: return str(0x3EF, "Num Lock");
    case SDL_SCANCODE_RALT: return str(0x3E7, "Right alt");
    case SDL_SCANCODE_RSHIFT: return str(0x3E8, "Right shift");
    case SDL_SCANCODE_RCTRL: return str(0x3E9, "Right control");
    case SDL_SCANCODE_LSHIFT: return str(0x3EA, "Left shift");
    case SDL_SCANCODE_LCTRL: return str(0x3EB, "Left ctrl");
    case SDL_SCANCODE_LALT: return str(0x3EC, "Left alt");
    default: break;
    }
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F12) {
        const auto f = str(0x3ED, "F");
        const auto num = std::to_string(s - SDL_SCANCODE_F1 + 1);
        return f.find('%') != std::string::npos ? fmt(0x3ED, num, "F") : f + num;
    }
    if (s >= SDL_SCANCODE_KP_1 && s <= SDL_SCANCODE_KP_0)
        return fmt(0x28B, std::to_string(s == SDL_SCANCODE_KP_0 ? 0 : s - SDL_SCANCODE_KP_1 + 1), "Num");
    const char* name = SDL_GetScancodeName(s);
    return name && *name ? name : std::format("#{}", code);
}

void FrontEnd::build() {
    auto changed = [this] { saveProfile(); };
    auto button = [](std::string label, std::function<void()> action) {
        Item it;
        it.label = std::move(label);
        it.action = std::move(action);
        return it;
    };
    auto toggle = [&](std::string label, bool* flag) {
        Item it;
        it.label = std::move(label);
        it.type = Widget::Toggle;
        it.flag = flag;
        it.action = changed;
        return it;
    };
    // A 0..1 float shown as a percentage, in steps of `step`.
    auto percentage = [&](std::string label, float* v, float step, int maxSteps, int minSteps = 0) {
        Item it;
        it.label = std::move(label);
        it.type = Widget::Value;
        it.max = maxSteps;
        it.get = [v, step] { return static_cast<int>(std::lround(*v / step)); };
        it.set = [v, step, minSteps](int i) { *v = static_cast<float>(std::max(i, minSteps)) * step; };
        it.valueText = [step, minSteps](int i) { return percent(static_cast<float>(std::max(i, minSteps)) * step); };
        it.action = changed;
        return it;
    };
    auto choice = [&](std::string label, int* v, std::vector<std::string> names, std::function<void()> action) {
        Item it;
        it.label = std::move(label);
        it.type = Widget::List;
        it.max = static_cast<int>(names.size()) - 1;
        it.get = [v] { return *v; };
        it.set = [v](int i) { *v = i; };
        it.valueText = [names](int i) { return i >= 0 && i < static_cast<int>(names.size()) ? names[static_cast<std::size_t>(i)] : std::string(); };
        it.action = std::move(action);
        return it;
    };

    // Main menu (screen 0): the game's five rows, no Back row.
    {
        auto& p = menus_.add(screen::kMain);
        p.title = str(txt::kMainTitle, "Dredd vs Death");
        p.layout = Page::kNoBackRow;
        p.backAllowed = false;
        p.items.push_back(button(str(486, "Story"), [this] { menus_.open(screen::kStory); }));
        p.items.push_back(button(str(487, "Arcade"), [this] { gameType_ = 2; menus_.open(screen::kLevelSelect); }));
        p.items.push_back(button(str(488, "Battle"), [this] { menus_.open(screen::kBattle); }));
        p.items.push_back(button(str(489, "Options"), [this] { menus_.open(screen::kOptions); }));
        p.items.push_back(button(str(txt::kExit, "Exit"), [this] { confirm([this] {
                                     if (hooks_.quitApp) hooks_.quitApp();
                                 }); }));
    }
    // Story options (screen 2): single player, load, and the two co-op rows
    // (not rebuilt yet).
    {
        auto& p = menus_.add(screen::kStory);
        p.title = str(txt::kStoryTitle, "Story options");
        p.items.push_back(button(str(503, "Single player"), [this] { gameType_ = 0; menus_.open(screen::kLevelSelect); }));
        p.items.push_back(button(str(517, "Load"), [this] { menus_.open(screen::kLoadSave); }));
        for (int id : {685, 686}) {
            auto it = button(str(id, id == 685 ? "Host co-op game" : "Join co-op game"), nullptr);
            it.enabled = false;
            p.items.push_back(it);
        }
    }
    // Battle options (screen 7): multiplayer, not rebuilt yet.
    {
        auto& p = menus_.add(screen::kBattle);
        p.title = str(txt::kBattleTitle, "Battle options");
        for (auto [id, fallback] : {std::pair{683, "1 player vs. bots"}, {75, "Host multiplayer"}, {76, "Join multiplayer"}}) {
            auto it = button(str(id, fallback), nullptr);
            it.enabled = false;
            p.items.push_back(it);
        }
    }
    buildLevelSelect();
    // Options (screen 0x0D): seven rows and Back.
    {
        auto& p = menus_.add(screen::kOptions);
        p.title = str(txt::kOptionsTitle, "Options");
        p.layout = Page::kValueColumn;
        p.items.push_back(button(str(276, "Control options"), [this] { menus_.open(screen::kControls); }));
        p.items.push_back(button(str(278, "Adjust audio/video"), [this] { menus_.open(screen::kAudioVideo); }));
        auto gamespy = toggle(str(1045, "GameSpy default profile"), &profile_.gamespyDefault);
        gamespy.enabled = false; // online play is gone
        p.items.push_back(gamespy);
        {
            Item it;
            it.label = str(628, "Change Profile name");
            it.type = Widget::TextEntry;
            it.text = &renameText_;
            it.maxLength = 31;
            it.prompt = it.label;
            it.action = [this] {
                if (!renameText_.empty()) {
                    profile_.name = renameText_;
                    saveProfile();
                }
                renameText_ = profile_.name;
            };
            p.items.push_back(it);
        }
        p.items.push_back(button(str(696, "Change Profile"), [this] { firstRun_ = false; menus_.open(screen::kProfiles); }));
        p.items.push_back(button(str(524, "Save Profile"), [this] { saveProfile(); playSound(sound::kChange, 1.0f); }));
        p.items.push_back(button(str(184, "Credits"), [this] { menus_.open(screen::kCredits); }));
        p.onOpen = [this] { renameText_ = profile_.name; };
    }
    // Adjust audio/video (screen 0x11). Sound applies at once; the
    // resolution and full screen wait for "Accept changes".
    {
        auto& p = menus_.add(screen::kAudioVideo);
        p.title = str(txt::kAudioVideoTitle, "Adjust audio/video");
        p.layout = Page::kValueColumn;
        p.onOpen = [this] {
            videoWidth_ = profile_.screenWidth;
            videoHeight_ = profile_.screenHeight;
            videoFullscreen_ = profile_.fullscreen;
        };
        p.items.push_back(percentage(str(301, "Music volume:"), &profile_.musicVolume, 0.05f, 20));
        p.items.push_back(percentage(str(302, "SFX volume:"), &profile_.soundVolume, 0.05f, 20));
        {
            std::vector<std::string> modes;
            for (auto [id, fallback] : {std::pair{304, "Stereo"}, {303, "Mono"}, {890, "Surround"}}) modes.push_back(str(id, fallback));
            p.items.push_back(choice(str(305, "Sound output:"), &profile_.speakerMode, modes, changed));
        }
        p.items.push_back(toggle(str(809, "Enable subtitles"), &profile_.subtitles));
        {
            Item it;
            it.label = str(306, "Resolution:");
            it.type = Widget::List;
            it.max = static_cast<int>(resolutions_.size()) - 1;
            it.get = [this] {
                for (std::size_t i = 0; i < resolutions_.size(); ++i)
                    if (resolutions_[i].first == videoWidth_ && resolutions_[i].second == videoHeight_) return static_cast<int>(i);
                return 0;
            };
            it.set = [this](int i) {
                videoWidth_ = resolutions_[static_cast<std::size_t>(i)].first;
                videoHeight_ = resolutions_[static_cast<std::size_t>(i)].second;
            };
            it.valueText = [this](int i) {
                const auto& r = resolutions_[static_cast<std::size_t>(std::clamp(i, 0, static_cast<int>(resolutions_.size()) - 1))];
                const int g = std::gcd(r.first, r.second);
                int aw = r.first / g, ah = r.second / g;
                if (aw == 8 && ah == 5) { aw = 16; ah = 10; }
                const bool named = (aw == 4 && ah == 3) || (aw == 16 && (ah == 9 || ah == 10)) || (aw == 5 && ah == 4);
                std::string text = std::format("{} x {}", r.first, r.second);
                if (named) text += std::format(" ({}:{})", aw, ah);
                else if (r.first * 9 > r.second * 20) text += " (21:9)";
                if (r == desktop_) text += " desktop";
                return text;
            };
            p.items.push_back(it);
        }
        // Ours: the original always ran full screen. Not in the string table.
        p.items.push_back(toggle("Full screen", &videoFullscreen_));
        p.items.back().action = nullptr;
        p.items.push_back(button(str(1022, "Advanced video options"), [this] { menus_.open(screen::kGraphics); }));
        p.items.push_back(button(str(691, "Accept changes"), [this] {
            profile_.screenWidth = videoWidth_;
            profile_.screenHeight = videoHeight_;
            profile_.fullscreen = videoFullscreen_;
            saveProfile();
            applyVideo();
            menus_.back();
        }));
        p.items.push_back(button(str(692, "Reject changes"), [this] { menus_.back(); }));
    }
    // Advanced video options (screen 0x25): five rows, value names from the
    // string table.
    {
        auto& p = menus_.add(screen::kGraphics);
        p.title = str(txt::kGraphicsTitle, "Advanced video options");
        p.layout = Page::kValueColumn;
        std::vector<std::string> detail, filter, aa;
        const char* detailFallback[4] = {"Very low", "Low", "Medium", "High"};
        const char* aaFallback[5] = {"Off", "2x", "4x", "6x", "8x"};
        for (int i = 0; i < 4; ++i) detail.push_back(str(txt::kTextureDetail[i], detailFallback[i]));
        for (int i = 0; i < 5; ++i) aa.push_back(str(txt::kAntiAlias[i], aaFallback[i]));
        filter = {str(txt::kBilinear, "Bilinear"), str(txt::kTrilinear, "Trilinear")};
        p.items.push_back(choice(str(1008, "Texture resolution:"), &profile_.textureDetail, detail, changed));
        {
            Item it;
            it.label = str(1010, "Texture filtering:");
            it.type = Widget::List;
            it.max = 1;
            it.get = [this] { return profile_.trilinear ? 1 : 0; };
            it.set = [this](int i) { profile_.trilinear = i != 0; };
            it.valueText = [filter](int i) { return filter[static_cast<std::size_t>(std::clamp(i, 0, 1))]; };
            it.action = changed;
            p.items.push_back(it);
        }
        {
            Item it;
            it.label = str(1011, "Anisotropic filtering:");
            it.type = Widget::Value;
            it.max = 4;
            it.get = [this] { return profile_.anisotropy; };
            it.set = [this](int i) { profile_.anisotropy = i; };
            it.valueText = [this](int i) { return i < 1 ? str(txt::kAntiAlias[0], "Off") : std::format("{}x", 1 << i); };
            it.action = changed;
            p.items.push_back(it);
        }
        p.items.push_back(choice(str(1014, "Anti-aliasing:"), &profile_.antiAlias, aa, changed));
        p.items.push_back(percentage(str(1068, "Gamma:"), &profile_.brightness, 0.05f, 20));
    }
    // Control options (screen 0x0F): seven rows.
    {
        auto& p = menus_.add(screen::kControls);
        p.title = str(txt::kControlsTitle, "Control options");
        p.layout = Page::kValueColumn;
        p.items.push_back(button(str(693, "Adjust controls"), [this] { menus_.open(screen::kKeyBindings); }));
        p.items.push_back(toggle(str(626, "Invert up/down"), &profile_.invertMouse));
        p.items.push_back(toggle(str(869, "Automatic look ahead"), &profile_.lookSpring));
        // 1..40 steps, shown as a percentage (the game formats "%.0f%%").
        p.items.push_back(percentage(str(985, "Horizontal sensitivity"), &profile_.mouseSensitivityX, 0.05f, 40, 1));
        p.items.push_back(percentage(str(986, "Vertical sensitivity"), &profile_.mouseSensitivityY, 0.05f, 40, 1));
        {
            Item it;
            it.label = str(870, "Crouch mode");
            it.type = Widget::List;
            it.max = 1;
            it.wrap = true; // the game's row has the wrap flag
            it.get = [this] { return profile_.crouchToggle ? 0 : 1; };
            it.set = [this](int i) { profile_.crouchToggle = i == 0; };
            it.valueText = [this](int i) { return i == 0 ? str(871, "Toggle") : str(872, "Hold"); };
            it.action = changed;
            p.items.push_back(it);
        }
        p.items.push_back(toggle(str(893, "Auto aim"), &profile_.autoAim));
    }
    buildKeyBindings();
    buildProfiles();
    // Yes/No (screen 0x1A): "ARE YOU SURE?" over Yes and No; no Back row.
    {
        auto& p = menus_.add(screen::kYesNo);
        p.layout = Page::kNoBackRow;
        p.title = str(txt::kAreYouSure, "Are you sure?");
        p.onOpen = [this] { menus_.page(screen::kYesNo)->focus = 1; }; // No
        p.items.push_back(button(str(txt::kYes, "Yes"), [this] { if (yesAction_) yesAction_(); }));
        p.items.push_back(button(str(txt::kNo, "No"), [this] { menus_.back(); }));
    }
    // Load / save (screen 0x23): ten slots.
    {
        auto& p = menus_.add(screen::kLoadSave);
        p.title = str(txt::kLoadSaveTitle, "Load game");
        for (int i = 0; i < 10; ++i) {
            auto it = button(str(txt::kEmptySlot, "Empty"), nullptr);
            it.enabled = false;
            p.items.push_back(it);
        }
    }
    // Credits (screen 0x24).
    {
        auto& p = menus_.add(screen::kCredits);
        p.title = str(txt::kCreditsTitle, "Credits");
        // The credits page plays track 0x1F, looped, fading the last one
        // over 0.5 s (FUN_0048a940).
        p.onOpen = [this] {
            if (hooks_.playMusic) hooks_.playMusic(0x1F, true, 0.5f);
        };
        p.draw = [](const Ui& u, float alpha) {
            u.text(u.itemFont, "The credits are not rebuilt yet.", 0.5f, 0.45f, 0.6f, kItemColour, ui::kTextCentre | ui::kTextVCentre, alpha);
        };
    }
    // Pause (screen 0x1B): over the game; Escape resumes. The game builds
    // these rows at run time; the labels are its own.
    {
        auto& p = menus_.add(screen::kPause);
        p.title = str(txt::kPauseTitle, "Game paused");
        p.layout = Page::kNoBackRow;
        p.onBack = [this] {
            menus_.closeAll();
            if (hooks_.resume) hooks_.resume();
        };
        p.items.push_back(button(str(txt::kResume, "Resume"), [this] {
            menus_.closeAll();
            if (hooks_.resume) hooks_.resume();
        }));
        p.items.push_back(button(str(txt::kRestart, "Restart"), [this] {
            confirm([this] {
                menus_.closeAll();
                if (hooks_.startLevel) hooks_.startLevel(loadingLevel_);
            });
        }));
        auto save = button(str(txt::kSave, "Save"), nullptr);
        save.enabled = false; // save games are not rebuilt yet
        p.items.push_back(save);
        p.items.push_back(button(str(txt::kLoad, "Load"), [this] { menus_.open(screen::kLoadSave); }));
        p.items.push_back(button(str(txt::kOptions, "Options"), [this] { menus_.open(screen::kOptions); }));
        p.items.push_back(button(str(txt::kQuitGame, "Quit game"), [this] {
            confirm([this] {
                if (hooks_.quitToMenu) hooks_.quitToMenu();
                returnToMenus();
            });
        }));
        // The left and right tabs (0.03, 0.5) and (0.97, 0.5) go to the
        // second tab, page 0x1D (FUN_00487790).
        p.key = [this](SDL_Keycode k) {
            if (k != SDLK_LEFT && k != SDLK_RIGHT) return false;
            menus_.open(screen::kObjectives, false);
            return true;
        };
        p.draw = [this](const Ui& u, float alpha) { drawTabArrows(u, alpha); };
    }
    // The objectives tab (page 0x1D, constructor FUN_0048d6b0): opened by
    // the Scores key or from the pause page's arrows; the game stays
    // paused. A list page with no rows (the panel, its header and corner
    // brackets, titled "OBJECTIVES", string 1); the game draws the
    // objectives inside it (docs/OBJECTIVES.md 6.2).
    {
        auto& p = menus_.add(screen::kObjectives);
        p.title = str(1, "OBJECTIVES");
        p.layout = Page::kNoBackRow;
        p.onBack = [this] {
            menus_.closeAll();
            if (hooks_.resume) hooks_.resume();
        };
        p.key = [this](SDL_Keycode k) {
            const auto scores = profile_.bindings[static_cast<std::size_t>(Bind::Scores)];
            const bool scoresKey = k == SDLK_TAB || (scores > 0 && scores < SDL_SCANCODE_COUNT &&
                                                     k == SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(scores), SDL_KMOD_NONE, false));
            if (scoresKey) {
                menus_.closeAll();
                if (hooks_.resume) hooks_.resume();
                return true;
            }
            if (k == SDLK_LEFT || k == SDLK_RIGHT) {
                menus_.open(screen::kPause, false);
                return true;
            }
            return false;
        };
        p.draw = [this](const Ui& u, float alpha) {
            if (hooks_.drawObjectives) hooks_.drawObjectives(u.area, alpha);
            drawTabArrows(u, alpha);
        };
    }
}

// The pause and objectives pages' tabs: "bird-Arrow-left.tga" at (0.03,
// 0.5) and mirrored at (0.97, 0.5), 1.0 x 1.36, colour 0xFF4DC7FF.
void FrontEnd::drawTabArrows(const Ui& u, float alpha) const {
    if (!u.sprite("bird-Arrow-left.tga", 0.03f, 0.5f, 1.0f, 1.36f, kItemColour, alpha))
        u.text(u.titleFont, "<", 0.03f, 0.5f, 1.5f, kItemColour, ui::kTextCentre | ui::kTextVCentre, alpha);
    if (!u.sprite("bird-Arrow-left.tga", 0.97f, 0.5f, 1.0f, 1.36f, kItemColour, alpha, SDL_FLIP_HORIZONTAL))
        u.text(u.titleFont, ">", 0.97f, 0.5f, 1.5f, kItemColour, ui::kTextCentre | ui::kTextVCentre, alpha);
}

void FrontEnd::buildKeyBindings() {
    // Adjust controls (screen 0x10): the game's 24 rows (table 0x6141B8),
    // 22 actions and the two default layouts. The slot behind each row is
    // matched by the keys the original shows and the code reading each slot
    // (docs/FRONTEND.md).
    static constexpr std::pair<int, Bind> kRows[] = {
        {258, Bind::Fire},      {676, Bind::PrevAmmo},    {677, Bind::NextAmmo},    {260, Bind::Reload},
        {261, Bind::ToggleAim}, {678, Bind::Weapon1},     {679, Bind::Weapon2},     {263, Bind::Forward},
        {264, Bind::Backward},  {265, Bind::StrafeLeft},  {266, Bind::StrafeRight}, {268, Bind::Crouch},
        {269, Bind::Jump},      {270, Bind::Action},      {271, Bind::Challenge},   {272, Bind::Grenade},
        {273, Bind::Melee},     {1064, Bind::Talk},       {1065, Bind::TeamTalk},   {1066, Bind::Tell},
        {1067, Bind::DropWeapon}, {1125, Bind::Console}};
    auto& p = menus_.add(screen::kKeyBindings);
    p.title = str(txt::kKeysTitle, "Adjust controls");
    p.layout = Page::kValueColumn;
    p.onOpen = [this] { rebinding_ = -1; };
    for (auto [label, bind] : kRows) {
        const int slot = static_cast<int>(bind);
        Item it;
        it.label = str(label, bindName(slot));
        it.action = [this, slot] { rebinding_ = slot; };
        it.rightText = [this, slot] {
            if (rebinding_ == slot) return (SDL_GetTicks() / kBlinkMs) % 2 ? std::string("...") : std::string();
            return keyName(profile_.bindings[static_cast<std::size_t>(slot)]);
        };
        p.items.push_back(it);
    }
    for (auto [label, preset] : {std::pair{1049, KeyPreset::ThreeButton}, {1050, KeyPreset::TwoButton}}) {
        Item it;
        it.label = str(label, preset == KeyPreset::ThreeButton ? "Set to 3 button default" : "Set to 2 button default");
        it.action = [this, preset] {
            confirm([this, preset] {
                profile_.resetBindings(preset);
                saveProfile();
                menus_.back();
            });
        };
        p.items.push_back(it);
    }
}

void FrontEnd::buildProfiles() {
    auto& p = menus_.add(screen::kProfiles);
    p.title = str(txt::kProfilesTitle, "Profile");
    p.layout = Page::kNoBackRow;
    p.onOpen = [this] {
        auto* pg = menus_.page(screen::kProfiles);
        pg->backAllowed = !firstRun_;
        pg->items.clear();
        auto chosen = [this](int index) {
            selectProfile(index);
            if (firstRun_) {
                firstRun_ = false;
                menus_.open(screen::kMain, false);
            } else {
                menus_.back();
            }
        };
        for (const auto& s : store_.list()) {
            Item it;
            it.label = s.name;
            if (s.index == profileIndex_) it.label += " *";
            it.action = [chosen, i = s.index] { chosen(i); };
            pg->items.push_back(it);
        }
        Item add;
        add.label = str(txt::kNewProfile, "New profile");
        add.type = Widget::TextEntry;
        add.text = &newProfileName_;
        add.maxLength = 31;
        add.prompt = add.label;
        add.enabled = store_.freeIndex() >= 0;
        newProfileName_.clear();
        add.action = [this, chosen] {
            const int idx = store_.freeIndex();
            if (idx < 0) return;
            Profile np;
            if (!newProfileName_.empty()) np.name = newProfileName_;
            store_.save(idx, np);
            chosen(idx);
        };
        pg->items.push_back(add);
        if (firstRun_) {
            pg->items.push_back({});
            auto& q = pg->items.back();
            q.label = str(txt::kExit, "Exit");
            q.action = [this] { confirm([this] { if (hooks_.quitApp) hooks_.quitApp(); }); };
        } else {
            pg->items.push_back({});
            auto& b = pg->items.back();
            b.label = str(txt::kBack, "Back");
            b.action = [this] { menus_.back(); };
        }
    };
}

void FrontEnd::buildLevelSelect() {
    auto& p = menus_.add(screen::kLevelSelect);
    p.listHidden = true;
    p.onOpen = [this] {
        levelFocus_ = gameType_ == 0 ? difficulty_ : 0;
        if (gameType_ == 0) chapter_ = std::min(chapter_, profile_.chaptersAvailable() - 1);
        else if (!profile_.arcadeUnlocked[static_cast<std::size_t>(arcadeLevel_)]) arcadeLevel_ = 0;
    };
    p.key = [this](SDL_Keycode k) {
        const bool story = gameType_ == 0;
        const int rows = story ? 4 : 2; // story: three difficulties and Back; arcade: Select and Back
        auto step = [&](int dir) {
            if (story) {
                const int n = profile_.chaptersAvailable();
                const int c = std::clamp(chapter_ + dir, 0, n - 1);
                if (c != chapter_) { chapter_ = c; playSound(sound::kChange, 1.0f); }
            } else {
                int a = arcadeLevel_;
                do a += dir; while (a >= 0 && a < Profile::kArcadeLevels && !profile_.arcadeUnlocked[static_cast<std::size_t>(a)]);
                if (a >= 0 && a < Profile::kArcadeLevels) { arcadeLevel_ = a; playSound(sound::kChange, 1.0f); }
            }
        };
        switch (k) {
        case SDLK_LEFT: step(-1); return true;
        case SDLK_RIGHT: step(1); return true;
        case SDLK_UP: levelFocus_ = std::max(0, levelFocus_ - 1); return true;
        case SDLK_DOWN: levelFocus_ = std::min(rows - 1, levelFocus_ + 1); return true;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
        case SDLK_SPACE:
            if (levelFocus_ == rows - 1) { menus_.back(); return true; }
            if (story) { difficulty_ = levelFocus_; startChapter(chapter_); }
            else startArcade(arcadeLevel_);
            return true;
        default: return false;
        }
    };
    p.draw = [this](const Ui& u, float alpha) {
        const bool story = gameType_ == 0;
        u.fill(0.06f, 0.067f, 0.94f, 0.932f, {0.0f, 0.02f, 0.05f, 0.62f * alpha});
        u.brackets(0.06f, 0.067f, 0.94f, 0.932f, kItemColour, alpha);
        const bool canLeft = story ? chapter_ > 0 : arcadeLevel_ > 0;
        const bool canRight = story ? chapter_ < profile_.chaptersAvailable() - 1 : arcadeLevel_ < Profile::kArcadeLevels - 1;
        if (canLeft && !u.sprite("bird-Arrow-left.tga", 0.1f, 0.5f, 1.0f, 1.36f, kItemColour, alpha))
            u.text(u.titleFont, "<", 0.1f, 0.5f, 1.5f, kItemColour, ui::kTextCentre | ui::kTextVCentre, alpha);
        if (canRight && !u.sprite("bird-Arrow-left.tga", 0.9f, 0.5f, 1.0f, 1.36f, kItemColour, alpha, SDL_FLIP_HORIZONTAL))
            u.text(u.titleFont, ">", 0.9f, 0.5f, 1.5f, kItemColour, ui::kTextCentre | ui::kTextVCentre, alpha);
        auto rowColour = [&](int row) { return row == levelFocus_ ? kFocusColour : kItemColour; };
        if (story) {
            const auto card = std::format("\\frontend\\loading\\ch{}.dds", chapter_);
            if (!u.stretch(card, 0.33f, 0.14f, 0.67f, 0.48f, 0xFFFFFFFF, alpha)) u.brackets(0.33f, 0.14f, 0.67f, 0.48f, kItemColour, alpha);
            u.text(u.titleFont, str(txt::kChapterName + 2 * chapter_, ""), 0.5f, 0.53f, 1.0f, kItemColour, ui::kTextCentre | ui::kTextVCentre, alpha);
            static const char* diff[3] = {"Easy", "Normal", "Hard"};
            for (int d = 0; d < 3; ++d)
                u.text(u.itemFont, str(txt::kDifficulty[d], diff[d]), 0.5f, 0.6f + 0.05f * static_cast<float>(d), 0.77f, rowColour(d), ui::kTextCentre | ui::kTextVCentre, alpha);
            const int rank = profile_.storyRank[static_cast<std::size_t>(chapter_)][static_cast<std::size_t>(std::clamp(levelFocus_, 0, 2))];
            u.text(u.itemFont, str(txt::kBestRank, "Best rank:"), 0.3f, 0.76f, 0.6f, kItemColour, ui::kTextLeft | ui::kTextVCentre, alpha);
            u.text(u.itemFont, rank < 0 ? str(txt::kNoRank, "-") : str(txt::kRank + std::clamp(rank, 0, 4), ""), 0.7f, 0.76f, 0.6f, 0xFFFFFFFF,
                   ui::kTextRight | ui::kTextVCentre, alpha);
            u.text(u.itemFont, str(txt::kBack, "Back"), 0.5f, 0.825f, 0.77f, rowColour(3), ui::kTextCentre | ui::kTextVCentre, alpha);
        } else {
            u.text(u.titleFont, str(txt::kArcadeTitle + arcadeLevel_, std::format("Arcade {}", arcadeLevel_ + 1).c_str()), 0.5f, 0.5f, 1.0f,
                   kItemColour, ui::kTextCentre | ui::kTextVCentre | ui::kTextWrap, alpha, 0.4f);
            u.text(u.itemFont, str(txt::kSelect, "Select"), 0.5f, 0.23f, 0.77f, rowColour(0), ui::kTextCentre | ui::kTextVCentre, alpha);
            const float best = profile_.arcadeBest[static_cast<std::size_t>(arcadeLevel_)];
            u.text(u.itemFont, str(txt::kBestRank, "Best:"), 0.3f, 0.76f, 0.6f, kItemColour, ui::kTextLeft | ui::kTextVCentre, alpha);
            u.text(u.itemFont, best < 0 ? str(txt::kNoRank, "-") : std::format("{:.0f}", best), 0.7f, 0.76f, 0.6f, 0xFFFFFFFF,
                   ui::kTextRight | ui::kTextVCentre, alpha);
            u.text(u.itemFont, str(txt::kBack, "Back"), 0.5f, 0.825f, 0.77f, rowColour(1), ui::kTextCentre | ui::kTextVCentre, alpha);
        }
    };
}

void FrontEnd::startChapter(int chapter) {
    loadingImage_ = std::format("\\frontend\\loading\\ch{}.dds", chapter);
    loadingHeader_ = str(txt::kChapterName + 2 * chapter, "");
    loadingBody_ = str(txt::kChapterName + 1 + 2 * chapter, "");
    loadingLevel_ = std::format("sp_{:02}.", chapter);
    playSound(sound::kStart, 1.0f);
    if (hooks_.playMusic) hooks_.playMusic(0, false, kStartGameFade);
    menus_.closeAll();
    state_ = State::Loading;
    loadingTime_ = 0;
    menuMusicAsked_ = false;
}

void FrontEnd::startArcade(int level) {
    loadingImage_ = "\\frontend\\loading\\loading.dds";
    loadingHeader_ = str(txt::kArcadeName + 2 * level, "");
    loadingBody_ = str(txt::kArcadeName + 1 + 2 * level, "");
    // The game maps the arcade index to a level number (0x5E9FC4); the
    // level files are ar_01 .. ar_12. Which number goes with which file is
    // not confirmed yet.
    loadingLevel_ = std::format("ar_{:02}.", kArcadeLevel[std::clamp(level, 0, 11)] + 1);
    playSound(sound::kStart, 1.0f);
    if (hooks_.playMusic) hooks_.playMusic(0, false, kStartGameFade);
    menus_.closeAll();
    state_ = State::Loading;
    loadingTime_ = 0;
    menuMusicAsked_ = false;
}

// The startup sequence (FUN_004905a0) plays three entries from a table in
// the executable (0x5ECBF0): "vug", "sierra" and "rebel", all movies, each
// FMVs/<name>.bik (FUN_00565ff0). A movie that will not open is passed
// over. A key ends the movie playing; the sequence then goes on with the
// next entry (the check that would skip the rest compares the movie's
// result with 3, which the movie function never returns). After the third
// entry comes the title screen (FUN_00492820). A movie our decoder cannot
// decode is passed over like a missing one (ours).
void FrontEnd::nextSplash() {
    static constexpr const char* kSplash[3] = {"vug", "sierra", "rebel"};
    movie_.reset();
    while (++splash_ < 3) {
        const std::string name = std::string("FMVs/") + kSplash[splash_] + ".bik";
        const auto path = fs::resolveCaseInsensitive(dataRoot_, name);
        if (!path) continue;
        auto data = fs::readFile(*path);
        if (!data) continue;
        auto movie = std::make_unique<Movie>();
        std::string error;
        if (!movie->open(std::move(*data), renderer_, 1.0f, error)) {
            log::warn("{}: {}", name, error);
            continue;
        }
        movie_ = std::move(movie);
        return;
    }
    state_ = State::Title;
    time_ = 0;
}

void FrontEnd::start() {
    state_ = State::Splash;
    splash_ = -1;
    time_ = 0;
    // No profile is loaded until the profile page (as in the original). The
    // window starts with the video settings of the profile used last, or at the desktop's
    // resolution on the first launch (ours: where the original keeps video
    // settings between runs is not traced).
    if (profileIndex_ < 0) {
        const int last = store_.lastUsed();
        const auto p = last >= 0 ? store_.load(last) : std::nullopt;
        if (p && p->screenWidth > 0 && p->screenHeight > 0) {
            if (hooks_.applyVideo) hooks_.applyVideo(*p);
        } else {
            useDesktopIfUnset();
            applyVideo();
        }
    }
}

void FrontEnd::openPause() {
    if (state_ != State::Game || menus_.active()) return;
    menus_.open(screen::kPause, false);
}

void FrontEnd::openObjectives() {
    if (state_ != State::Game || menus_.active()) return;
    menus_.open(screen::kObjectives, false);
}

void FrontEnd::toggleFullscreen() {
    profile_.fullscreen = !profile_.fullscreen;
    videoFullscreen_ = profile_.fullscreen;
    saveProfile();
    applyVideo();
}

void FrontEnd::useDesktopIfUnset() {
    if (profile_.screenWidth > 0 && profile_.screenHeight > 0) return;
    profile_.screenWidth = desktop_.first;
    profile_.screenHeight = desktop_.second;
    profile_.fullscreen = true;
    saveProfile();
}

void FrontEnd::applyVideo() {
    if (hooks_.applyVideo) hooks_.applyVideo(profile_);
}

void FrontEnd::returnToMenus() {
    state_ = State::Menus;
    menus_.closeAll();
    menus_.open(screen::kMain, false);
}

Ui FrontEnd::ui() const {
    Ui u;
    u.r = renderer_;
    u.textures = const_cast<ui::TextureCache*>(&textures_);
    u.itemFont = &itemFont_;
    u.titleFont = &titleFont_;
    u.area = area_;
    u.time = time_;
    return u;
}

void FrontEnd::handleEvent(const SDL_Event& e) {
    if (state_ == State::Loading) return;
    if (state_ == State::Splash) {
        if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) nextSplash();
        return;
    }
    if (state_ == State::Title) {
        if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            state_ = State::Menus;
            // The original (FUN_00491ed0) opens the profile page whenever no
            // profile is loaded, and on the PC nothing loads one before the
            // title screen: so the page comes up at every start, with Quit
            // in place of Back. Choosing or creating a profile goes on to the
            // main menu. With a profile loaded it goes to the main menu.
            if (profileIndex_ < 0) {
                firstRun_ = true;
                menus_.open(screen::kProfiles, false);
            } else {
                menus_.open(screen::kMain, false);
            }
        }
        return;
    }
    if (!menus_.active()) return;
    // Waiting for a key on the bindings page: the next key or button binds.
    if (rebinding_ >= 0 && !menus_.transitioning()) {
        std::uint32_t code = 0;
        bool cancel = false;
        if (e.type == SDL_EVENT_KEY_DOWN) {
            const auto s = e.key.scancode;
            if (s == SDL_SCANCODE_ESCAPE) cancel = true;
            // the game refuses Tab, Ctrl, Alt and the Windows keys
            else if (s != SDL_SCANCODE_TAB && s != SDL_SCANCODE_LGUI && s != SDL_SCANCODE_RGUI && s != SDL_SCANCODE_APPLICATION &&
                     s != SDL_SCANCODE_LCTRL && s != SDL_SCANCODE_RCTRL && s != SDL_SCANCODE_LALT && s != SDL_SCANCODE_RALT)
                code = static_cast<std::uint32_t>(s);
            else return;
        } else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            code = kMouseBase + e.button.button;
        } else if (e.type == SDL_EVENT_MOUSE_WHEEL && e.wheel.y != 0) {
            code = e.wheel.y > 0 ? kWheelUp : kWheelDown;
        } else {
            return;
        }
        if (!cancel) {
            for (std::size_t k = kFirstButtonBind; k < profile_.bindings.size(); ++k)
                if (profile_.bindings[k] == code) profile_.bindings[k] = 0; // one action per key
            profile_.bindings[static_cast<std::size_t>(rebinding_)] = code;
            saveProfile();
            playSound(sound::kChange, 1.0f);
        }
        rebinding_ = -1;
        return;
    }
    menus_.handleEvent(e, ui());
}

void FrontEnd::update(float dt) {
    time_ += dt;
    if (mixer_) mixer_->update();
    menus_.update(dt);
    // text entry needs SDL's text input (IME, keyboard layouts)
    const bool wantText = menus_.editing();
    if (wantText != SDL_TextInputActive(window_)) {
        if (wantText) SDL_StartTextInput(window_);
        else SDL_StopTextInput(window_);
    }
    if (state_ == State::Splash && (!movie_ || !movie_->update(dt))) nextSplash();
    // Menu music (kMenuTrack above). Ours: it is asked for once per visit to
    // the title and menus rather than every frame, so a missing file is not
    // reopened each frame; which page classes run the original's check is
    // not traced, so the title and every out-of-game menu do.
    if ((state_ == State::Title || state_ == State::Menus) && !menuMusicAsked_ && hooks_.playMusic && hooks_.musicTrack &&
        hooks_.musicTrack() == 0) {
        menuMusicAsked_ = true;
        hooks_.playMusic(kMenuTrack, true, kMenuTrackFade);
    }
    if (state_ == State::Game) menuMusicAsked_ = false;
    if (state_ == State::Loading) {
        loadingTime_ += dt;
        if (loadingTime_ >= kLoadingSeconds) {
            state_ = State::Game;
            if (hooks_.startLevel) hooks_.startLevel(loadingLevel_);
        }
    }
}

void FrontEnd::renderTitle(const Ui& u) const {
    u.fill(0, 0, 1, 1, {0, 0, 0, 1});
    if (!u.stretch("\\frontend\\loading\\titl_512.dds", 0, 0, 1, 1, 0xFFFFFFFF))
        u.text(u.titleFont, "JUDGE DREDD: DREDD VS DEATH", 0.5f, 0.4f, 1.4f, kItemColour, ui::kTextCentre | ui::kTextVCentre);
    if ((static_cast<int>(time_ * 1000) / kBlinkMs) % 2 == 0)
        u.text(u.titleFont, str(txt::kPressKey, "Press any key"), 0.5f, 0.92f, 1.0f, 0xFFFFFFFF, ui::kTextCentre | ui::kTextVCentre);
}

void FrontEnd::renderLoading(const Ui& u) const {
    u.fill(0, 0, 1, 1, {0, 0, 0, 1});
    if (!u.stretch(loadingImage_, 0, 0, 1, 1, 0xFFFFFFFF)) u.stretch("\\frontend\\loading\\loading.dds", 0, 0, 1, 1, 0xFFFFFFFF);
    u.text(u.titleFont, loadingHeader_, 0.5f, 0.075f, 1.0f, 0xFFFFFFFF, ui::kTextCentre | ui::kTextVCentre | ui::kTextWrap, 1.0f, 1.0f);
    u.text(u.itemFont, loadingBody_, 0.05f, 0.18f, 0.6f, 0xFF7FFFFF, ui::kTextLeft | ui::kTextWrap, 1.0f, 0.9f);
    const float progress = std::min(1.0f, loadingTime_ / kLoadingSeconds);
    u.fill(0.1f, 0.9f, 0.9f, 0.94f, {0.1f, 0.0f, 0.0f, 0.8f});
    u.fill(0.1f, 0.9f, 0.1f + 0.8f * progress, 0.94f, argb(0xFFAA0000));
    u.text(u.titleFont, str(txt::kLoading, "Loading"), 0.5f, 0.92f, 0.8f, 0xFFFFFFFF, ui::kTextCentre | ui::kTextVCentre);
}

void FrontEnd::renderBrightness(int width, int height) const {
    // The game sets a gamma ramp; we approximate it with a darkening or
    // lightening layer (0.5 = unchanged).
    const float b = profile_.brightness;
    if (std::fabs(b - 0.5f) < 0.01f) return;
    const SDL_FRect all{0, 0, static_cast<float>(width), static_cast<float>(height)};
    if (b < 0.5f) {
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColorFloat(renderer_, 0, 0, 0, (0.5f - b) * 1.2f);
    } else {
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_ADD);
        SDL_SetRenderDrawColorFloat(renderer_, 1, 1, 1, (b - 0.5f) * 0.4f);
    }
    SDL_RenderFillRect(renderer_, &all);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
}

void FrontEnd::render(int width, int height) {
    // The menus are laid out on 4:3, centred (the game ran 4:3 modes only).
    float h = static_cast<float>(height), w = h * 4.0f / 3.0f;
    if (w > static_cast<float>(width)) { w = static_cast<float>(width); h = w * 0.75f; }
    area_ = {(static_cast<float>(width) - w) / 2, (static_cast<float>(height) - h) / 2, w, h};
    const Ui u = ui();
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    switch (state_) {
    case State::Splash:
        if (movie_) movie_->render(renderer_, width, height);
        return;
    case State::Title: renderTitle(u); break;
    case State::Loading: renderLoading(u); break;
    case State::Menus:
    case State::Game:
        if (state_ == State::Game && menus_.active()) {
            const SDL_FRect all{0, 0, static_cast<float>(width), static_cast<float>(height)};
            SDL_SetRenderDrawColorFloat(renderer_, 0, 0, 0, 0.35f);
            SDL_RenderFillRect(renderer_, &all);
        }
        menus_.render(u);
        break;
    }
    renderBrightness(width, height);
    // the game's own pointer while a menu takes the mouse
    float mx = 0, my = 0;
    SDL_GetMouseState(&mx, &my);
    const bool pointer = wantsInput() && state_ != State::Loading && state_ != State::Title && state_ != State::Splash;
    SDL_Texture* arrow = pointer ? const_cast<ui::TextureCache&>(textures_).get("\\frontend\\arrow.dds") : nullptr;
    if (arrow) {
        SDL_HideCursor();
        if (SDL_Texture* t = arrow) {
            float tw = 0, th = 0;
            SDL_GetTextureSize(t, &tw, &th);
            const float s = u.spriteScale();
            const SDL_FRect dst{mx, my, tw * s, th * s};
            SDL_SetTextureColorModFloat(t, 1, 1, 1);
            SDL_SetTextureAlphaModFloat(t, 1);
            SDL_RenderTexture(renderer_, t, nullptr, &dst);
        }
    } else if (pointer) {
        SDL_ShowCursor();
    }
}

} // namespace jddvd::frontend
