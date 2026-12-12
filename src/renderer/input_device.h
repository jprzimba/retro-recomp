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

// Polls keyboard and the first XInput controller through the user's
// remappable bindings. Keyboard is always active.
GameInputResult pollGameInput(bool windowActive, const InputBindings& bindings);

// PlayStation (DualShock 4 / DualSense) support over Raw Input: register
// the game window for HID gamepad reports, and feed it WM_INPUT messages.
// Reports are parsed by parseSonyReport (runtime/sony_pad) and merged
// into pollGameInput's result; Share+Options together open the Extras
// panel, like Xbox Back+Start.
void registerSonyRawInput(HWND hwnd);
void handleSonyRawInput(LPARAM lParam);

// Latest abstract Sony button mask (SonyButton bits), for the launcher's
// button-capture remapping. Zero when no Sony pad has reported yet.
[[nodiscard]] u32 pollSonyAbstract();

} // namespace md
