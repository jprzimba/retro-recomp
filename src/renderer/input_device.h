#pragma once
#include "runtime/input.h"
#include <windows.h>

namespace md {

struct GameInputResult {
    InputState state;
    bool screenshot = false;
    bool fullscreenToggle = false;
    bool reset = false;
    bool settings = false;
};

// Polls keyboard and the first XInput controller. Keyboard is always active.
GameInputResult pollGameInput(bool windowActive);

} // namespace md
