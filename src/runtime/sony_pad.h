#pragma once
// Pure parsing of PlayStation HID input reports (DualShock 4 and
// DualSense, USB and Bluetooth layouts) into Mega Drive pad bits.
// The Win32 Raw Input glue that feeds raw reports into this parser
// lives in renderer/input_device.cpp; keeping the parser free of OS
// calls lets the layouts be unit-tested with synthetic reports
// (tests/test_sony_pad.cpp) instead of requiring real hardware.
//
// Report layouts (byte 0 is the report ID; offsets below count it):
//   common payload after the ID / transport header:
//     sticks LX, LY, RX, RY; then a face-button byte (hat in the low
//     nibble, Square/Cross/Circle/Triangle in bits 4-7), a shoulder
//     byte (L1 R1 L2 R2 Share/Create Options L3 R3), a system byte
//     (PS, touchpad click, ...). DualSense reports insert the two
//     analog trigger bytes, a vendor byte and a sequence byte before
//     the button bytes on USB, and a sequence byte on Bluetooth.
//   DualShock 4:  USB/minimal report 0x01 (sticks at 1, buttons at 5),
//                 Bluetooth full report 0x11 (sticks at 3, buttons at 7).
//   DualSense:    USB report 0x01 (sticks at 1, buttons at 8),
//                 Bluetooth minimal report 0x01 (sticks at 1, buttons at 5),
//                 Bluetooth full report 0x31 (sticks at 2, buttons at 9).
// Sources: Linux drivers/hid/hid-playstation.c, psdevwiki DS4-USB.
#include "common/types.h"

namespace md {

enum class SonyPadType { DualShock4, DualSense };

struct SonyPadState {
    // Mega Drive pad bits (Controllers::Up/Down/.../Mode) from the
    // d-pad, the left stick (deadzone applied), face buttons
    // (Cross->A, Circle->B, Square->C, Triangle->X) and shoulders
    // (L1->Y, R1->Z, L2/R2->Mode). Options and Share/Create both map
    // to Start; pressing both together sets settingsChord instead
    // (the in-game Extras gesture, like Xbox Back+Start).
    u16 buttons = 0;
    bool settingsChord = false;
    // False when the report ID/size is not a recognised layout for the
    // type; callers keep the previous state in that case.
    bool valid = false;
};

[[nodiscard]] SonyPadState parseSonyReport(SonyPadType type, const u8* data, size_t size);

} // namespace md
