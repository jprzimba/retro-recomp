#pragma once
#include "launcher/settings.h"
#include <string>
#include <windows.h>

namespace md {

class GameHost {
public:
    // Creates the native game window, runs the emulation/recompiled code until
    // the user closes it, then returns. Must be called on the UI thread that
    // will own the window.
    static bool run(HINSTANCE instance, const std::string& romPath, const Settings& settings,
                    std::string& error);
};

} // namespace md
