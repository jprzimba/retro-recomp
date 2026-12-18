#pragma once
#include "common/types.h"
#include "common/paths.h"
#include "megadrive/runtime/input.h"
#include <string>
#include <fstream>

namespace RetroRecomp {

// Smallest supported game resolution (client area of the game window).
inline constexpr int kMinWindowWidth = 960;
inline constexpr int kMinWindowHeight = 540;

// Presentation filtering for the 320x224 image scaled to the window. Off
// (the default) is pixel-sharp nearest upscaling; Fxaa softens edges at
// window resolution; SmoothSharp upscales with a Catmull-Rom bicubic
// filter and compensates with CAS sharpening (smoother diagonals without
// the blur of plain bilinear upscaling, which older builds offered as
// "FXAA + smooth" — settings.ini value 2 now means SmoothSharp).
enum class AntiAliasing : int {
    Off = 0,
    Fxaa = 1,
    SmoothSharp = 2
};

enum class WindowMode : int {
    Window = 0,
    Borderless = 1,
    Fullscreen = 2
};

struct Settings {
    int windowWidth = 1280;
    int windowHeight = 720;
    WindowMode windowMode = WindowMode::Window;
    bool vsync = true;
    bool integerScale = true;
    bool wideScreen = false;
    bool fillWindow = false;
    bool showFps = true;
    bool audioEnabled = true;
    AntiAliasing antiAliasing = AntiAliasing::Off;
    float volume = 0.8f;
    int musicVolume = 100;
    int sfxVolume = 100;
    bool debugLogging = false;
    bool sixButton = true;
    // Audio quality options (EXTRAS page): 2x oversampled FM rendering and a
    // low-shelf bass boost on the final mix.
    bool highQualityAudio = false;
    bool bassBoost = false;
    // Remappable pad bindings per player (keyboard / XInput /
    // PlayStation): index 0 is Player 1, index 1 is Player 2.
    std::array<InputBindings, 2> playerBindings{defaultInputBindings(),
                                                defaultPlayer2InputBindings()};

    void resetBindings() {
        playerBindings = {defaultInputBindings(), defaultPlayer2InputBindings()};
    }

    static std::string defaultPath() {
        std::string root = findProjectRoot();
        return joinPath(root.empty() ? currentDirectory() : root, "settings.ini");
    }

    bool load(const std::string& path = defaultPath()) {
        std::ifstream f(toWide(path));
        if (!f) return false;
        std::string line;
        while (std::getline(f, line)) {
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(0, eq), v = line.substr(eq + 1);
            auto num = [&]() { return std::atoi(v.c_str()); };
            if (k == "windowWidth") windowWidth = num();
            else if (k == "windowHeight") windowHeight = num();
            else if (k == "windowMode") {
                int mode = num();
                if (mode < 0) mode = 0;
                if (mode > static_cast<int>(WindowMode::Fullscreen))
                    mode = static_cast<int>(WindowMode::Fullscreen);
                windowMode = static_cast<WindowMode>(mode);
            }
            else if (k == "fullscreen") {
                // Legacy key from before the Window/Borderless/Fullscreen combo.
                windowMode = num() != 0 ? WindowMode::Fullscreen : WindowMode::Window;
            }
            else if (k == "vsync") vsync = num() != 0;
            else if (k == "integerScale") integerScale = num() != 0;
            else if (k == "wideScreen") wideScreen = num() != 0;
            else if (k == "fillWindow") fillWindow = num() != 0;
            else if (k == "showFps") showFps = num() != 0;
            else if (k == "audioEnabled") audioEnabled = num() != 0;
            else if (k == "antiAliasing") {
                int aa = num();
                if (aa < 0) aa = 0;
                if (aa > static_cast<int>(AntiAliasing::SmoothSharp))
                    aa = static_cast<int>(AntiAliasing::SmoothSharp);
                antiAliasing = static_cast<AntiAliasing>(aa);
            }
            else if (k == "volume") volume = static_cast<float>(std::atof(v.c_str()));
            else if (k == "musicVolume") musicVolume = num();
            else if (k == "sfxVolume") sfxVolume = num();
            else if (k == "debugLogging") debugLogging = num() != 0;
            else if (k == "sixButton") sixButton = num() != 0;
            else if (k == "highQualityAudio") highQualityAudio = num() != 0;
            else if (k == "bassBoost") bassBoost = num() != 0;
            else {
                // Remappable bindings: Player 1 uses the legacy keys
                // key<Name>, padXbox<Name>, padSony<Name>; Player 2 uses
                // p2Key<Name>, p2PadXbox<Name>, p2PadSony<Name>, where
                // <Name> is a PadAction name. Settings files written
                // before Player 2 existed therefore still load, with
                // factory defaults for Player 2.
                static constexpr const char* kActionNames[PA_Count] = {
                    "Up", "Down", "Left", "Right", "B", "C", "A", "Start", "Z", "Y", "X", "Mode"};
                for (int i = 0; i < PA_Count; ++i) {
                    const std::string name = kActionNames[i];
                    if (k == "key" + name) playerBindings[0].keyboardVk[i] = num();
                    else if (k == "p2Key" + name) playerBindings[1].keyboardVk[i] = num();
                    else if (k == "padXbox" + name) playerBindings[0].xinputMask[i] = static_cast<u16>(num());
                    else if (k == "p2PadXbox" + name) playerBindings[1].xinputMask[i] = static_cast<u16>(num());
                    else if (k == "padSony" + name) playerBindings[0].sonyMask[i] = static_cast<u32>(num());
                    else if (k == "p2PadSony" + name) playerBindings[1].sonyMask[i] = static_cast<u32>(num());
                }
            }
        }
        // The settings dialog only offers 960x540 and above, but an older or
        // hand-edited settings.ini must not produce an undersized game window.
        if (windowWidth < kMinWindowWidth) windowWidth = kMinWindowWidth;
        if (windowHeight < kMinWindowHeight) windowHeight = kMinWindowHeight;
        return true;
    }

    bool save(const std::string& path = defaultPath()) const {
        ensureDirectory(parentDirectory(path));
        std::ofstream f(toWide(path), std::ios::trunc);
        if (!f) return false;
        f << "windowWidth=" << windowWidth << "\n"
          << "windowHeight=" << windowHeight << "\n"
          << "windowMode=" << static_cast<int>(windowMode) << "\n"
          << "vsync=" << (vsync ? 1 : 0) << "\n"
          << "integerScale=" << (integerScale ? 1 : 0) << "\n"
          << "wideScreen=" << (wideScreen ? 1 : 0) << "\n"
          << "fillWindow=" << (fillWindow ? 1 : 0) << "\n"
          << "showFps=" << (showFps ? 1 : 0) << "\n"
          << "audioEnabled=" << (audioEnabled ? 1 : 0) << "\n"
          << "antiAliasing=" << static_cast<int>(antiAliasing) << "\n"
          << "volume=" << volume << "\n"
          << "musicVolume=" << musicVolume << "\n"
          << "sfxVolume=" << sfxVolume << "\n"
          << "debugLogging=" << (debugLogging ? 1 : 0) << "\n"
          << "sixButton=" << (sixButton ? 1 : 0) << "\n"
          << "highQualityAudio=" << (highQualityAudio ? 1 : 0) << "\n"
          << "bassBoost=" << (bassBoost ? 1 : 0) << "\n";
        static constexpr const char* kActionNames[PA_Count] = {
            "Up", "Down", "Left", "Right", "B", "C", "A", "Start", "Z", "Y", "X", "Mode"};
        for (int i = 0; i < PA_Count; ++i) {
            f << "key" << kActionNames[i] << "=" << playerBindings[0].keyboardVk[i] << "\n"
              << "padXbox" << kActionNames[i] << "=" << playerBindings[0].xinputMask[i] << "\n"
              << "padSony" << kActionNames[i] << "=" << playerBindings[0].sonyMask[i] << "\n"
              << "p2Key" << kActionNames[i] << "=" << playerBindings[1].keyboardVk[i] << "\n"
              << "p2PadXbox" << kActionNames[i] << "=" << playerBindings[1].xinputMask[i] << "\n"
              << "p2PadSony" << kActionNames[i] << "=" << playerBindings[1].sonyMask[i] << "\n";
        }
        return true;
    }

private:
    static std::string parentDirectory(const std::string& p) {
        size_t s = p.find_last_of("\\/");
        return s == std::string::npos ? std::string(".") : p.substr(0, s);
    }
};

} // namespace RetroRecomp
