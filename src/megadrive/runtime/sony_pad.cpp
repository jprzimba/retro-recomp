#include "megadrive/runtime/sony_pad.h"

namespace RetroRecomp {

namespace {
// Stick deadzone in raw units around the 128 centre (reports are 0..255).
constexpr int kStickDeadzone = 32;
} // namespace

SonyPadState parseSonyReport(SonyPadType type, const u8* data, size_t size) {
    SonyPadState out;
    if (!data || size < 5) return out;

    // Offsets of the stick axes and the first button byte, counting the
    // report ID byte at index 0 (see the header comment).
    size_t stick = 0;
    size_t btn = 0;
    const u8 id = data[0];
    if (type == SonyPadType::DualShock4) {
        if (id == 0x01) {
            stick = 1;
            btn = 5;
        } else if (id == 0x11) {
            stick = 3;
            btn = 7;
        } else {
            return out;
        }
    } else {
        if (id == 0x31) {
            stick = 2;
            btn = 9;
        } else if (id == 0x01) {
            stick = 1;
            // USB reports are 64 bytes with the button bytes after the
            // trigger/vendor/sequence bytes; the Bluetooth minimal
            // report is 10 bytes with the DualShock layout.
            btn = (size >= 64) ? 8 : 5;
        } else {
            return out;
        }
    }
    if (size < btn + 3 || size < stick + 2) return out;

    u32 a = 0;
    // D-pad hat switch, low nibble: 0=N 1=NE 2=E 3=SE 4=S 5=SW 6=W 7=NW.
    switch (data[btn] & 0x0F) {
    case 0: a |= SonyDpadUp; break;
    case 1: a |= SonyDpadUp | SonyDpadRight; break;
    case 2: a |= SonyDpadRight; break;
    case 3: a |= SonyDpadRight | SonyDpadDown; break;
    case 4: a |= SonyDpadDown; break;
    case 5: a |= SonyDpadDown | SonyDpadLeft; break;
    case 6: a |= SonyDpadLeft; break;
    case 7: a |= SonyDpadUp | SonyDpadLeft; break;
    default: break; // 8+ neutral
    }
    const u8 face = data[btn];
    if (face & 0x10) a |= SonySquare;
    if (face & 0x20) a |= SonyCross;
    if (face & 0x40) a |= SonyCircle;
    if (face & 0x80) a |= SonyTriangle;

    const u8 shoulder = data[btn + 1];
    if (shoulder & 0x01) a |= SonyL1;
    if (shoulder & 0x02) a |= SonyR1;
    if (shoulder & 0x04) a |= SonyL2;
    if (shoulder & 0x08) a |= SonyR2;
    if (shoulder & 0x10) a |= SonyShare;
    if (shoulder & 0x20) a |= SonyOptions;
    if (shoulder & 0x40) a |= SonyL3;
    if (shoulder & 0x80) a |= SonyR3;

    const u8 system = data[btn + 2];
    if (system & 0x01) a |= SonyPs;
    if (system & 0x02) a |= SonyTouchpad;
    if (system & 0x04) a |= SonyMute;

    // Left stick as a d-pad (SY axis: 0 is up, as on the pad itself).
    const int lx = static_cast<int>(data[stick]) - 128;
    const int ly = static_cast<int>(data[stick + 1]) - 128;
    if (lx < -kStickDeadzone) a |= SonyDpadLeft;
    if (lx > kStickDeadzone) a |= SonyDpadRight;
    if (ly < -kStickDeadzone) a |= SonyDpadUp;
    if (ly > kStickDeadzone) a |= SonyDpadDown;

    out.abstract = a;
    out.valid = true;
    return out;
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

} // namespace RetroRecomp
