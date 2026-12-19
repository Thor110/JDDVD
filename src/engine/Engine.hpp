#pragma once
#include "engine/AssetBrowser.hpp"
#include "engine/GameData.hpp"
#include "engine/Input.hpp"
#include "formats/image/Image.hpp"
#include "frontend/FrontEnd.hpp"

#include <SDL3/SDL.h>

#include <memory>
#include <optional>
#include <string>

namespace jddvd {

struct EngineConfig {
    int windowWidth = 1280;
    int windowHeight = 720;
    bool vsync = true;
    double tickRate = 60.0; // simulation rate, independent of render rate
    std::string screenshot; // when set: save the 10th frame to this .bmp, then quit
    std::string startSelect; // browser: select the first resource whose name contains this
    std::string startKeys;  // browser keys to press at start, e.g. "4g" (letters, digits, + and -);
                            // front end: a script (u d l r = arrows, e Enter, x Escape, b Backspace,
                            // anything else typed), one key every 0.9 s
    std::string profileDir; // front end: where profiles live (default: the user's settings folder)
};

class Engine {
public:
    Engine(EngineConfig config, std::optional<GameDataLocation> data);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    bool init();
    // Show a decoded image instead of the test scene (texture viewer mode).
    void setViewImage(image::Image img, std::string label);
    // Browse every texture and sound in the game data (needs data_).
    void enableAssetBrowser(AssetBrowser::Mode startMode = AssetBrowser::Mode::Textures) {
        browserRequested_ = true;
        browserStartMode_ = startMode;
    }
    int run();

private:
    void tick(double dt);
    void render(double alpha);
    void renderViewer();

    EngineConfig config_;
    std::optional<GameDataLocation> data_;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    Input input_;

    // Placeholder test scene (generic box on a floor) used to validate the
    // input + fixed-timestep loop until real level loading exists.
    struct Body { float x = 0, y = 0, vx = 0, vy = 0; bool grounded = true; };
    Body body_, prevBody_;
    unsigned jumps_ = 0;
    double fps_ = 0.0;

    std::optional<image::Image> viewImage_;
    std::string viewLabel_;
    SDL_Texture* viewTexture_ = nullptr;

    bool browserRequested_ = false;
    AssetBrowser::Mode browserStartMode_ = AssetBrowser::Mode::Textures;
    int framesRendered_ = 0;
    void present();
    asura::ResourceIndex index_;
    std::unique_ptr<AssetBrowser> browser_;
    // The game: front end over the level view (the browser in game view).
    std::unique_ptr<frontend::FrontEnd> frontend_;
    void initFrontEnd();
    void applyVideo(const frontend::Profile& p);
    // Full screen as the profile asks and actually covering the display:
    // Windows can place a window that is not in front elsewhere while SDL
    // still calls it full screen (the user's screenshot: shifted, under the
    // taskbar).
    [[nodiscard]] bool fullscreenInPlace() const;
    void setWindowIcon();
    void frontEndFrame(double frameTime);
    // The profile's pause key (Esc by default).
    [[nodiscard]] SDL_Scancode pauseKey() const;
    [[nodiscard]] SDL_Scancode scoresKey() const;
    std::string script_;      // config_.startKeys for the front end
    double scriptTimer_ = 0;
    bool screenshotReady_ = true;
};

} // namespace jddvd
