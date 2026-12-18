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
    int pov = -1;    // hundredths of a degree (0 = up) or -1 when centred
    int lx = 0;      // left stick X, -1000..1000
    int ly = 0;      // left stick Y, -1000..1000 (negative = up)
};

// Some cheap generic PS3-style pads (notably Zeroplus VID 0C12 / PID 0E16,
// sold as "Wired Gamepad") label or report Cross and Circle opposite to a
// real DualShock/DualSense. Keep the standard DirectInput/SDL layout for
// generic pads and Sony's Raw Input path, and apply the swap only to that
// device family.
inline constexpr bool genericPadSwapsCrossCircle(unsigned vid, unsigned pid) {
    return vid == 0x0C12 && pid == 0x0E16;
}

// DirectInput/HID button order on common PlayStation-style pads:
// Square, Cross, Circle, Triangle, L1, R1, L2, R2, Share/Select, Options/Start,
// L3, R3, PS/Guide, Touchpad, Mute. Extra buttons are ignored.
// `swapCrossCircle` swaps the Cross and Circle faces for generic pads whose
// hardware layout is inverted relative to a real PlayStation controller.
inline u32 genericGamepadToSonyAbstract(const GenericGamepadState& s,
                                        bool swapCrossCircle = false) {
    static constexpr u32 kButtonBits[15] = {
        SonySquare, SonyCross, SonyCircle, SonyTriangle,
        SonyL1, SonyR1, SonyL2, SonyR2,
        SonyShare, SonyOptions, SonyL3, SonyR3,
        SonyPs, SonyTouchpad, SonyMute,
    };
    u32 a = 0;
    for (int i = 0; i < 15; ++i) {
        if (!(s.buttons & (1u << i))) continue;
        u32 bit = kButtonBits[i];
        if (swapCrossCircle) {
            if (bit == SonyCross) bit = SonyCircle;
            else if (bit == SonyCircle) bit = SonyCross;
        }
        a |= bit;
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
