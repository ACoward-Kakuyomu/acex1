#include "sdl_input.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {

using namespace acex1;
using namespace acex1::frontend;

void expect(bool success, const char* description)
{
    if (!success) throw std::runtime_error(description);
}

KeyState key(Keyboard& keyboard, SDL_Scancode scan, bool down = true,
             SDL_Keymod mod = SDL_KMOD_NONE, SDL_Keycode code = SDLK_UNKNOWN)
{
    SDL_KeyboardEvent event{};
    event.scancode = scan;
    event.key = code;
    event.mod = mod;
    event.down = down;
    return keyboard.update(event);
}

void checkKeyboard()
{
    Keyboard keyboard;
    const struct { SDL_Scancode scan; unsigned code; } cursor[]{
        {SDL_SCANCODE_UP, 0x1e}, {SDL_SCANCODE_DOWN, 0x1f},
        {SDL_SCANCODE_LEFT, 0x1d}, {SDL_SCANCODE_RIGHT, 0x1c},
    };
    for (const auto& [scan, code] : cursor) {
        const auto pressed = key(keyboard, scan);
        expect(pressed.code == code && pressed.keypad == 0, "Cursor key must use its X1 code");
        expect(key(keyboard, scan, false).code == 0, "Cursor release");
    }
    const auto f1 = key(keyboard, SDL_SCANCODE_F1);
    expect(f1.code == 'q' && f1.kind == KeyState::Kind::Function, "X1 F1");
    const auto shiftedF5 = key(keyboard, SDL_SCANCODE_F5, true, SDL_KMOD_SHIFT);
    expect(shiftedF5.code == 'z' && shiftedF5.kind == KeyState::Kind::Function && shiftedF5.shift, "X1 Shift+F5");
    expect(key(keyboard, SDL_SCANCODE_F5, false).code == 0, "Function key release");
    expect(key(keyboard, SDL_SCANCODE_8, true, SDL_KMOD_NONE, SDLK_8).keypad == 0, "Top-row digit");
    key(keyboard, SDL_SCANCODE_8, false);
    expect(key(keyboard, SDL_SCANCODE_KP_8).keypad == 0x10, "Keypad 8");
    expect(key(keyboard, SDL_SCANCODE_KP_6).keypad == 0x12, "Keypad digits held together");
    const auto space = key(keyboard, SDL_SCANCODE_SPACE, true, SDL_KMOD_NONE, SDLK_SPACE);
    expect(space.code == ' ' && space.keypad == 0x12, "Space with keypad digits");
    expect(key(keyboard, SDL_SCANCODE_KP_8, false).keypad == 0x02, "Independent keypad release");
    expect(key(keyboard, SDL_SCANCODE_KP_5).code == '5', "Keypad 5");
    const auto plus = key(keyboard, SDL_SCANCODE_KP_PLUS);
    expect(plus.code == '+' && plus.kind == KeyState::Kind::Keypad, "Keypad plus");
}

IplRom joystickProbe()
{
    constexpr std::uint8_t code[]{
        0x01, 0x00, 0x1c, 0x3e, 7, 0xed, 0x79, // Select PSG register 7.
        0x06, 0x1b, 0xaf, 0xed, 0x79,            // Configure both ports as inputs.
        0x06, 0x1c, 0x3e, 14, 0xed, 0x79,         // Select joystick 1.
        0x06, 0x1b, 0xed, 0x78, 0x32, 0x00, 0x90,
        0x06, 0x1c, 0x3e, 15, 0xed, 0x79,         // Select joystick 2.
        0x06, 0x1b, 0xed, 0x78, 0x32, 0x01, 0x90,
        0xc3, 12, 0,                              // Poll again.
    };
    IplRom rom{};
    std::ranges::copy(code, rom.begin());
    return rom;
}

void checkGamepads()
{
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT, "0x1209/0xac01");
    expect(SDL_Init(SDL_INIT_GAMEPAD), "SDL gamepad initialization");
    struct Session { ~Session() { SDL_Quit(); } } session;
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.vendor_id = 0x1209;
    desc.product_id = 0xac01;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;

    Gamepads gamepads;
    Machine machine(joystickProbe());
    const auto sample = [&](bool focused, std::uint8_t first, std::uint8_t second) {
        SDL_UpdateJoysticks();
        gamepads.sample(machine, focused);
        machine.runUntil(machine.now() + 1000);
        expect(machine.peek(0x9000) == first && machine.peek(0x9001) == second, "X1 joystick port readings");
    };
    const auto attach = [&] {
        const auto id = SDL_AttachVirtualJoystick(&desc);
        expect(id != 0 && SDL_IsGamepad(id), "Attach a virtual SDL gamepad");
        gamepads.refresh();
        return id;
    };

    sample(true, 0xff, 0xff);
    const auto one = attach();
    const auto two = attach();
    const std::unique_ptr<SDL_Joystick, decltype(&SDL_CloseJoystick)> first(SDL_OpenJoystick(one), SDL_CloseJoystick);
    const std::unique_ptr<SDL_Joystick, decltype(&SDL_CloseJoystick)> second(SDL_OpenJoystick(two), SDL_CloseJoystick);
    expect(first && second, "Open both virtual joystick handles");
    expect(SDL_SetJoystickVirtualButton(first.get(), SDL_GAMEPAD_BUTTON_DPAD_UP, true) &&
           SDL_SetJoystickVirtualButton(first.get(), SDL_GAMEPAD_BUTTON_SOUTH, true) &&
           SDL_SetJoystickVirtualAxis(first.get(), SDL_GAMEPAD_AXIS_LEFTX, -20000), "Set first gamepad inputs");
    expect(SDL_SetJoystickVirtualAxis(second.get(), SDL_GAMEPAD_AXIS_LEFTX, 20000) &&
           SDL_SetJoystickVirtualAxis(second.get(), SDL_GAMEPAD_AXIS_LEFTY, 20000) &&
           SDL_SetJoystickVirtualButton(second.get(), SDL_GAMEPAD_BUTTON_EAST, true), "Set second gamepad inputs");
    sample(true, 0xda, 0xb5); // Up + left + button 1; down + right + button 2.
    sample(false, 0xff, 0xff);
    sample(true, 0xda, 0xb5);
    expect(SDL_SetJoystickVirtualAxis(first.get(), SDL_GAMEPAD_AXIS_LEFTX, 9000) &&
           SDL_SetJoystickVirtualButton(first.get(), SDL_GAMEPAD_BUTTON_DPAD_UP, false) &&
           SDL_SetJoystickVirtualButton(first.get(), SDL_GAMEPAD_BUTTON_SOUTH, false), "Release first gamepad inputs");
    sample(true, 0xff, 0xb5);
    expect(SDL_DetachVirtualJoystick(one), "Unplug first gamepad");
    gamepads.refresh();
    sample(true, 0xff, 0xb5); // The second gamepad stays on port 2.
    const auto replacement = attach();
    const std::unique_ptr<SDL_Joystick, decltype(&SDL_CloseJoystick)> spare(SDL_OpenJoystick(replacement), SDL_CloseJoystick);
    expect(spare && SDL_SetJoystickVirtualButton(spare.get(), SDL_GAMEPAD_BUTTON_DPAD_RIGHT, true),
           "Use a replacement gamepad");
    sample(true, 0xf7, 0xb5);
    expect(SDL_DetachVirtualJoystick(two) && SDL_DetachVirtualJoystick(replacement), "Unplug remaining gamepads");
    gamepads.refresh();
    sample(true, 0xff, 0xff);
}

} // namespace

int main()
try {
    checkKeyboard();
    checkGamepads();
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
