#pragma once
#include "engine/GameData.hpp"
#include "engine/Input.hpp"

#include <SDL3/SDL.h>

#include <optional>

namespace jddvd {

struct EngineConfig {
    int windowWidth = 1280;
    int windowHeight = 720;
    bool vsync = true;
    double tickRate = 60.0; // simulation rate, independent of render rate
};

class Engine {
public:
    Engine(EngineConfig config, std::optional<GameDataLocation> data);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    bool init();
    int run();

private:
    void tick(double dt);
    void render(double alpha);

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
};

} // namespace jddvd
