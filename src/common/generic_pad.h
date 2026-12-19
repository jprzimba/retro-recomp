#pragma once
// Generic HID/DirectInput gamepad state -> PlayStation-style abstract buttons.
// Third-party PlayStation-style pads often enumerate as generic HID joysticks
// (not Sony VID 0x054C), so DirectInput supplies a layout-neutral state and
// this pure mapping converts it to the existing SonyButton bitmask used by
// the PlayStation remapping column. Platform-neutral and unit-testable.
#include "common/sony_pad.h"
#include "common/types.h"

namespace RetroRecomp {

struct GenericGamepadState {
    u32 buttons = 0; // DirectInput rgbButtons[0..31], bit 0 = first button
    int pov = -1; // hundredths of a degree (0 = up) or -1 when centred
    int lx = 0; // left stick X, -1000..1000
    int ly = 0; // left stick Y, -1000..1000 (negative = up)
};

// Some cheap generic PS3-style pads had their first two face buttons handled
// by the old label-based SNES mapping; with the physical-position defaults
// above, the standard DirectInput/SDL face order (Square, Cross, Circle,
// Triangle) already places jump/dash/run/shoot on the expected buttons (for
// example Mega Man X jump on B/Cross and dash on A/Circle, MK2 low punch on
// B/Cross and low kick on A/Circle) without any device-specific quirk.

// DirectInput/HID button order on common PlayStation-style pads:
// Square, Cross, Circle, Triangle, L1, R1, L2, R2, Share/Select, Options/Start,
// L3, R3, PS/Guide, Touchpad, Mute. Extra buttons are ignored.
inline u32 genericGamepadToSonyAbstract(const GenericGamepadState& s) {
    static constexpr u32 kButtonBits[15] = {
        SonySquare,
        SonyCross,
        SonyCircle,
        SonyTriangle,
        SonyL1,
        SonyR1,
        SonyL2,
        SonyR2,
        SonyShare,
        SonyOptions,
        SonyL3,
        SonyR3,
        SonyPs,
        SonyTouchpad,
        SonyMute,
    };
    u32 a = 0;
    for (int i = 0; i < 15; ++i) {
        if (!(s.buttons & (1u << i))) continue;
        a |= kButtonBits[i];
    }
    // POV hat: DirectInput reports 0..35900 in hundredths of a degree with
    // 0 = up; diagonals are 4500/13500/22500/31500. Round to the nearest
    // 45-degree octant so diagonals set both adjacent d-pad directions.
    if (s.pov >= 0 && s.pov < 36000) {
        const int d = s.pov % 36000;
        const int octant = ((d + 2250) / 4500) % 8;
        switch (octant) {
        case 0: a |= SonyDpadUp; break;
        case 1: a |= SonyDpadUp | SonyDpadRight; break;
        case 2: a |= SonyDpadRight; break;
        case 3: a |= SonyDpadRight | SonyDpadDown; break;
        case 4: a |= SonyDpadDown; break;
        case 5: a |= SonyDpadDown | SonyDpadLeft; break;
        case 6: a |= SonyDpadLeft; break;
        case 7: a |= SonyDpadUp | SonyDpadLeft; break;
        default: break;
        }
    }
    // Left stick as a d-pad, matching the DualShock parser's deadzone model
    // (25% of the -1000..1000 range).
    constexpr int kStickDeadzone = 250;
    if (s.lx < -kStickDeadzone) a |= SonyDpadLeft;
    if (s.lx > kStickDeadzone) a |= SonyDpadRight;
    if (s.ly < -kStickDeadzone) a |= SonyDpadUp;
    if (s.ly > kStickDeadzone) a |= SonyDpadDown;
    return a;
}

} // namespace RetroRecomp
