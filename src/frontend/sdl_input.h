#pragma once

#include "machine.h"

#include <SDL3/SDL.h>

#include <array>
#include <memory>

namespace acex1::frontend {

class Keyboard {
public:
    KeyState update(const SDL_KeyboardEvent& event);

private:
    SDL_Scancode activeScan_ = SDL_SCANCODE_UNKNOWN;
    SDL_Keycode activeKey_ = SDLK_UNKNOWN;
    std::uint8_t keypad_ = 0;
};

class Gamepads {
public:
    void refresh();
    void sample(Machine& machine, bool focused) const;

private:
    using Gamepad = std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)>;
    std::array<Gamepad, 2> ports_{{{nullptr, SDL_CloseGamepad}, {nullptr, SDL_CloseGamepad}}};
};

} // namespace acex1::frontend
