#pragma once
#include "common/types.h"
#include "common/paths.h"
#include <string>
#include <fstream>

namespace md {

// Smallest supported game resolution (client area of the game window).
inline constexpr int kMinWindowWidth = 960;
inline constexpr int kMinWindowHeight = 540;

// Post-processing anti-aliasing applied after the 320x224 image is scaled to
// the window with nearest sampling. Off (the default) is pixel-sharp; Fxaa
// softens edges at window resolution. (The former FxaaSmooth mode, which
// upscaled with linear sampling, was removed: bilinear upscaling of pixel
// art just looks blurry. Old settings.ini values of 2 clamp to Fxaa on load.)
enum class AntiAliasing : int {
    Off = 0,
    Fxaa = 1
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
                if (aa > static_cast<int>(AntiAliasing::Fxaa))
                    aa = static_cast<int>(AntiAliasing::Fxaa);
                antiAliasing = static_cast<AntiAliasing>(aa);
            }
            else if (k == "volume") volume = static_cast<float>(std::atof(v.c_str()));
            else if (k == "musicVolume") musicVolume = num();
            else if (k == "sfxVolume") sfxVolume = num();
            else if (k == "debugLogging") debugLogging = num() != 0;
            else if (k == "sixButton") sixButton = num() != 0;
            else if (k == "highQualityAudio") highQualityAudio = num() != 0;
            else if (k == "bassBoost") bassBoost = num() != 0;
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
        return true;
    }

private:
    static std::string parentDirectory(const std::string& p) {
        size_t s = p.find_last_of("\\/");
        return s == std::string::npos ? std::string(".") : p.substr(0, s);
    }
};

} // namespace md
