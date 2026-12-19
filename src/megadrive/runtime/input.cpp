#include "megadrive/runtime/input.h"
#include "common/sony_pad.h"
#include <windows.h>

namespace RetroRecomp {

// XInput wButtons values (xinput.h), spelled out so retrocore does not
// need the XInput header.
namespace {
constexpr u16 kXiDpadUp = 0x0001;
constexpr u16 kXiDpadDown = 0x0002;
constexpr u16 kXiDpadLeft = 0x0004;
constexpr u16 kXiDpadRight = 0x0008;
constexpr u16 kXiStart = 0x0010;
constexpr u16 kXiBack = 0x0020;
constexpr u16 kXiLeftShoulder = 0x0100;
constexpr u16 kXiRightShoulder = 0x0200;
constexpr u16 kXiA = 0x1000;
constexpr u16 kXiB = 0x2000;
constexpr u16 kXiX = 0x4000;
constexpr u16 kXiY = 0x8000;
} // namespace

InputBindings defaultInputBindings() {
    InputBindings b;
    b.keyboardVk = { VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT,
                     'X', 'C', 'Z', VK_RETURN,
                     0, 0, 0, 0 };
    b.xinputMask = { kXiDpadUp, kXiDpadDown, kXiDpadLeft, kXiDpadRight,
                     kXiB, kXiX, kXiA, static_cast<u16>(kXiStart | kXiBack),
                     kXiRightShoulder, kXiLeftShoulder, kXiY, 0 };
    b.sonyMask = { SonyDpadUp, SonyDpadDown, SonyDpadLeft, SonyDpadRight,
                   SonyCircle, SonySquare, SonyCross,
                   static_cast<u32>(SonyOptions | SonyShare),
                   SonyR1, SonyL1, SonyTriangle,
                   static_cast<u32>(SonyL2 | SonyR2) };
    return b;
}

u16 applySonyBindings(u32 abstract, const InputBindings& bindings) {
    u16 mask = 0;
    for (int i = 0; i < PA_Count; ++i) {
        // Single-bit masks are the norm; multi-bit masks (the default
        // Start/Mode) trigger when any of their bits is set.
        if (bindings.sonyMask[i] && (abstract & bindings.sonyMask[i]) != 0)
            mask = static_cast<u16>(mask | (1u << i));
    }
    return mask;
}

InputBindings defaultPlayer2InputBindings() {
    InputBindings b = defaultInputBindings(); // same pad layouts as Player 1
    // Keyboard: WASD directions, F/G/H buttons (A/B/C actions), Space as
    // Start. Deliberately disjoint from Player 1's arrows/Z/X/C/Enter so
    // two players can share one keyboard.
    b.keyboardVk = { 'W', 'S', 'A', 'D',
                     'G', 'H', 'F', VK_SPACE,
                     0, 0, 0, 0 };
    return b;
}

} // namespace RetroRecomp
