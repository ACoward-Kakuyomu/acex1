#include "sdl_input.h"

#include <algorithm>
#include <string_view>

namespace acex1::frontend {
namespace {

KeyState translateKey(SDL_Scancode scan, SDL_Keycode key, SDL_Keymod modifiers)
{
    const bool shift = (modifiers & SDL_KMOD_SHIFT) != 0;
    const bool control = (modifiers & SDL_KMOD_CTRL) != 0;
    using Kind = KeyState::Kind;
    if (scan >= SDL_SCANCODE_F1 && scan <= SDL_SCANCODE_F5) {
        const auto code = static_cast<std::uint8_t>((shift ? 'v' : 'q') + scan - SDL_SCANCODE_F1);
        return {code, shift, control, 0, Kind::Function};
    }
    switch (scan) {
    case SDL_SCANCODE_UP: return {0x1e, shift, control};
    case SDL_SCANCODE_DOWN: return {0x1f, shift, control};
    case SDL_SCANCODE_LEFT: return {0x1d, shift, control};
    case SDL_SCANCODE_RIGHT: return {0x1c, shift, control};
    case SDL_SCANCODE_INSERT: return {0x12, shift, control};
    case SDL_SCANCODE_DELETE: return {0x08, shift, control};
    case SDL_SCANCODE_HOME: return {0x0c, shift, control};
    case SDL_SCANCODE_PAGEUP: return {0x06, shift, control};
    case SDL_SCANCODE_PAGEDOWN: return {0x02, shift, control};
    case SDL_SCANCODE_KP_0: return {'0', shift, control, 0, Kind::Keypad};
    case SDL_SCANCODE_KP_5: return {'5', shift, control, 0, Kind::Keypad};
    case SDL_SCANCODE_KP_DECIMAL:
    case SDL_SCANCODE_KP_PERIOD: return {'.', shift, control, 0, Kind::Keypad};
    case SDL_SCANCODE_KP_DIVIDE: return {'/', shift, control, 0, Kind::Keypad};
    case SDL_SCANCODE_KP_MULTIPLY: return {'*', shift, control, 0, Kind::Keypad};
    case SDL_SCANCODE_KP_MINUS: return {'-', shift, control, 0, Kind::Keypad};
    case SDL_SCANCODE_KP_PLUS: return {'+', shift, control, 0, Kind::Keypad};
    case SDL_SCANCODE_KP_EQUALS: return {'=', shift, control, 0, Kind::Keypad};
    case SDL_SCANCODE_KP_COMMA: return {',', shift, control, 0, Kind::Keypad};
    case SDL_SCANCODE_KP_ENTER: return {'\r', shift, control};
    default: break;
    }
    if (key >= 'a' && key <= 'z') {
        if (control) key = key - 'a' + 1;
        else if (shift) key = key - 'a' + 'A';
    } else if (key >= ' ' && key <= '~') {
        if (shift) {
            constexpr std::string_view plain = "`1234567890-=[]\\;',./";
            constexpr std::string_view shifted = "~!@#$%^&*()_+{}|:\"<>?";
            if (const auto pos = plain.find(static_cast<char>(key)); pos != plain.npos) key = shifted[pos];
        }
    } else if (key != SDLK_ESCAPE && key != SDLK_RETURN && key != SDLK_BACKSPACE && key != SDLK_TAB) {
        key = SDLK_UNKNOWN;
    }
    return {static_cast<std::uint8_t>(key), shift, control};
}

std::uint8_t joystickMask(SDL_Gamepad* pad)
{
    constexpr int threshold = 16000;
    const auto x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
    const auto y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
    return ((y <= -threshold || SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP)) ? 0x01 : 0) |
           ((y >=  threshold || SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) ? 0x02 : 0) |
           ((x <= -threshold || SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) ? 0x04 : 0) |
           ((x >=  threshold || SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) ? 0x08 : 0) |
           (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH) ? 0x20 : 0) |
           (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST) ? 0x40 : 0);
}

} // namespace

KeyState Keyboard::update(const SDL_KeyboardEvent& event)
{
    std::uint8_t keypadBit = 0;
    if (event.scancode >= SDL_SCANCODE_KP_1 && event.scancode <= SDL_SCANCODE_KP_9) {
        keypadBit = KeyState::keypadBit(static_cast<char>('1' + event.scancode - SDL_SCANCODE_KP_1));
    }
    if (keypadBit) {
        keypad_ = event.down ? keypad_ | keypadBit : keypad_ & ~keypadBit;
    } else if (event.down && translateKey(event.scancode, event.key, event.mod).code) {
        activeScan_ = event.scancode;
        activeKey_ = event.key;
    } else if (!event.down && event.scancode == activeScan_) {
        activeScan_ = SDL_SCANCODE_UNKNOWN;
        activeKey_ = SDLK_UNKNOWN;
    }
    auto key = translateKey(activeScan_, activeKey_, event.mod);
    key.keypad = keypad_;
    return key;
}

void Gamepads::refresh()
{
    for (auto& port : ports_) {
        if (port && !SDL_GamepadConnected(port.get())) port.reset();
    }
    auto next = std::find(ports_.begin(), ports_.end(), nullptr);
    if (next == ports_.end()) return;
    int count = 0;
    const std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> devices(SDL_GetGamepads(&count), SDL_free);
    for (int i = 0; devices && i < count && next != ports_.end(); ++i) {
        const auto id = devices.get()[i];
        if (std::ranges::any_of(ports_, [id](const auto& pad) { return pad && SDL_GetGamepadID(pad.get()) == id; })) {
            continue;
        }
        if (auto* pad = SDL_OpenGamepad(id)) {
            next->reset(pad);
            next = std::find(next + 1, ports_.end(), nullptr);
        }
    }
}

void Gamepads::sample(Machine& machine, bool focused) const
{
    for (unsigned port = 0; port < ports_.size(); ++port) {
        const auto& pad = ports_[port];
        machine.setJoystick(port, focused && pad ? joystickMask(pad.get()) : 0);
    }
}

} // namespace acex1::frontend
