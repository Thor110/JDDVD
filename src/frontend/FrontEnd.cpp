#include "frontend/FrontEnd.hpp"

#include "core/FileSystem.hpp"
#include "core/Log.hpp"
#include "formats/asura/AsuraArchive.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <format>
#include <set>
#include <utility>

namespace jddvd::frontend {
namespace {

// String ids (Misc/English.asr), from Dredd.exe (docs/FRONTEND.md).
namespace txt {
constexpr int kBack = 0x5D, kNoRank = 0x5F, kSelect = 0x5C;
constexpr int kLoading = 0x208, kSinglePlayerTitle = 0x209, kNewProfile = 0x20B, kPauseTitle = 0x20D;
constexpr int kMainTitle = 0x253, kProfileNamePrompt = 0x274, kProfilesTitle = 0x280, kProfileRow = 0x28F;
constexpr int kYesNoTitle = 0x294, kMultiplayerTitle = 0x298, kControlsTitle = 0x2B7, kChapterName = 0x30E;
constexpr int kArcadeName = 0x2DE, kArcadeTitle = 0x32A, kBestRank = 0x336, kPressKey = 0x337, kKeysTitle = 0x33C;
constexpr int kSoundDisplayTitle = 0x34B, kOptionsTitle = 0x352, kQuitQuestion = 0x359, kLoadSaveTitle = 0x35E;
constexpr int kEmptySlot = 0x37B, kCreditsTitle = 0x3D2, kGraphicsTitle = 0x3FF, kQuit = 0x1EA;
constexpr int kTextureDetail[4] = {0x432, 0x3F9, 0x433, 0x3FA};
constexpr int kOff = 0x3FB, kOn = 0x3FC;
constexpr int kAntiAlias[5] = {0x3F7, 0x434, 0x435, 0x436, 0x437};
} // namespace txt

constexpr float kLoadingSeconds = 1.2f;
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

    // Resolutions offered: 4:3 modes of at least 640x480, as the game lists
    // them; common ones when the display reports none.
    std::set<std::pair<int, int>> modes;
    int n = 0;
    if (SDL_DisplayMode** list = SDL_GetFullscreenDisplayModes(SDL_GetPrimaryDisplay(), &n)) {
        for (int i = 0; i < n; ++i)
            if (list[i]->w >= 640 && list[i]->h >= 480 && list[i]->w * 3 == list[i]->h * 4) modes.insert({list[i]->w, list[i]->h});
        SDL_free(list);
    }
    if (modes.empty())
        for (auto m : {std::pair{640, 480}, {800, 600}, {1024, 768}, {1280, 960}, {1600, 1200}}) modes.insert(m);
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
        if (hooks_.applyVideo) hooks_.applyVideo(profile_);
    }
}

void FrontEnd::confirm(const std::string& question, std::function<void()> yes) {
    yesNoQuestion_ = question;
    yesAction_ = std::move(yes);
    menus_.open(screen::kYesNo);
}

std::string FrontEnd::keyName(std::uint32_t code) const {
    if (code == 0) return str(300, "None");
    if (code == kWheelUp) return str(0x358, "Wheel up");
    if (code == kWheelDown) return str(0x357, "Wheel down");
    if (code >= kMouseBase && code < kMouseBase + 8) return fmt(0x12A, std::to_string(code - kMouseBase), "Mouse");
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
    case SDL_SCANCODE_LSHIFT: return str(0x3E7, "Left Shift");
    case SDL_SCANCODE_RSHIFT: return str(0x3E8, "Right Shift");
    case SDL_SCANCODE_LCTRL: return str(0x3E9, "Left Ctrl");
    case SDL_SCANCODE_RCTRL: return str(0x3EA, "Right Ctrl");
    case SDL_SCANCODE_LALT: return str(0x3EB, "Left Alt");
    case SDL_SCANCODE_RALT: return str(0x3EC, "Right Alt");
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
    auto applied = [this] {
        saveProfile();
        if (hooks_.applyVideo) hooks_.applyVideo(profile_);
    };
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

    // Main menu (screen 0): five rows, no Back row. Row labels are ours until
    // the game's item table is read (report 26).
    {
        auto& p = menus_.add(screen::kMain);
        p.title = str(txt::kMainTitle, "Main menu");
        p.layout = Page::kNoBackRow;
        p.backAllowed = false;
        p.items.push_back(button("Single player", [this] { menus_.open(screen::kSinglePlayer); }));
        auto mp = button("Multiplayer", nullptr);
        mp.enabled = false; // not rebuilt yet
        p.items.push_back(mp);
        p.items.push_back(button("Options", [this] { menus_.open(screen::kOptions); }));
        p.items.push_back(button("Profiles", [this] { firstRun_ = false; menus_.open(screen::kProfiles); }));
        p.items.push_back(button(str(txt::kQuit, "Quit"), [this] { confirm(str(txt::kQuitQuestion, "Quit the game?"), [this] {
                                     if (hooks_.quitApp) hooks_.quitApp();
                                 }); }));
    }
    // Single player (screen 2).
    {
        auto& p = menus_.add(screen::kSinglePlayer);
        p.title = str(txt::kSinglePlayerTitle, "Single player");
        p.items.push_back(button("Story", [this] { gameType_ = 0; menus_.open(screen::kLevelSelect); }));
        p.items.push_back(button("Arcade", [this] { gameType_ = 2; menus_.open(screen::kLevelSelect); }));
        p.items.push_back(button("Load game", [this] { menus_.open(screen::kLoadSave); }));
    }
    buildLevelSelect();
    // Options (screen 0x0D): seven rows and Back.
    {
        auto& p = menus_.add(screen::kOptions);
        p.title = str(txt::kOptionsTitle, "Options");
        p.items.push_back(button("Controls", [this] { menus_.open(screen::kControls); }));
        p.items.push_back(button("Sound and display", [this] { menus_.open(screen::kSoundDisplay); }));
        p.items.push_back(button("Graphics", [this] { menus_.open(screen::kGraphics); }));
        p.items.push_back(toggle("Subtitles", &profile_.subtitles));
        p.items.push_back(button("Change profile", [this] { firstRun_ = false; menus_.open(screen::kProfiles); }));
        p.items.push_back(button("Save profile", [this] { saveProfile(); playSound(sound::kChange, 1.0f); }));
        p.items.push_back(button("Credits", [this] { menus_.open(screen::kCredits); }));
    }
    // Sound and display (screen 0x11): values in a right-hand column.
    {
        auto& p = menus_.add(screen::kSoundDisplay);
        p.title = str(txt::kSoundDisplayTitle, "Sound and display");
        p.layout = Page::kValueColumn;
        p.items.push_back(percentage("Music volume", &profile_.musicVolume, 0.1f, 10));
        p.items.push_back(percentage("Sound volume", &profile_.soundVolume, 0.1f, 10));
        p.items.push_back(choice("Speakers", &profile_.speakerMode, {"Stereo", "Mono"}, changed));
        p.items.push_back(percentage("Head bob", &profile_.headBob, 0.1f, 10));
        {
            Item it;
            it.label = "Resolution";
            it.type = Widget::List;
            it.max = static_cast<int>(resolutions_.size()) - 1;
            it.get = [this] {
                for (std::size_t i = 0; i < resolutions_.size(); ++i)
                    if (resolutions_[i].first == profile_.screenWidth && resolutions_[i].second == profile_.screenHeight) return static_cast<int>(i);
                return 0;
            };
            it.set = [this](int i) {
                profile_.screenWidth = resolutions_[static_cast<std::size_t>(i)].first;
                profile_.screenHeight = resolutions_[static_cast<std::size_t>(i)].second;
            };
            it.valueText = [this](int i) {
                const auto& r = resolutions_[static_cast<std::size_t>(std::clamp(i, 0, static_cast<int>(resolutions_.size()) - 1))];
                return std::format("{} x {}", r.first, r.second);
            };
            it.action = applied;
            p.items.push_back(it);
        }
        auto full = toggle("Full screen", &profile_.fullscreen);
        full.action = applied;
        p.items.push_back(full);
        p.items.push_back(percentage("Mouse speed (left/right)", &profile_.mouseSensitivityX, 0.1f, 30, 1));
        p.items.push_back(percentage("Mouse speed (up/down)", &profile_.mouseSensitivityY, 0.1f, 30, 1));
    }
    // Graphics (screen 0x25): five rows, value names from the string table.
    {
        auto& p = menus_.add(screen::kGraphics);
        p.title = str(txt::kGraphicsTitle, "Graphics");
        p.layout = Page::kValueColumn;
        std::vector<std::string> detail, aa;
        const char* detailFallback[4] = {"Low", "Medium", "High", "Full"};
        const char* aaFallback[5] = {"None", "2x", "4x", "6x", "8x"};
        for (int i = 0; i < 4; ++i) detail.push_back(str(txt::kTextureDetail[i], detailFallback[i]));
        for (int i = 0; i < 5; ++i) aa.push_back(str(txt::kAntiAlias[i], aaFallback[i]));
        p.items.push_back(choice("Texture detail", &profile_.textureDetail, detail, changed));
        {
            Item it;
            it.label = "Trilinear filtering";
            it.type = Widget::List;
            it.max = 1;
            it.get = [this] { return profile_.trilinear ? 1 : 0; };
            it.set = [this](int i) { profile_.trilinear = i != 0; };
            it.valueText = [this](int i) { return i ? str(txt::kOn, "On") : str(txt::kOff, "Off"); };
            it.action = changed;
            p.items.push_back(it);
        }
        {
            Item it;
            it.label = "Anisotropic filtering";
            it.type = Widget::Value;
            it.max = 4;
            it.get = [this] { return profile_.anisotropy; };
            it.set = [this](int i) { profile_.anisotropy = i; };
            it.valueText = [this](int i) { return i < 1 ? str(txt::kOff, "Off") : std::format("{}x", 1 << i); };
            it.action = changed;
            p.items.push_back(it);
        }
        p.items.push_back(choice("Anti-aliasing", &profile_.antiAlias, aa, changed));
        p.items.push_back(percentage("Brightness", &profile_.brightness, 0.05f, 20));
    }
    // Controls (screen 0x0F): seven rows.
    {
        auto& p = menus_.add(screen::kControls);
        p.title = str(txt::kControlsTitle, "Controls");
        p.layout = Page::kValueColumn;
        p.items.push_back(button("Configure keys", [this] { menus_.open(screen::kKeyBindings); }));
        p.items.push_back(toggle("Invert mouse", &profile_.invertMouse));
        p.items.push_back(percentage("Mouse speed (left/right)", &profile_.mouseSensitivityX, 0.1f, 30, 1));
        p.items.push_back(percentage("Mouse speed (up/down)", &profile_.mouseSensitivityY, 0.1f, 30, 1));
        p.items.push_back(toggle("Look spring", &profile_.lookSpring));
        p.items.push_back(toggle("Crouch toggles", &profile_.crouchToggle));
        p.items.push_back(button("Default keys", [this] {
            confirm("Restore the default keys?", [this] {
                profile_.resetBindings();
                saveProfile();
                menus_.back();
            });
        }));
    }
    buildKeyBindings();
    buildProfiles();
    // Yes/No (screen 0x1A): the question replaces the title; no Back row.
    {
        auto& p = menus_.add(screen::kYesNo);
        p.layout = Page::kNoBackRow;
        p.onOpen = [this] {
            auto* pg = menus_.page(screen::kYesNo);
            pg->title = yesNoQuestion_.empty() ? str(txt::kYesNoTitle, "Are you sure?") : yesNoQuestion_;
            pg->focus = 1; // No
        };
        p.items.push_back(button("Yes", [this] { if (yesAction_) yesAction_(); }));
        p.items.push_back(button("No", [this] { menus_.back(); }));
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
        p.draw = [](const Ui& u, float alpha) {
            u.text(u.itemFont, "The credits are not rebuilt yet.", 0.5f, 0.45f, 0.6f, kItemColour, ui::kTextCentre | ui::kTextVCentre, alpha);
        };
    }
    // Pause (screen 0x1B): over the game; Escape resumes.
    {
        auto& p = menus_.add(screen::kPause);
        p.title = str(txt::kPauseTitle, "Paused");
        p.layout = Page::kNoBackRow;
        p.onBack = [this] {
            menus_.closeAll();
            if (hooks_.resume) hooks_.resume();
        };
        p.items.push_back(button("Resume", [this] {
            menus_.closeAll();
            if (hooks_.resume) hooks_.resume();
        }));
        p.items.push_back(button("Options", [this] { menus_.open(screen::kOptions); }));
        p.items.push_back(button("Restart level", [this] {
            confirm("Restart the level?", [this] {
                menus_.closeAll();
                if (hooks_.startLevel) hooks_.startLevel(loadingLevel_);
            });
        }));
        p.items.push_back(button("Quit to main menu", [this] {
            confirm("Quit to the main menu?", [this] {
                if (hooks_.quitToMenu) hooks_.quitToMenu();
                returnToMenus();
            });
        }));
    }
}

void FrontEnd::buildKeyBindings() {
    auto& p = menus_.add(screen::kKeyBindings);
    p.title = str(txt::kKeysTitle, "Configure keys");
    p.layout = Page::kValueColumn;
    p.onOpen = [this] { rebinding_ = -1; };
    for (int slot = kFirstButtonBind; slot < kFirstButtonBind + 24; ++slot) {
        Item it;
        it.label = bindName(slot);
        it.action = [this, slot] { rebinding_ = slot; };
        it.rightText = [this, slot] {
            if (rebinding_ == slot) return (SDL_GetTicks() / kBlinkMs) % 2 ? std::string("...") : std::string();
            return keyName(profile_.bindings[static_cast<std::size_t>(slot)]);
        };
        p.items.push_back(it);
    }
}

void FrontEnd::buildProfiles() {
    auto& p = menus_.add(screen::kProfiles);
    p.title = str(txt::kProfilesTitle, "Profiles");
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
            it.label = fmt(txt::kProfileRow, s.name, "");
            if (s.index == profileIndex_) it.label += " *";
            it.action = [chosen, i = s.index] { chosen(i); };
            pg->items.push_back(it);
        }
        Item add;
        add.label = str(txt::kNewProfile, "New profile");
        add.type = Widget::TextEntry;
        add.text = &newProfileName_;
        add.maxLength = 31;
        add.prompt = str(txt::kProfileNamePrompt, "Enter your name");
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
            q.label = str(txt::kQuit, "Quit");
            q.action = [this] { confirm(str(txt::kQuitQuestion, "Quit the game?"), [this] { if (hooks_.quitApp) hooks_.quitApp(); }); };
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
            static const char* diff[3] = {"Easy", "Normal", "Hard"}; // ours until the game's labels are read
            for (int d = 0; d < 3; ++d)
                u.text(u.itemFont, diff[d], 0.5f, 0.6f + 0.05f * static_cast<float>(d), 0.77f, rowColour(d), ui::kTextCentre | ui::kTextVCentre, alpha);
            const int rank = profile_.storyRank[static_cast<std::size_t>(chapter_)][static_cast<std::size_t>(std::clamp(levelFocus_, 0, 2))];
            u.text(u.itemFont, str(txt::kBestRank, "Best rank:"), 0.3f, 0.76f, 0.6f, kItemColour, ui::kTextLeft | ui::kTextVCentre, alpha);
            u.text(u.itemFont, rank < 0 ? str(txt::kNoRank, "-") : std::format("{}", rank), 0.7f, 0.76f, 0.6f, 0xFFFFFFFF,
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
    menus_.closeAll();
    state_ = State::Loading;
    loadingTime_ = 0;
}

void FrontEnd::startArcade(int level) {
    loadingImage_ = "\\frontend\\loading\\loading.dds";
    loadingHeader_ = str(txt::kArcadeName + 2 * level, "");
    loadingBody_ = str(txt::kArcadeName + 1 + 2 * level, "");
    loadingLevel_ = std::format("ar_{:02}.", level + 1); // the game maps arcade index to level through a table (report 26)
    playSound(sound::kStart, 1.0f);
    menus_.closeAll();
    state_ = State::Loading;
    loadingTime_ = 0;
}

void FrontEnd::start() {
    state_ = State::Title;
    time_ = 0;
}

void FrontEnd::openPause() {
    if (state_ != State::Game || menus_.active()) return;
    menus_.open(screen::kPause, false);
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
    if (state_ == State::Title) {
        if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            state_ = State::Menus;
            const int last = store_.lastUsed();
            if (last < 0) {
                firstRun_ = true;
                menus_.open(screen::kProfiles, false);
            } else {
                selectProfile(last);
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
            else if (s != SDL_SCANCODE_TAB && s != SDL_SCANCODE_LGUI && s != SDL_SCANCODE_RGUI && s != SDL_SCANCODE_APPLICATION)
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
            for (auto& b : profile_.bindings)
                if (b == code) b = 0; // one action per key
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
    const bool pointer = wantsInput() && state_ != State::Loading && state_ != State::Title;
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
