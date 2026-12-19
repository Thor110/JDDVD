#include "engine/Engine.hpp"

#include "core/Log.hpp"
#include "core/FileSystem.hpp"
#include "formats/image/Ico.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>
#include <format>
#include <string>
#include <thread>
#include <utility>

namespace jddvd {
namespace {
constexpr float kLogicalW = 640.0f, kLogicalH = 360.0f;
constexpr float kFloorY = 300.0f, kBoxSize = 24.0f;
constexpr float kGravity = 1400.0f, kJumpSpeed = 520.0f, kMoveSpeed = 220.0f;
} // namespace

Engine::Engine(EngineConfig config, std::optional<GameDataLocation> data)
    : config_(config), data_(std::move(data)) {
    body_.x = kLogicalW / 2 - kBoxSize / 2;
    body_.y = kFloorY - kBoxSize;
    prevBody_ = body_;
}

Engine::~Engine() {
    browser_.reset();
    if (viewTexture_) SDL_DestroyTexture(viewTexture_);
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    SDL_Quit();
}

bool Engine::init() {
    SDL_SetAppMetadata("JDDVD", "0.1.0", "org.jddvd.engine");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
        log::error("SDL_Init failed: {}", SDL_GetError());
        return false;
    }
    if (!SDL_CreateWindowAndRenderer("JDDVD - engine skeleton", config_.windowWidth, config_.windowHeight,
                                     SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN, &window_, &renderer_)) {
        log::error("window creation failed: {}", SDL_GetError());
        return false;
    }
    // Centred from the start, so the window loading shows in is never off
    // to one side before the profile's video settings apply.
    SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_SetRenderVSync(renderer_, config_.vsync ? 1 : 0);
    SDL_SetRenderLogicalPresentation(renderer_, static_cast<int>(kLogicalW), static_cast<int>(kLogicalH),
                                     SDL_LOGICAL_PRESENTATION_LETTERBOX);
    log::info("renderer: {}", SDL_GetRendererName(renderer_));
#ifdef NDEBUG
    log::info("build: optimised, {} threads", std::thread::hardware_concurrency());
#else
    log::info("build: debug (unoptimised: the level view draws far slower; build the release preset to play), {} threads",
              std::thread::hardware_concurrency());
#endif
    if (viewImage_) {
        viewTexture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                         static_cast<int>(viewImage_->width), static_cast<int>(viewImage_->height));
        if (!viewTexture_ || !SDL_UpdateTexture(viewTexture_, nullptr, viewImage_->rgba.data(),
                                                static_cast<int>(viewImage_->width * 4))) {
            log::error("texture upload failed: {}", SDL_GetError());
            return false;
        }
        SDL_SetTextureBlendMode(viewTexture_, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(viewTexture_, SDL_SCALEMODE_NEAREST);
    }
    setWindowIcon();
    // Hidden until the profile's video settings are in place (the front
    // end applies them as it starts): a window shown while loading and
    // made full screen later could be left off centre if the player clicked
    // away meanwhile.
    if (!browserRequested_ && !viewImage_ && data_) initFrontEnd();
    SDL_ShowWindow(window_);
    if (frontend_ && frontend_->profile().fullscreen) {
        SDL_SyncWindow(window_);
        if (!fullscreenInPlace()) {
            log::info("video: full screen not in place after showing the window: asking again");
            applyVideo(frontend_->profile());
        }
    }
    if (browserRequested_) {
        if (!data_) {
            log::error("--browse needs game data (use --data or --install)");
            return false;
        }
        const Uint64 t0 = SDL_GetTicks();
        index_.build(data_->root);
        log::info("indexed {} resources from {} containers in {} ms ({} duplicates, {} errors)",
                  index_.entries().size(), index_.containersScanned(), SDL_GetTicks() - t0, index_.duplicates(),
                  index_.errors().size());
        for (const auto& e : index_.errors()) log::warn("{}", e);
        browser_ = std::make_unique<AssetBrowser>(renderer_, index_);
        browser_->addLooseFiles(data_->root);
        if (browserStartMode_ != AssetBrowser::Mode::Textures) browser_->setMode(browserStartMode_);
        if (!config_.startSelect.empty()) {
            if (browser_->selectByName(config_.startSelect)) log::info("--select '{}': {}", config_.startSelect, browser_->currentLabel());
            else log::warn("--select '{}': nothing in this tab has that in its name", config_.startSelect);
        }
        for (char ch : config_.startKeys) {
            // SDL3 keycodes for letters, digits, '+', '-' and '=' are their lower-case ASCII codes.
            const char lower = (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
            browser_->handleKey(lower == '+' ? SDLK_EQUALS : static_cast<SDL_Keycode>(static_cast<unsigned char>(lower)));
        }
    }
    return true;
}

void Engine::initFrontEnd() {
    const Uint64 t0 = SDL_GetTicks();
    index_.build(data_->root);
    log::info("indexed {} resources from {} containers in {} ms", index_.entries().size(), index_.containersScanned(), SDL_GetTicks() - t0);
    browser_ = std::make_unique<AssetBrowser>(renderer_, index_);
    browser_->addLooseFiles(data_->root); // the music and speech .bik files sit outside the containers
    browser_->setGameView(true);
    if (!browser_->showLevel("sp_menu.")) log::warn("front end: no menu level (envs/sp_menu.pc) for the background");

    std::filesystem::path profiles = config_.profileDir;
    if (profiles.empty()) {
        if (char* pref = SDL_GetPrefPath("jddvd", "JDDVD")) {
            profiles = std::filesystem::path(pref) / "profiles";
            SDL_free(pref);
        } else {
            profiles = "profiles";
        }
    }
    frontend::FrontEnd::Hooks hooks;
    hooks.startLevel = [this](const std::string& level) {
        if (!browser_->playLevel(level)) {
            log::warn("level {} not found or has no collision", level);
            frontend_->returnToMenus();
            browser_->showLevel("sp_menu.");
        }
    };
    hooks.resume = [] {};
    hooks.quitToMenu = [this] { browser_->showLevel("sp_menu."); };
    hooks.quitApp = [] {
        SDL_Event quit{};
        quit.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&quit);
    };
    hooks.applyVideo = [this](const frontend::Profile& p) { applyVideo(p); };
    hooks.playMusic = [this](std::uint32_t track, bool loop, float fade) { browser_->music(track, loop, fade); };
    hooks.musicTrack = [this] { return browser_->musicTrack(); };
    hooks.drawObjectives = [this](const SDL_FRect& area, float) { browser_->drawObjectivesList(area); };
    frontend_ = std::make_unique<frontend::FrontEnd>(window_, renderer_, index_, data_->root, profiles, std::move(hooks));
    browser_->setControls(&frontend_->profile());
    browser_->setHudFont(&frontend_->titleFont());
    log::info("profiles: {}", profiles.string());
    SDL_SetRenderLogicalPresentation(renderer_, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    SDL_SetWindowTitle(window_, "Judge Dredd: Dredd vs Death (JDDVD)");
    script_ = config_.startKeys;
    screenshotReady_ = script_.empty();
    frontend_->start();
}

void Engine::applyVideo(const frontend::Profile& p) {
    if (!config_.screenshot.empty()) return; // keep test runs at their size
    if (p.fullscreen) {
        // The desktop's own size runs borderless on the desktop (no mode
        // switch); any other size asks the display for the closest mode.
        const SDL_DisplayID display = SDL_GetDisplayForWindow(window_);
        const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(display);
        SDL_DisplayMode mode{};
        if (desktop && desktop->w == p.screenWidth && desktop->h == p.screenHeight)
            SDL_SetWindowFullscreenMode(window_, nullptr);
        else if (SDL_GetClosestFullscreenDisplayMode(display, p.screenWidth, p.screenHeight, 0.0f, false, &mode))
            SDL_SetWindowFullscreenMode(window_, &mode);
        else
            SDL_SetWindowFullscreenMode(window_, nullptr); // no such mode: borderless at the desktop size
        SDL_SetWindowFullscreen(window_, true);
        // Windows can turn a full-screen request down, or place the window
        // elsewhere, while it is not in front (the player clicked away
        // during loading): then once more, out of full screen and back in;
        // and again whenever the window comes back to the front.
        SDL_SyncWindow(window_);
        if (!fullscreenInPlace() && (SDL_GetWindowFlags(window_) & SDL_WINDOW_HIDDEN) == 0) {
            SDL_SetWindowFullscreen(window_, false);
            SDL_SyncWindow(window_);
            SDL_SetWindowFullscreen(window_, true);
            SDL_SyncWindow(window_);
        }
        int x = 0, y = 0, w = 0, h = 0;
        SDL_GetWindowPosition(window_, &x, &y);
        SDL_GetWindowSize(window_, &w, &h);
        log::info("video: full screen {}x{} asked; window {} at ({}, {}) {}x{}{}", p.screenWidth, p.screenHeight,
                  (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) ? "full screen" : "a window", x, y, w, h,
                  fullscreenInPlace() ? "" : " (not covering the display: asked again when it comes to the front)");
    } else {
        SDL_SetWindowFullscreen(window_, false);
        SDL_SetWindowSize(window_, p.screenWidth, p.screenHeight);
        SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
}

bool Engine::fullscreenInPlace() const {
    if (!(SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN)) return false;
    SDL_Rect bounds{};
    if (!SDL_GetDisplayBounds(SDL_GetDisplayForWindow(window_), &bounds)) return true; // cannot tell: trust the flag
    int x = 0, y = 0, w = 0, h = 0;
    SDL_GetWindowPosition(window_, &x, &y);
    SDL_GetWindowSize(window_, &w, &h);
    return x == bounds.x && y == bounds.y && w >= bounds.w && h >= bounds.h;
}

// The window's icon: the icon file a store install keeps beside the game
// (GOG: goggame-<id>.ico), read from the player's own files. Ours: the
// original's own icon sits in its executable, which the engine never reads.
void Engine::setWindowIcon() {
    if (!data_) return;
    std::error_code ec;
    std::filesystem::path best;
    for (const auto& entry : std::filesystem::directory_iterator(data_->root, ec)) {
        if (!entry.is_regular_file(ec) || fs::toLower(entry.path().extension().string()) != ".ico") continue;
        if (best.empty() || fs::toLower(entry.path().filename().string()).starts_with("goggame")) best = entry.path();
    }
    if (best.empty()) {
        log::info("icon: no .ico beside the game data; default icon");
        return;
    }
    std::ifstream in(best, std::ios::binary);
    const std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto img = image::decodeIco(std::as_bytes(std::span(bytes)));
    if (!img) {
        log::info("icon: {} did not decode", best.filename().string());
        return;
    }
    SDL_Surface* s = SDL_CreateSurfaceFrom(static_cast<int>(img->width), static_cast<int>(img->height), SDL_PIXELFORMAT_RGBA32,
                                           const_cast<std::uint8_t*>(img->rgba.data()), static_cast<int>(img->width * 4));
    if (!s) return;
    SDL_SetWindowIcon(window_, s);
    SDL_DestroySurface(s);
    log::info("icon: {} ({}x{})", best.filename().string(), img->width, img->height);
}

SDL_Scancode Engine::scoresKey() const {
    const auto code = frontend_->profile().bindings[static_cast<std::size_t>(frontend::Bind::Scores)];
    return code > 0 && code < SDL_SCANCODE_COUNT ? static_cast<SDL_Scancode>(code) : SDL_SCANCODE_TAB;
}

SDL_Scancode Engine::pauseKey() const {
    const auto code = frontend_->profile().bindings[static_cast<std::size_t>(frontend::Bind::Pause)];
    return code > 0 && code < SDL_SCANCODE_COUNT ? static_cast<SDL_Scancode>(code) : SDL_SCANCODE_ESCAPE;
}

void Engine::frontEndFrame(double frameTime) {
    // The mouse belongs to the game while playing, to the menus otherwise.
    const bool capture = frontend_->inGame() && !frontend_->paused() && config_.screenshot.empty();
    // An in-game menu pauses play and its sounds (0x486240).
    if (browser_) browser_->setPaused(frontend_->paused());
    if (capture != SDL_GetWindowRelativeMouseMode(window_)) SDL_SetWindowRelativeMouseMode(window_, capture);
    // scripted keys (tests and bug reports)
    if (!script_.empty()) {
        // wait until the front end is idle, so no key lands mid-transition
        scriptTimer_ = frontend_->busy() ? 0.0 : scriptTimer_ + frameTime;
        if (scriptTimer_ >= 0.35) {
            scriptTimer_ = 0;
            const char ch = script_.front();
            script_.erase(script_.begin());
            SDL_Event e{};
            e.type = SDL_EVENT_KEY_DOWN;
            e.key.down = true;
            switch (ch) {
            case 'u': e.key.key = SDLK_UP; e.key.scancode = SDL_SCANCODE_UP; break;
            case 'd': e.key.key = SDLK_DOWN; e.key.scancode = SDL_SCANCODE_DOWN; break;
            case 'l': e.key.key = SDLK_LEFT; e.key.scancode = SDL_SCANCODE_LEFT; break;
            case 'r': e.key.key = SDLK_RIGHT; e.key.scancode = SDL_SCANCODE_RIGHT; break;
            case 'e': e.key.key = SDLK_RETURN; e.key.scancode = SDL_SCANCODE_RETURN; break;
            case 'x': e.key.key = SDLK_ESCAPE; e.key.scancode = SDL_SCANCODE_ESCAPE; break;
            case 'b': e.key.key = SDLK_BACKSPACE; e.key.scancode = SDL_SCANCODE_BACKSPACE; break;
            default:
                e.type = SDL_EVENT_TEXT_INPUT;
                e.text.text = SDL_strdup(std::string(1, ch).c_str()); // owned by the event queue copy below
                break;
            }
            if (e.type == SDL_EVENT_TEXT_INPUT && frontend_->wantsInput()) {
                // a real key press comes with its text: send the press too (key rebinding listens for it)
                const char lower = static_cast<char>(SDL_tolower(ch));
                if (lower >= 'a' && lower <= 'z') {
                    SDL_Event k{};
                    k.type = SDL_EVENT_KEY_DOWN;
                    k.key.down = true;
                    k.key.scancode = static_cast<SDL_Scancode>(SDL_SCANCODE_A + (lower - 'a'));
                    k.key.key = static_cast<SDL_Keycode>(lower);
                    frontend_->handleEvent(k);
                }
            }
            if (frontend_->wantsInput()) frontend_->handleEvent(e);
            else if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == pauseKey()) frontend_->openPause();
            else if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.scancode == scoresKey()) frontend_->openObjectives();
            if (e.type == SDL_EVENT_TEXT_INPUT) SDL_free(const_cast<char*>(e.text.text));
        }
    } else if (!screenshotReady_) {
        scriptTimer_ += frameTime;
        if (scriptTimer_ >= 1.6) screenshotReady_ = true;
    }
    frontend_->update(static_cast<float>(frameTime));
}

void Engine::setViewImage(image::Image img, std::string label) {
    viewImage_ = std::move(img);
    viewLabel_ = std::move(label);
}

int Engine::run() {
    const double dt = 1.0 / config_.tickRate;
    const double freq = static_cast<double>(SDL_GetPerformanceFrequency());
    Uint64 last = SDL_GetPerformanceCounter();
    double accumulator = 0.0, fpsTimer = 0.0;
    int frames = 0;

    while (!input_.quitRequested()) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            // Alt+Enter: full screen or a window, in every mode
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && (e.key.key == SDLK_RETURN || e.key.key == SDLK_KP_ENTER) &&
                (e.key.mod & SDL_KMOD_ALT)) {
                if (frontend_) frontend_->toggleFullscreen();
                else SDL_SetWindowFullscreen(window_, (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) == 0);
                continue;
            }
            // Back in front (or restored) while the profile wants full
            // screen but the window is not: ask again, so a click away
            // during start-up does not leave a window stuck off centre.
            if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED || e.type == SDL_EVENT_WINDOW_RESTORED || e.type == SDL_EVENT_WINDOW_SHOWN) {
                if (frontend_ && frontend_->profile().fullscreen && !fullscreenInPlace()) {
                    log::info("video: window back in front but not full screen over the display: asking again");
                    applyVideo(frontend_->profile());
                }
            }
            if (e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN) log::info("video: window entered full screen");
            if (e.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) log::info("video: window left full screen");
            if (frontend_) {
                if (frontend_->wantsInput()) frontend_->handleEvent(e);
                else if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == pauseKey()) frontend_->openPause();
                else if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.scancode == scoresKey()) frontend_->openObjectives();
                else browser_->handleGameEvent(e);
            } else if (browser_ && e.type == SDL_EVENT_KEY_DOWN) {
                browser_->handleKey(e.key.key, e.key.repeat);
            }
            input_.handleEvent(e);
        }

        const Uint64 now = SDL_GetPerformanceCounter();
        double frameTime = static_cast<double>(now - last) / freq;
        last = now;
        frameTime = std::min(frameTime, 0.25); // avoid a spiral of death after a stall
        accumulator += frameTime;
        if (frontend_) frontEndFrame(frameTime);

        while (accumulator >= dt) {
            prevBody_ = body_;
            tick(dt);
            accumulator -= dt;
        }

        fpsTimer += frameTime;
        ++frames;
        if (fpsTimer >= 0.5) {
            fps_ = frames / fpsTimer;
            fpsTimer = 0.0;
            frames = 0;
        }
        render(accumulator / dt);
    }
    return 0;
}

void Engine::tick(double dtD) {
    const float dt = static_cast<float>(dtD);
    const auto actions = input_.consumeTick();
    if (((browser_ && !frontend_) || viewTexture_) && actions[static_cast<std::size_t>(Action::Pause)].pressed) {
        SDL_Event quit{};
        quit.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&quit);
    }
    auto act = [&](Action a) -> const ActionState& { return actions[static_cast<std::size_t>(a)]; };

    float move = input_.moveAxisX();
    if (act(Action::MoveLeft).held) move -= 1.0f;
    if (act(Action::MoveRight).held) move += 1.0f;
    body_.vx = std::clamp(move, -1.0f, 1.0f) * kMoveSpeed;

    if (act(Action::Jump).pressed && body_.grounded) {
        body_.vy = -kJumpSpeed;
        body_.grounded = false;
        ++jumps_;
    }

    body_.vy += kGravity * dt;
    body_.x = std::clamp(body_.x + body_.vx * dt, 0.0f, kLogicalW - kBoxSize);
    body_.y += body_.vy * dt;
    if (body_.y >= kFloorY - kBoxSize) {
        body_.y = kFloorY - kBoxSize;
        body_.vy = 0;
        body_.grounded = true;
    }
}

void Engine::renderViewer() {
    SDL_SetRenderDrawColor(renderer_, 40, 40, 46, 255);
    SDL_RenderClear(renderer_);
    // Checkerboard so transparent texels are visible.
    for (int y = 0; y < static_cast<int>(kLogicalH); y += 16)
        for (int x = 0; x < static_cast<int>(kLogicalW); x += 16) {
            const Uint8 v = ((x / 16 + y / 16) % 2) ? 70 : 55;
            SDL_SetRenderDrawColor(renderer_, v, v, v, 255);
            SDL_FRect cell{static_cast<float>(x), static_cast<float>(y), 16, 16};
            SDL_RenderFillRect(renderer_, &cell);
        }
    const float w = static_cast<float>(viewImage_->width), h = static_cast<float>(viewImage_->height);
    const float areaH = kLogicalH - 48;
    const float scale = std::min({kLogicalW / w, areaH / h, 8.0f});
    SDL_FRect dst{(kLogicalW - w * scale) / 2, 40 + (areaH - h * scale) / 2, w * scale, h * scale};
    SDL_RenderTexture(renderer_, viewTexture_, nullptr, &dst);

    SDL_SetRenderDrawColor(renderer_, 230, 230, 230, 255);
    SDL_RenderDebugText(renderer_, 8, 8, viewLabel_.c_str());
    SDL_RenderDebugText(renderer_, 8, 20, std::format("{}x{} {} ({} mips)  scale {:.2f}", viewImage_->width,
                                                      viewImage_->height, viewImage_->sourceFormat,
                                                      viewImage_->mipLevels, scale).c_str());
    present();
}

void Engine::present() {
    if (!config_.screenshot.empty() && ++framesRendered_ >= 10 && screenshotReady_ && framesRendered_ < 1000000) {
        framesRendered_ = 1000000;
        if (SDL_Surface* shot = SDL_RenderReadPixels(renderer_, nullptr)) {
            if (SDL_SaveBMP(shot, config_.screenshot.c_str())) log::info("saved screenshot {}", config_.screenshot);
            else log::error("screenshot failed: {}", SDL_GetError());
            SDL_DestroySurface(shot);
        }
        SDL_Event quit{};
        quit.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&quit);
    }
    SDL_RenderPresent(renderer_);
}

void Engine::render(double alpha) {
    if (frontend_) {
        int w = 0, h = 0;
        SDL_GetCurrentRenderOutputSize(renderer_, &w, &h);
        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
        SDL_RenderClear(renderer_);
        if (frontend_->showsBackdrop() || frontend_->inGame()) browser_->render(static_cast<float>(w), static_cast<float>(h));
        else browser_->updateMusic(); // render() feeds it otherwise
        frontend_->render(w, h);
        present();
        return;
    }
    if (browser_) {
        browser_->render(kLogicalW, kLogicalH);
        present();
        return;
    }
    if (viewTexture_) {
        renderViewer();
        return;
    }
    const float a = static_cast<float>(alpha);
    const float x = prevBody_.x + (body_.x - prevBody_.x) * a;
    const float y = prevBody_.y + (body_.y - prevBody_.y) * a;

    SDL_SetRenderDrawColor(renderer_, 20, 22, 28, 255);
    SDL_RenderClear(renderer_);

    SDL_SetRenderDrawColor(renderer_, 70, 74, 84, 255);
    SDL_FRect floor{0, kFloorY, kLogicalW, kLogicalH - kFloorY};
    SDL_RenderFillRect(renderer_, &floor);

    SDL_SetRenderDrawColor(renderer_, 90, 170, 230, 255);
    SDL_FRect box{x, y, kBoxSize, kBoxSize};
    SDL_RenderFillRect(renderer_, &box);

    SDL_SetRenderDrawColor(renderer_, 230, 230, 230, 255);
    const std::string dataLine = data_
        ? std::format("data: {} ({} levels)", data_->root.string(), data_->levelFiles)
        : std::string("data: NOT FOUND - pass --data <dir>");
    SDL_RenderDebugText(renderer_, 8, 8, dataLine.c_str());
    SDL_RenderDebugText(renderer_, 8, 20, std::format("render {:.0f} fps / sim {:.0f} Hz", fps_, config_.tickRate).c_str());
    SDL_RenderDebugText(renderer_, 8, 32, std::format("A/D move, SPACE jump - jumps: {}", jumps_).c_str());

    present();
}

} // namespace jddvd
