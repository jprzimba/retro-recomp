#include "launcher/game_host.h"
#include "launcher/settings_dialog.h"
#include "renderer/d3d11_renderer.h"
#include "renderer/wasapi_audio.h"
#include "renderer/input_device.h"
#include "megadrive/runtime/machine.h"
#include "megadrive/runtime/game_mods.h"
#include "megadrive/game_id.h"
#include "megadrive/recompiler/cache.h"
#include "common/log.h"
#include "common/paths.h"
#include "common/resource_ids.h"
#include <memory>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>

namespace RetroRecomp {
namespace {
struct HostState {
    D3D11Renderer renderer;
    bool rendererReady = false;
    bool running = true;
    WindowMode windowMode = WindowMode::Window;
    bool windowModeToggle = false;
    bool settingsRequested = false;
    HWND hwnd = nullptr;
    Settings settings;
    GameInputResult lastInput;
    std::wstring title = L"Retro Recomp";
};

// Window title taken from the loaded ROM's header instead of a hard-coded game
// name, so any supported ROM shows its own title.
std::wstring romDisplayName(const Rom& rom) {
    auto clean = [](std::string s) {
        // The header pads the name with spaces and may contain runs of them.
        std::string out;
        bool lastSpace = true;
        for (char c : s) {
            if (c == '\0') break;
            const bool space = c == ' ';
            if (space && lastSpace) continue;
            out.push_back(c);
            lastSpace = space;
        }
        while (!out.empty() && out.back() == ' ') out.pop_back();
        return out;
    };
    std::wstring wide = headerNameToWide(clean(rom.header.internationalName));
    if (wide.empty()) wide = headerNameToWide(clean(rom.header.domesticName));
    if (wide.empty()) {
        // Japanese headers that are not valid Shift-JIS either: fall back
        // to the ROM file name without its extension.
        std::string stem = rom.fileName;
        const size_t dot = stem.find_last_of('.');
        if (dot != std::string::npos) stem.erase(dot);
        wide = toWide(stem);
    }
    if (wide.empty()) wide = L"Mega Drive";
    return wide;
}

constexpr UINT kExtrasCommand = 0x9000;

LONG CALLBACK crashLogger(EXCEPTION_POINTERS* info) {
    if (info && info->ExceptionRecord && info->ExceptionRecord->ExceptionCode != 0x406D1388) {
        logError("Unhandled exception 0x%08lX at address %p",
                 static_cast<unsigned long>(info->ExceptionRecord->ExceptionCode),
                 info->ExceptionRecord->ExceptionAddress);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

HostState* g_host = nullptr;

void requestExit(HostState& h) {
    const int answer = MessageBoxW(h.hwnd, L"Exit the game?", h.title.c_str(),
                                   MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    if (answer == IDYES) h.running = false;
}

struct WindowedPlacement {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    int clientWidth = 0;
    int clientHeight = 0;
};

RECT monitorWorkArea(HMONITOR monitor) {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (monitor && GetMonitorInfoW(monitor, &info)) return info.rcWork;
    return RECT{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
}

// Outer window rectangle for Window mode that fits the monitor work area
// (including caption/borders) and keeps the requested aspect ratio.
WindowedPlacement fitWindowedPlacement(int clientWidth, int clientHeight, DWORD exStyle,
                                       const RECT& work) {
    RECT probe{ 0, 0, clientWidth, clientHeight };
    AdjustWindowRectEx(&probe, WS_OVERLAPPEDWINDOW, FALSE, exStyle);
    const int frameWidth = (probe.right - probe.left) - clientWidth;
    const int frameHeight = (probe.bottom - probe.top) - clientHeight;
    const WindowClientSize fit = clampWindowedClientSize(
        clientWidth, clientHeight, frameWidth, frameHeight,
        work.right - work.left, work.bottom - work.top);
    RECT outer{ 0, 0, fit.width, fit.height };
    AdjustWindowRectEx(&outer, WS_OVERLAPPEDWINDOW, FALSE, exStyle);
    WindowedPlacement p;
    p.clientWidth = fit.width;
    p.clientHeight = fit.height;
    p.width = outer.right - outer.left;
    p.height = outer.bottom - outer.top;
    p.x = work.left + (work.right - work.left - p.width) / 2;
    p.y = work.top + (work.bottom - work.top - p.height) / 2;
    return p;
}

void setWindowMode(HostState& h, WindowMode mode) {
    if (mode == h.windowMode) return;

    // Exclusive fullscreen must be released before changing styles/sizes.
    if (h.windowMode == WindowMode::Fullscreen) h.renderer.fullscreen(false);

    switch (mode) {
    case WindowMode::Fullscreen:
        SetWindowLongPtrW(h.hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        h.renderer.fullscreen(true);
        break;
    case WindowMode::Borderless: {
        SetWindowLongPtrW(h.hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        HMONITOR monitor = MonitorFromWindow(h.hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(monitor, &info)) {
            SetWindowPos(h.hwnd, HWND_TOP, info.rcMonitor.left, info.rcMonitor.top,
                         info.rcMonitor.right - info.rcMonitor.left,
                         info.rcMonitor.bottom - info.rcMonitor.top,
                         SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        }
        break;
    }
    case WindowMode::Window: {
        SetWindowLongPtrW(h.hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(h.hwnd, GWL_EXSTYLE));
        const RECT work = monitorWorkArea(MonitorFromWindow(h.hwnd, MONITOR_DEFAULTTONEAREST));
        const WindowedPlacement p = fitWindowedPlacement(
            h.settings.windowWidth, h.settings.windowHeight, exStyle, work);
        SetWindowPos(h.hwnd, nullptr, p.x, p.y, p.width, p.height,
                     SWP_NOZORDER | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        break;
    }
    }

    h.windowMode = mode;
    h.settings.windowMode = mode;
}

void cycleWindowMode(HostState& h) {
    const WindowMode next = h.windowMode == WindowMode::Window ? WindowMode::Borderless : h.windowMode == WindowMode::Borderless ? WindowMode::Fullscreen :
                                                                                                                                   WindowMode::Window;
    setWindowMode(h, next);
}

// Modal in-game Extras panel. Emulation is paused while the dialog runs; audio
// is stopped and restarted so the mixer does not underrun.
void openExtras(HINSTANCE instance, Machine& machine, WasapiAudio& audio, HostState& host,
                const std::string& settingsPath) {
    const Settings before = host.settings;
    if (host.settings.audioEnabled) audio.stop();

    Settings edited = host.settings;
    static_assert(PA_Count == kControllerActionCapacity);
    EditableControllerBindings controls;
    controls.platform = ControllerPlatform::MegaDrive;
    for (int p = 0; p < kControllerPlayerCount; ++p) {
        for (int a = 0; a < PA_Count; ++a) {
            controls.keyboardVk[p][a] = edited.playerBindings[p].keyboardVk[a];
            controls.xinputMask[p][a] = edited.playerBindings[p].xinputMask[a];
            controls.sonyMask[p][a] = edited.playerBindings[p].sonyMask[a];
        }
    }
    const bool accepted = showSettings(instance, host.hwnd, edited, L"Extras", &controls);
    if (accepted) {
        for (int p = 0; p < kControllerPlayerCount; ++p) {
            for (int a = 0; a < PA_Count; ++a) {
                edited.playerBindings[p].keyboardVk[a] = controls.keyboardVk[p][a];
                edited.playerBindings[p].xinputMask[a] = controls.xinputMask[p][a];
                edited.playerBindings[p].sonyMask[a] = controls.sonyMask[p][a];
            }
        }
        host.settings = edited;
        if (host.windowMode == WindowMode::Window &&
            edited.windowMode == WindowMode::Window &&
            (edited.windowWidth != before.windowWidth ||
             edited.windowHeight != before.windowHeight)) {
            const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(host.hwnd, GWL_EXSTYLE));
            const RECT work = monitorWorkArea(MonitorFromWindow(host.hwnd, MONITOR_DEFAULTTONEAREST));
            const WindowedPlacement p = fitWindowedPlacement(
                edited.windowWidth, edited.windowHeight, exStyle, work);
            SetWindowPos(host.hwnd, nullptr, p.x, p.y, p.width, p.height,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        if (edited.windowMode != host.windowMode) setWindowMode(host, edited.windowMode);
        machine.setSoundVolumes(edited.musicVolume, edited.sfxVolume);
        machine.audioMixer().setVolume(edited.volume);
        machine.bus().controllers().setSixButton(0, edited.sixButton);
        machine.bus().controllers().setSixButton(1, edited.sixButton);
        Log::instance().setDebugEnabled(edited.debugLogging);
        if (!host.settings.save(settingsPath))
            logWarn("Could not save in-game settings to %s", settingsPath.c_str());
        logInfo("Extras: settings applied");
    }

    if (host.settings.audioEnabled) {
        if (audio.start(&machine.audioMixer(), true))
            machine.audioMixer().setVolume(host.settings.volume);
        else
            logWarn("Audio restart failed: %s", audio.error().c_str());
    }
    machine.setSoundVolumes(host.settings.musicVolume, host.settings.sfxVolume);
}

// In-game EXTRAS page: the rows the mod draws inside the game window, backed
// by the same Settings as the F2 panel. Changes apply live where the running
// systems support it and are saved to settings.ini.
ExtrasMenu makeExtrasMenu(HostState& host, Machine& machine, WasapiAudio& audio,
                          const std::string& settingsPath) {
    auto applyLive = [&host, &machine, &audio, &settingsPath] {
        machine.setSoundVolumes(host.settings.musicVolume, host.settings.sfxVolume);
        machine.audioMixer().setVolume(host.settings.volume);
        machine.setHighQualityAudio(host.settings.highQualityAudio);
        machine.setBassBoost(host.settings.bassBoost);
        machine.bus().controllers().setSixButton(0, host.settings.sixButton);
        machine.bus().controllers().setSixButton(1, host.settings.sixButton);
        Log::instance().setDebugEnabled(host.settings.debugLogging);
        if (!host.settings.save(settingsPath))
            logWarn("Could not save in-game settings to %s", settingsPath.c_str());
    };
    auto toggle = [](bool& v, int delta) { if (delta) v = !v; };
    auto adjustInt = [](int& v, int delta, int lo, int hi, int step) {
        v += delta * step;
        if (v < lo) v = hi;
        if (v > hi) v = lo;
    };

    ExtrasMenu menu;
    menu.itemCount = [] { return 15; };
    menu.item = [&host](int i) -> ExtrasMenuItem {
        switch (i) {
        case 0:
            return { "WINDOW MODE", host.settings.windowMode == WindowMode::Window ? "WINDOW" : host.settings.windowMode == WindowMode::Borderless ? "BORDERLESS" :
                                                                                                                                                     "FULLSCREEN" };
        case 1: return { "VSYNC", host.settings.vsync ? "ON" : "OFF" };
        case 2: return { "INTEGER SCALE", host.settings.integerScale ? "ON" : "OFF" };
        case 3: return { "WIDE SCREEN", host.settings.wideScreen ? "ON" : "OFF" };
        case 4: return { "FILL WINDOW", host.settings.fillWindow ? "ON" : "OFF" };
        case 5: return { "SHOW FPS", host.settings.showFps ? "ON" : "OFF" };
        case 6: return { "ANTI-ALIASING", host.settings.antiAliasing == AntiAliasing::Off ? "OFF" : host.settings.antiAliasing == AntiAliasing::Fxaa ? "FXAA" :
                                                                                                                                                       "SMOOTH" };
        case 7: return { "AUDIO", host.settings.audioEnabled ? "ON" : "OFF" };
        case 8: return { "MASTER VOLUME", std::to_string(static_cast<int>(host.settings.volume * 100 + 0.5f)) };
        case 9: return { "MUSIC VOLUME", std::to_string(host.settings.musicVolume) };
        case 10: return { "SFX VOLUME", std::to_string(host.settings.sfxVolume) };
        case 11: return { "SIX BUTTON PAD", host.settings.sixButton ? "ON" : "OFF" };
        case 12: return { "DEBUG LOG", host.settings.debugLogging ? "ON" : "OFF" };
        case 13: return { "HIGH QUALITY AUDIO", host.settings.highQualityAudio ? "ON" : "OFF" };
        default: return { "BASS BOOST", host.settings.bassBoost ? "ON" : "OFF" };
        }
    };
    menu.adjust = [&host, &machine, &audio, &settingsPath, applyLive, toggle, adjustInt](int i, int delta) {
        switch (i) {
        case 0: {
            int mode = (static_cast<int>(host.settings.windowMode) + (delta > 0 ? 1 : 2)) % 3;
            host.settings.windowMode = static_cast<WindowMode>(mode);
            setWindowMode(host, host.settings.windowMode);
            break;
        }
        case 1: toggle(host.settings.vsync, delta); break;
        case 2: toggle(host.settings.integerScale, delta); break;
        case 3: toggle(host.settings.wideScreen, delta); break;
        case 4: toggle(host.settings.fillWindow, delta); break;
        case 5: toggle(host.settings.showFps, delta); break;
        case 6: {
            int aa = static_cast<int>(host.settings.antiAliasing);
            aa = (aa + (delta > 0 ? 1 : 2)) % 3;
            host.settings.antiAliasing = static_cast<AntiAliasing>(aa);
            break;
        }
        case 7:
            toggle(host.settings.audioEnabled, delta);
            if (host.settings.audioEnabled) {
                if (audio.start(&machine.audioMixer(), true))
                    machine.audioMixer().setVolume(host.settings.volume);
            } else {
                audio.stop();
            }
            break;
        case 8: {
            float v = host.settings.volume + (delta > 0 ? 0.05f : -0.05f);
            host.settings.volume = v < 0.0f ? 1.0f : (v > 1.0f ? 0.0f : v);
            break;
        }
        case 9: adjustInt(host.settings.musicVolume, delta, 0, 100, 5); break;
        case 10: adjustInt(host.settings.sfxVolume, delta, 0, 100, 5); break;
        case 11: toggle(host.settings.sixButton, delta); break;
        case 12: toggle(host.settings.debugLogging, delta); break;
        case 13: toggle(host.settings.highQualityAudio, delta); break;
        default: toggle(host.settings.bassBoost, delta); break;
        }
        applyLive();
    };
    return menu;
}

LRESULT CALLBACK GameWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    HostState* h = g_host;
    switch (msg) {
    case WM_CLOSE:
        if (h) requestExit(*h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_SIZE:
        if (h && h->rendererReady && wp != SIZE_MINIMIZED)
            h->renderer.resize(LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_GETMINMAXINFO: {
        // Never let the user shrink the game window below the minimum render
        // resolution (960x540), regardless of the current aspect mode.
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        RECT r{ 0, 0, kMinWindowWidth, kMinWindowHeight };
        AdjustWindowRectEx(&r,
                           static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE)),
                           FALSE,
                           static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE)));
        mmi->ptMinTrackSize.x = r.right - r.left;
        mmi->ptMinTrackSize.y = r.bottom - r.top;
        return 0;
    }
    case WM_INPUT:
        handleSonyRawInput(lp);
        return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == kExtrasCommand) {
            if (h) h->settingsRequested = true;
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_SYSKEYDOWN:
    case WM_KEYDOWN:
        if (wp == VK_F11 && h && (lp & (1 << 30)) == 0) h->windowModeToggle = true;
        if (wp == VK_F2 && h) h->settingsRequested = true;
        if (wp == VK_ESCAPE && h && (lp & (1 << 30)) == 0) requestExit(*h);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}
} // namespace

bool GameHost::run(HINSTANCE instance, const std::string& romPath, const Settings& settings,
                   std::string& error, const std::string& baseDirectory,
                   const std::vector<u8>* embeddedRom, const std::string& embeddedName) {
    auto machine = std::make_unique<Machine>();
    if (embeddedRom) {
        const std::string name = embeddedName.empty() ? "embedded ROM" : embeddedName;
        if (!machine->loadRomFromMemory(*embeddedRom, name, error)) return false;
    } else if (!machine->loadRom(romPath, error)) {
        return false;
    }
    const std::string base = baseDirectory.empty() ? findProjectRoot() : baseDirectory;
    const std::string settingsPath = joinPath(base, "settings.ini");
    if (!machine->start(error)) return false;
    logDebug("GameHost: machine started");
    // Battery SRAM (.srm next to the ROM image name in the base folder):
    // load before play, save on exit when the game wrote to it.
    std::string sramPath;
    {
        std::string stem = machine->rom().fileName;
        const size_t slash = stem.find_last_of("\\/");
        if (slash != std::string::npos) stem = stem.substr(slash + 1);
        const size_t dot = stem.find_last_of('.');
        if (dot != std::string::npos) stem = stem.substr(0, dot);
        if (!stem.empty() && machine->bus().sramPresent()) {
            sramPath = joinPath(base, stem + ".srm");
            machine->bus().loadSramFile(sramPath);
        }
    }
    machine->bus().controllers().setSixButton(0, settings.sixButton);
    machine->bus().controllers().setSixButton(1, settings.sixButton);
    machine->setSoundVolumes(settings.musicVolume, settings.sfxVolume);
    machine->setHighQualityAudio(settings.highQualityAudio);
    machine->setBassBoost(settings.bassBoost);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = GameWndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = L"RetroRecompGameWindow";
    // One generic game icon for every game window (no per-game artwork).
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(RETRO_ICON_GAME));
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = reinterpret_cast<HICON>(
        LoadImageW(instance, MAKEINTRESOURCEW(RETRO_ICON_GAME), IMAGE_ICON, 16, 16,
                   LR_DEFAULTCOLOR));
    if (!wc.hIconSm)
        wc.hIconSm = reinterpret_cast<HICON>(
            LoadImageW(instance, MAKEINTRESOURCEW(RETRO_ICON_GAME), IMAGE_ICON, 16, 16,
                       LR_DEFAULTCOLOR));
    if (!wc.hIconSm) wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    const HMONITOR primaryMonitor =
        MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    const WindowedPlacement initialPlacement = fitWindowedPlacement(
        settings.windowWidth, settings.windowHeight, 0, monitorWorkArea(primaryMonitor));
    const std::wstring romTitle = romDisplayName(machine->rom());
    const std::wstring windowTitle = romTitle + L" - Retro Recomp";
    HWND hwnd = CreateWindowExW(0, L"RetroRecompGameWindow",
                                windowTitle.c_str(),
                                WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                initialPlacement.x, initialPlacement.y,
                                initialPlacement.width, initialPlacement.height,
                                nullptr, nullptr, instance, nullptr);
    if (!hwnd) {
        error = "Failed to create game window";
        return false;
    }
    registerSonyRawInput(hwnd);
    logDebug("GameHost: window created");
    HMENU sysMenu = GetSystemMenu(hwnd, FALSE);
    if (sysMenu) {
        AppendMenuW(sysMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(sysMenu, MF_STRING, kExtrasCommand, L"Extras...\tF2");
    }

    HostState host;
    host.hwnd = hwnd;
    host.settings = settings;
    host.title = windowTitle;
    g_host = &host;
    AddVectoredExceptionHandler(1, crashLogger);

    host.rendererReady = host.renderer.init(
        hwnd, initialPlacement.clientWidth, initialPlacement.clientHeight, settings.vsync);
    if (!host.rendererReady) {
        error = "Direct3D 11 initialization failed";
        DestroyWindow(hwnd);
        return false;
    }
    logDebug("GameHost: D3D11 initialized");
    if (host.settings.windowMode != WindowMode::Window)
        setWindowMode(host, host.settings.windowMode);
    WasapiAudio audio;
    if (settings.audioEnabled) {
        if (audio.start(&machine->audioMixer(), true))
            logInfo("Audio: WASAPI output started at %u Hz (music %d%%, effects %d%%)",
                    kAudioSampleRate, settings.musicVolume, settings.sfxVolume);
        else
            logWarn("Audio initialization failed: %s", audio.error().c_str());
        machine->audioMixer().setVolume(settings.volume);
    } else {
        logInfo("Audio: disabled in settings");
    }
    // Native mods: EXTRAS in the title menu opens the in-game settings page.
    // Each mod hooks one game's code, so it is only installed for that exact
    // ROM (identified by hash, not by file name).
    const GameId gameId = identifyGame(machine->rom().sha256);
    if (gameId == GameId::ShinobiIII)
        installExtrasMod(*machine, makeExtrasMenu(host, *machine, audio, settingsPath));
    else if (gameId == GameId::GoldenAxe2)
        installGa2ExtrasMod(*machine, makeExtrasMenu(host, *machine, audio, settingsPath));
    else if (gameId == GameId::GoldenAxe)
        installGa1ExtrasMod(*machine, makeExtrasMenu(host, *machine, audio, settingsPath));
    else if (gameId == GameId::GoldenAxe3)
        installGa3ExtrasMod(*machine, makeExtrasMenu(host, *machine, audio, settingsPath));
    else if (gameId == GameId::ThreeNinjasKickBack)
        installNinjaExtrasMod(*machine, makeExtrasMenu(host, *machine, audio, settingsPath));
    else if (gameId == GameId::StreetsOfRage2)
        installSor2ExtrasMod(*machine, makeExtrasMenu(host, *machine, audio, settingsPath));
    else if (gameId == GameId::StreetsOfRage)
        installSor1ExtrasMod(*machine, makeExtrasMenu(host, *machine, audio, settingsPath));
    else if (gameId == GameId::StreetsOfRage3)
        installSor3ExtrasMod(*machine, makeExtrasMenu(host, *machine, audio, settingsPath));
    logDebug("GameHost: entering frame loop");

    std::string shotDir = joinPath(base, "screenshots");
    ensureDirectory(shotDir);

    LARGE_INTEGER freq, start, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    u32 fpsFrames = 0;
    double displayedFps = 0.0;
    double nextFrame = 0.0;
    double lastFpsTime = 0.0;
    const double frameSeconds = 1.0 / kTargetFrameRate;
    u64 totalFrames = 0;

    // Input movie recorder. Every frame's pad state is appended to
    // input_movie.bin so a headless run (retrotool MD_MOVIE=...) can replay the
    // exact session. It is written incrementally and flushed periodically so a
    // hang still leaves a usable file behind.
    std::ofstream movieFile;
    const std::string moviePath = joinPath(base, "input_movie.bin");
    movieFile.open(toWide(moviePath), std::ios::binary | std::ios::trunc);
    if (movieFile) {
        movieFile.write("MDMV", 4);
        const char version = 1;
        movieFile.write(&version, 1);
    }
    // Hang watchdog: a frozen framebuffer for several seconds means the guest is
    // stuck in a wait loop. Report the PC so the cause can be identified from
    // the field log without a debugger.
    unsigned long long lastFrameHash = 0;
    unsigned long long frozenFrames = 0;
    bool hangReported = false;
    u32 pcSamples[8]{};
    u32 pcSampleCount = 0;
    u32 blocksSinceSample = 0;
    machine->setBlockObserver([&](M68KState& s) {
        if (++blocksSinceSample >= 64) {
            blocksSinceSample = 0;
            pcSamples[pcSampleCount & 7] = s.pc;
            ++pcSampleCount;
        }
    });

    bool running = true;
    while (running && host.running) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running || !host.running) break;

        GameInputResult input = pollGameInput(GetForegroundWindow() == hwnd, host.settings.playerBindings);
        if (host.windowModeToggle) {
            host.windowModeToggle = false;
            cycleWindowMode(host);
            host.settings.save(settingsPath);
        }
        if (input.settings || host.settingsRequested) {
            host.settingsRequested = false;
            openExtras(instance, *machine, audio, host, settingsPath);
            QueryPerformanceCounter(&now);
            continue;
        }
        if (input.reset) machine->reset();
        if (input.screenshot) {
            char name[64];
            std::time_t t = std::time(nullptr);
            std::tm tm{};
            localtime_s(&tm, &t);
            std::strftime(name, sizeof name, "shinobi_%Y%m%d_%H%M%S.bmp", &tm);
            std::string path = joinPath(shotDir, name);
            if (machine->framebuffer().saveBmp(path)) logInfo("Screenshot saved: %s", path.c_str());
        }

        machine->runFrame(input.state);
        if (!machine->running()) {
            error = machine->lastError();
            break;
        }
        if (movieFile) {
            const u16 pads[2] = { input.state.port1, input.state.port2 };
            movieFile.write(reinterpret_cast<const char*>(pads), sizeof pads);
            if ((totalFrames & 63u) == 0) movieFile.flush();
        }
        {
            // Cheap frame fingerprint: the HUD and sprites change every frame in
            // normal play, so an unchanging buffer for 4 s indicates a hang.
            const u32* fb = machine->framebuffer().pixels.data();
            unsigned long long h = 1469598103934665603ull;
            const size_t pixelCount = static_cast<size_t>(FrameBuffer::Width) * FrameBuffer::Height;
            for (size_t i = 0; i < pixelCount; i += 64)
                h = (h ^ fb[i]) * 1099511628211ull;
            if (h == lastFrameHash) {
                ++frozenFrames;
            } else {
                lastFrameHash = h;
                frozenFrames = 0;
                hangReported = false;
            }
            if (!hangReported && frozenFrames == 240) {
                std::string samples;
                for (u32 k = 0; k < 8; ++k) {
                    char buf[16];
                    std::snprintf(buf, sizeof buf, " $%06X", pcSamples[k]);
                    samples += buf;
                }
                logWarn("Possible hang: framebuffer unchanged for 240 frames at guest frame %llu, "
                        "pc=$%06X, recent pcs:%s",
                        static_cast<unsigned long long>(machine->frameCount()),
                        machine->cpu().pc, samples.c_str());
                hangReported = true;
            }
            pcSampleCount = 0;
            blocksSinceSample = 0;
        }
        host.renderer.upload(machine->framebuffer().pixels.data(),
                             FrameBuffer::Width, FrameBuffer::Height);
        host.renderer.present(host.settings.vsync, host.settings.integerScale,
                              host.settings.wideScreen, host.settings.fillWindow,
                              host.settings.windowWidth, host.settings.windowHeight,
                              static_cast<int>(host.settings.antiAliasing),
                              false, false, false,
                              machine->bus().vdp().displayWidth());

        ++totalFrames;
        ++fpsFrames;
        QueryPerformanceCounter(&now);
        double elapsed = static_cast<double>(now.QuadPart - start.QuadPart) / static_cast<double>(freq.QuadPart);
        if (elapsed - lastFpsTime >= 1.0) {
            displayedFps = fpsFrames / (elapsed - lastFpsTime);
            fpsFrames = 0;
            lastFpsTime = elapsed;
            wchar_t title[192];
            if (host.settings.showFps)
                swprintf_s(title, L"%ls | %.1f FPS | %ux%u | frame %llu | F2 Extras",
                           windowTitle.c_str(), displayedFps, FrameBuffer::Width, FrameBuffer::Height,
                           static_cast<unsigned long long>(totalFrames));
            else
                swprintf_s(title, L"%ls | %ux%u | F2 Extras",
                           windowTitle.c_str(), FrameBuffer::Width, FrameBuffer::Height);
            SetWindowTextW(hwnd, title);
        }

        // Pace presentation to the original NTSC frame rate. Present() with
        // VSync may already block; in that case the sleep simply becomes zero.
        nextFrame += frameSeconds;
        double behind = elapsed - nextFrame;
        if (behind > 0.250) nextFrame = elapsed; // recover from a long stall
        double sleepMs = (nextFrame - elapsed) * 1000.0;
        if (sleepMs > 0.25) {
            Sleep(static_cast<DWORD>(sleepMs > 2.0 ? sleepMs - 1.0 : 1.0));
        }
    }

    if (!sramPath.empty() && machine->bus().sramDirty())
        machine->bus().saveSramFile(sramPath);

    if (!error.empty()) logError("Game ended with error: %s", error.c_str());
    logInfo("Game stats: frames=%llu jit_blocks=%llu x64_bytes=%llu guest_blocks=%llu audio_dropped=%llu audio_underrun=%llu",
            static_cast<unsigned long long>(totalFrames),
            static_cast<unsigned long long>(machine->jit().stats().blocksCompiled),
            static_cast<unsigned long long>(machine->jit().stats().x64Bytes),
            static_cast<unsigned long long>(machine->jit().stats().blocksExecuted),
            static_cast<unsigned long long>(machine->droppedAudioSamples()),
            static_cast<unsigned long long>(audio.underrunFrames()));

    audio.stop();
    std::string cacheDir = joinPath(base, "cache");
    ensureDirectory(cacheDir);
    std::string cacheErr;
    if (!saveNativeCache(machine->jit(), machine->rom(),
                         defaultCachePath(machine->rom(), cacheDir), cacheErr))
        logWarn("Could not update native cache: %s", cacheErr.c_str());

    machine->stop();
    host.renderer.shutdown();
    g_host = nullptr;
    DestroyWindow(hwnd);
    return error.empty();
}

} // namespace RetroRecomp
