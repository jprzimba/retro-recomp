#pragma once
// Pure parsing of PlayStation HID input reports (DualShock 4 and
// DualSense, USB and Bluetooth layouts) into abstract Sony button
// bits, plus translation of those bits to Mega Drive pad bits through
// the user's InputBindings. The Win32 Raw Input glue that feeds raw
// reports into this parser lives in renderer/input_device.cpp;
// keeping the parser free of OS calls lets the layouts be
// unit-tested with synthetic reports (tests/test_sony_pad.cpp)
// instead of requiring real hardware.
//
// Report layouts (byte 0 is the report ID; offsets below count it):
//   common payload after the ID / transport header:
//     sticks LX, LY, RX, RY; then a face-button byte (hat in the low
//     nibble, Square/Cross/Circle/Triangle in bits 4-7), a shoulder
//     byte (L1 R1 L2 R2 Share/Create Options L3 R3), a system byte
//     (PS, touchpad click, mute). DualSense reports insert the two
//     analog trigger bytes, a vendor byte and a sequence byte before
//     the button bytes on USB, and a sequence byte on Bluetooth.
//   DualShock 4:  USB/minimal report 0x01 (sticks at 1, buttons at 5),
//                 Bluetooth full report 0x11 (sticks at 3, buttons at 7).
//   DualSense:    USB report 0x01 (sticks at 1, buttons at 8),
//                 Bluetooth minimal report 0x01 (sticks at 1, buttons at 5),
//                 Bluetooth full report 0x31 (sticks at 2, buttons at 9).
// Sources: Linux drivers/hid/hid-playstation.c, psdevwiki DS4-USB.
#include "common/types.h"
#include "megadrive/runtime/input.h"

namespace RetroRecomp {

enum SonyButton : u32 {
    SonyDpadUp = 1u << 0,
    SonyDpadDown = 1u << 1,
    SonyDpadLeft = 1u << 2,
    SonyDpadRight = 1u << 3,
    SonyCross = 1u << 4,
    SonyCircle = 1u << 5,
    SonySquare = 1u << 6,
    SonyTriangle = 1u << 7,
    SonyL1 = 1u << 8,
    SonyR1 = 1u << 9,
    SonyL2 = 1u << 10,
    SonyR2 = 1u << 11,
    SonyShare = 1u << 12,   // Share (DS4) / Create (DS5)
    SonyOptions = 1u << 13,
    SonyPs = 1u << 14,
    SonyTouchpad = 1u << 15,
    SonyL3 = 1u << 16,
    SonyR3 = 1u << 17,
    SonyMute = 1u << 18, // DualSense only
};

enum class SonyPadType { DualShock4, DualSense };

struct SonyPadState {
    // Abstract SonyButton bits. D-pad directions already include the
    // left-stick deadzone directions, merged.
    u32 abstract = 0;
    // False when the report ID/size is not a recognised layout for the
    // type; callers keep the previous state in that case.
    bool valid = false;
};

[[nodiscard]] SonyPadState parseSonyReport(SonyPadType type, const u8* data, size_t size);

// Translate abstract Sony bits to a Mega Drive pad mask (Controllers::
// Button bits) through the user's bindings.
[[nodiscard]] u16 applySonyBindings(u32 abstract, const InputBindings& bindings);

// The Extras gesture: Share and Options together (like Xbox Back+Start).
[[nodiscard]] constexpr bool sonySettingsChord(u32 abstract) {
    return (abstract & (SonyShare | SonyOptions)) == (SonyShare | SonyOptions);
}

} // namespace RetroRecomp
