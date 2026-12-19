#pragma once
// The game's front end: title screen, profiles, main menu, level select,
// options (sound, display, graphics, controls, key bindings), credits,
// loading screen and the in-game pause menu, laid out and behaving as in
// Dredd.exe (docs/FRONTEND.md). Text comes from the user's own string table
// (Misc/English.asr) by the ids the game uses; menus whose rows the Ghidra
// export could not show use our own wording until report 26 gives the ids.

#include "engine/AudioMixer.hpp"
#include "formats/asura/Chunks.hpp"
#include "formats/asura/ResourceIndex.hpp"
#include "formats/asura/SoundBank.hpp"
#include "frontend/Menu.hpp"
#include "frontend/Movie.hpp"
#include "frontend/Profile.hpp"
#include "frontend/UiFont.hpp"

#include <SDL3/SDL.h>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace jddvd::frontend {

// Screen ids, as the game numbers them.
namespace screen {
constexpr int kMain = 0x00, kLevelSelect = 0x01, kStory = 0x02, kBattle = 0x07, kOptions = 0x0D,
              kControls = 0x0F, kKeyBindings = 0x10, kAudioVideo = 0x11, kProfiles = 0x12, kYesNo = 0x1A, kPause = 0x1B, kObjectives = 0x1D,
              kLoadSave = 0x23, kCredits = 0x24, kGraphics = 0x25;
}

class FrontEnd {
public:
    // Dredd1_24_Outline, the font the HUD's messages use too.
    [[nodiscard]] const ui::UiFont& titleFont() const { return titleFont_; }
    struct Hooks {
        std::function<void(const std::string& levelFile)> startLevel; // e.g. "sp_01."
        std::function<void()> resume;                                 // leave the pause menu
        std::function<void()> quitToMenu;                             // end the level
        std::function<void()> quitApp;
        std::function<void(const Profile&)> applyVideo;               // resolution, full screen
        std::function<void(std::uint32_t track, bool loop, float fade)> playMusic; // game/Music track numbers
        std::function<std::uint32_t()> musicTrack;                    // the track playing, 0 for none
        std::function<void(const SDL_FRect& area, float alpha)> drawObjectives; // page 0x1D's list, drawn by the game
    };

    FrontEnd(SDL_Window* window, SDL_Renderer* renderer, const asura::ResourceIndex& index, std::filesystem::path dataRoot,
             std::filesystem::path profileDir, Hooks hooks);
    ~FrontEnd();
    FrontEnd(const FrontEnd&) = delete;
    FrontEnd& operator=(const FrontEnd&) = delete;

    // Title screen, then the profile page (first run) or the main menu.
    void start();
    // In game: the pause menu over the level.
    void openPause();
    // In game: the objectives page (0x1D, the Scores key), which pauses too.
    void openObjectives();
    [[nodiscard]] bool inGame() const { return state_ == State::Game; }
    [[nodiscard]] bool paused() const { return state_ == State::Game && menus_.active(); }
    // True while the front end wants every input event (everything but play).
    [[nodiscard]] bool wantsInput() const { return state_ != State::Game || menus_.active(); }
    [[nodiscard]] bool showsBackdrop() const { return state_ == State::Menus; }
    /// True while a page transition or the loading screen is running; scripted input waits for it.
    [[nodiscard]] bool busy() const { return menus_.transitioning() || state_ == State::Loading; }
    [[nodiscard]] const Profile& profile() const { return profile_; }
    // Alt+Enter: switch between full screen and a window, and remember it.
    void toggleFullscreen();
    // The game ended the level (or failed to load it): back to the menus.
    void returnToMenus();

    void handleEvent(const SDL_Event& e);
    void update(float dt);
    // Draws over whatever is on screen (the backdrop level or the game).
    void render(int width, int height);

private:
    enum class State { Splash, Title, Menus, Loading, Game };
    std::string str(int id, const char* fallback = "") const;
    std::string fmt(int id, const std::string& arg, const char* fallback) const;
    void loadText();
    void loadFonts();
    void build();
    void buildLevelSelect();
    void buildProfiles();
    void buildKeyBindings();
    // "ARE YOU SURE?" with Yes and No; Yes runs `yes`.
    void confirm(std::function<void()> yes);
    void startChapter(int chapter);
    void startArcade(int level);
    void saveProfile();
    void selectProfile(int index);
    void playSound(std::uint32_t id, float volume);
    std::string keyName(std::uint32_t code) const;
    [[nodiscard]] Ui ui() const;
    void nextSplash();
    void renderTitle(const Ui& u) const;
    void renderLoading(const Ui& u) const;
    void renderBrightness(int width, int height) const;
    void drawTabArrows(const Ui& u, float alpha) const;

    SDL_Window* window_;
    SDL_Renderer* renderer_;
    const asura::ResourceIndex& index_;
    std::filesystem::path dataRoot_;
    ProfileStore store_;
    Hooks hooks_;
    ui::TextureCache textures_;
    ui::UiFont itemFont_, titleFont_;
    asura::StringTable text_;
    MenuSystem menus_;
    Profile profile_;
    int profileIndex_ = -1;
    bool firstRun_ = false;
    State state_ = State::Title;
    bool menuMusicAsked_ = false; // track 24 asked for since the front end was entered
    // startup movies (FUN_004905a0): the entry playing, and its movie
    int splash_ = -1;
    std::unique_ptr<Movie> movie_;
    float time_ = 0;
    SDL_FRect area_{};

    // level select
    int gameType_ = 0; // 0 story, 2 arcade (as the game numbers them)
    int chapter_ = 0, arcadeLevel_ = 0;
    int difficulty_ = 1;
    int levelFocus_ = 0; // 0..2 difficulty rows (story), 3 = Back

    // loading screen
    std::string loadingImage_, loadingHeader_, loadingBody_, loadingLevel_;
    float loadingTime_ = 0;

    // key bindings: the slot waiting for a key, or -1
    int rebinding_ = -1;

    // options work copies
    std::vector<std::pair<int, int>> resolutions_;
    std::pair<int, int> desktop_{1280, 720};
    void useDesktopIfUnset(); // a profile with no resolution gets the desktop's, full screen
    void applyVideo();
    std::string newProfileName_, renameText_;
    int videoWidth_ = 800, videoHeight_ = 600; // audio/video page, applied on "Accept changes"
    bool videoFullscreen_ = false;
    std::function<void()> yesAction_;

    std::unique_ptr<AudioMixer> mixer_;
    asura::SoundBank bank_;
    std::map<std::uint32_t, std::shared_ptr<const AudioClip>> clips_;
};

} // namespace jddvd::frontend
