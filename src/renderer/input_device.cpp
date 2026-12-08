#include "renderer/input_device.h"
#include "hardware/controllers/controllers.h"
#include <xinput.h>

namespace md {

GameInputResult pollGameInput(bool windowActive) {
    GameInputResult r;
    auto down = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    if (down(VK_F12)) r.screenshot = true;
    if (down(VK_F11)) r.fullscreenToggle = true;
    if (down(VK_F5)) r.reset = true;
    if (windowActive) {
        u16 b = 0;
        if (down(VK_UP)) b |= Controllers::Up;
        if (down(VK_DOWN)) b |= Controllers::Down;
        if (down(VK_LEFT)) b |= Controllers::Left;
        if (down(VK_RIGHT)) b |= Controllers::Right;
        if (down('Z')) b |= Controllers::A;
        if (down('X')) b |= Controllers::B;
        if (down('C')) b |= Controllers::C;
        if (down(VK_RETURN)) b |= Controllers::Start;
        r.state.port1 = b;
    }
    XINPUT_STATE xi{};
    if (XInputGetState(0, &xi) == ERROR_SUCCESS) {
        u16 b = r.state.port1;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_UP) b |= Controllers::Up;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) b |= Controllers::Down;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) b |= Controllers::Left;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) b |= Controllers::Right;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_A) b |= Controllers::A;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_B) b |= Controllers::B;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_X) b |= Controllers::C;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_START) b |= Controllers::Start;
        if (xi.Gamepad.wButtons & XINPUT_GAMEPAD_BACK) b |= Controllers::Start;
        // Back+Start opens the in-game Extras panel; do not also send Start to
        // the emulated pad on that frame.
        if ((xi.Gamepad.wButtons & (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)) ==
            (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)) {
            r.settings = true;
            b = 0;
        }
        r.state.port1 = b;
    }
    return r;
}

} // namespace md
