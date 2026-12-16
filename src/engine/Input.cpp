#include "engine/Input.hpp"

#include "core/Log.hpp"

#include <cstddef>

namespace jddvd {

const char* toString(Action action) {
    switch (action) {
        case Action::MoveForward: return "MoveForward";
        case Action::MoveBack:    return "MoveBack";
        case Action::MoveLeft:    return "MoveLeft";
        case Action::MoveRight:   return "MoveRight";
        case Action::Jump:        return "Jump";
        case Action::Crouch:      return "Crouch";
        case Action::Fire:        return "Fire";
        case Action::Use:         return "Use";
        case Action::Pause:       return "Pause";
        case Action::Count:       break;
    }
    return "?";
}

Input::Input() {
    // Defaults; a user-editable bindings file comes later.
    bindKey(SDL_SCANCODE_W, Action::MoveForward);
    bindKey(SDL_SCANCODE_UP, Action::MoveForward);
    bindKey(SDL_SCANCODE_S, Action::MoveBack);
    bindKey(SDL_SCANCODE_DOWN, Action::MoveBack);
    bindKey(SDL_SCANCODE_A, Action::MoveLeft);
    bindKey(SDL_SCANCODE_LEFT, Action::MoveLeft);
    bindKey(SDL_SCANCODE_D, Action::MoveRight);
    bindKey(SDL_SCANCODE_RIGHT, Action::MoveRight);
    bindKey(SDL_SCANCODE_SPACE, Action::Jump);
    bindKey(SDL_SCANCODE_LCTRL, Action::Crouch);
    bindKey(SDL_SCANCODE_C, Action::Crouch);
    bindKey(SDL_SCANCODE_E, Action::Use);
    bindKey(SDL_SCANCODE_ESCAPE, Action::Pause);

    bindButton(SDL_GAMEPAD_BUTTON_SOUTH, Action::Jump);
    bindButton(SDL_GAMEPAD_BUTTON_EAST, Action::Crouch);
    bindButton(SDL_GAMEPAD_BUTTON_WEST, Action::Use);
    bindButton(SDL_GAMEPAD_BUTTON_START, Action::Pause);
    bindButton(SDL_GAMEPAD_BUTTON_DPAD_LEFT, Action::MoveLeft);
    bindButton(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, Action::MoveRight);

    mouseBindings_[SDL_BUTTON_LEFT] = Action::Fire;
}

void Input::setAction(Action action, bool down) {
    auto& s = state_[static_cast<std::size_t>(action)];
    if (down && !s.held) s.pressed = true;
    if (!down && s.held) s.released = true;
    s.held = down;
}

void Input::handleEvent(const SDL_Event& e) {
    switch (e.type) {
        case SDL_EVENT_QUIT:
            quit_ = true;
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            if (e.key.repeat) break; // OS auto-repeat must never retrigger actions
            if (auto it = keyBindings_.find(e.key.scancode); it != keyBindings_.end())
                setAction(it->second, e.type == SDL_EVENT_KEY_DOWN);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (auto it = mouseBindings_.find(e.button.button); it != mouseBindings_.end())
                setAction(it->second, e.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
            if (SDL_Gamepad* pad = SDL_OpenGamepad(e.gdevice.which))
                log::info("gamepad connected: {}", SDL_GetGamepadName(pad) ? SDL_GetGamepadName(pad) : "?");
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (SDL_Gamepad* pad = SDL_GetGamepadFromID(e.gdevice.which)) SDL_CloseGamepad(pad);
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP: {
            auto button = static_cast<SDL_GamepadButton>(e.gbutton.button);
            if (auto it = buttonBindings_.find(button); it != buttonBindings_.end())
                setAction(it->second, e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
            break;
        }
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX) {
                float v = static_cast<float>(e.gaxis.value) / 32767.0f;
                axisX_ = (v > -0.2f && v < 0.2f) ? 0.0f : v; // deadzone
            }
            break;
        default:
            break;
    }
}

std::array<ActionState, static_cast<std::size_t>(Action::Count)> Input::consumeTick() {
    auto snapshot = state_;
    for (auto& s : state_) s.pressed = s.released = false;
    return snapshot;
}

} // namespace jddvd
