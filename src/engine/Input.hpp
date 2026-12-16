#pragma once
// Action-based input. Raw SDL events are mapped to game actions, and edge
// events (pressed / released) are LATCHED until the fixed-step simulation
// consumes them.
//
// Why: the original game appears to sample input per rendered frame. On a
// modern machine running at hundreds of FPS, the simulation and render rates
// diverge, and a quick tap can be seen by the sound code but never by the
// movement code - one plausible cause of the "jump plays a sound but doesn't
// jump" bug. Here a press is never dropped: if no tick runs during the frame
// it arrives in, the next tick still sees it.

#include <cstddef>
#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <unordered_map>

namespace jddvd {

enum class Action : std::uint8_t {
    MoveForward, MoveBack, MoveLeft, MoveRight,
    Jump, Crouch, Fire, Use, Pause,
    Count
};

const char* toString(Action action);

struct ActionState {
    bool held = false;
    bool pressed = false;   // went down since the previous simulation tick
    bool released = false;  // went up since the previous simulation tick
};

class Input {
public:
    Input();

    void handleEvent(const SDL_Event& event);

    // Called once per simulation tick: returns the latched state and clears
    // the edge flags so each press is delivered exactly once.
    [[nodiscard]] std::array<ActionState, static_cast<std::size_t>(Action::Count)> consumeTick();

    [[nodiscard]] float moveAxisX() const { return axisX_; }
    [[nodiscard]] bool quitRequested() const { return quit_; }

    void bindKey(SDL_Scancode key, Action action) { keyBindings_[key] = action; }
    void bindButton(SDL_GamepadButton button, Action action) { buttonBindings_[button] = action; }

private:
    void setAction(Action action, bool down);

    std::array<ActionState, static_cast<std::size_t>(Action::Count)> state_{};
    std::unordered_map<SDL_Scancode, Action> keyBindings_;
    std::unordered_map<SDL_GamepadButton, Action> buttonBindings_;
    std::unordered_map<std::uint8_t, Action> mouseBindings_;
    float axisX_ = 0.0f;
    bool quit_ = false;
};

} // namespace jddvd
