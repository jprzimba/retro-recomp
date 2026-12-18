#pragma once
#include "launcher/settings.h"
#include <string>
#include <vector>
#include <windows.h>

namespace RetroRecomp {

class GameHost {
public:
    // Creates the native game window, runs the emulation/recompiled code until
    // the user closes it, then returns. Must be called on the UI thread that
    // will own the window.
    static bool run(HINSTANCE instance, const std::string& romPath, const Settings& settings,
                    std::string& error, const std::string& baseDirectory = {},
                    const std::vector<u8>* embeddedRom = nullptr,
                    const std::string& embeddedName = {});
};

} // namespace RetroRecomp
