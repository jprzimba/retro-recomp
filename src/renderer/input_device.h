#pragma once
#include "runtime/input.h"
#include <windows.h>

namespace md {

struct GameInputResult {
    InputState state;
    bool screenshot = false;
    bool reset = false;
    bool settings = false;
};

// Polls keyboard and the first XInput controller. Keyboard is always active.
GameInputResult pollGameInput(bool windowActive);

// PlayStation (DualShock 4 / DualSense) support over Raw Input: register
// the game window for HID gamepad reports, and feed it WM_INPUT messages.
// Reports are parsed by parseSonyReport (runtime/sony_pad) and merged
// into pollGameInput's result; Share+Options together open the Extras
// panel, like Xbox Back+Start.
void registerSonyRawInput(HWND hwnd);
void handleSonyRawInput(LPARAM lParam);

} // namespace md
