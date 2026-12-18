// snesgame - standalone SNES game host.
//
// Reads the SNES ROM embedded in this executable's SNESROM1 trailer, loads the
// matching `.snc` native cache from snes_cache/ next to the executable, runs
// the SNES machine (native JIT 65C816 + PPU + APU mailbox), and presents the
// 256x224 framebuffer through D3D11. No launcher UI and no external ROM file
// are required. Presentation options come from settings.ini next to the
// executable (the same file the launcher writes for ReleaseSNES builds).
#include "common/log.h"
#include "common/paths.h"
#include "common/resource_ids.h"
#include "renderer/d3d11_renderer.h"
#include "snes/cache.h"
#include "snes/embedded_rom.h"
#include "snes/machine.h"
#include "snes/recompiler/jit.h"
#include "snes/rom.h"
#include <windows.h>
#include <mmsystem.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;

namespace {

constexpr int kMinWindowWidth = 960;
constexpr int kMinWindowHeight = 540;
constexpr int kSourceWidth = 256;
constexpr int kSourceHeight = 224;
// D3D11Renderer uploads 320x224 (Mega Drive H32 layout). Centre the 256-wide
// SNES picture inside that texture with 32px black side borders; present()
// then crops the borders when filling the window and scales 256x224 correctly.
constexpr int kStageWidth = 320;

enum class WindowMode : int {
    Window = 0,
    Borderless = 1,
    Fullscreen = 2
};

struct GameSettings {
    int windowWidth = 1280;
    int windowHeight = 720;
    WindowMode windowMode = WindowMode::Window;
    bool vsync = true;
    bool integerScale = true;
    bool wideScreen = false;
    bool fillWindow = false;
    int antiAliasing = 0;
};

D3D11Renderer* g_renderer = nullptr;
bool g_rendererReady = false;

std::string ownExecutablePath() {
    wchar_t buf[32768]{};
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(32768));
    return n ? toUtf8(buf) : std::string{};
}

int showError(const std::wstring& text) {
    MessageBoxW(nullptr, text.c_str(), L"Retro Recomp - SNES", MB_ICONERROR);
    return 1;
}

GameSettings loadSettings(const std::string& path) {
    GameSettings s;
    std::ifstream f(toWide(path));
    if (!f) return s;
    std::string line;
    while (std::getline(f, line)) {
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string value = line.substr(eq + 1);
        auto trim = [](std::string& text) {
            while (!text.empty() && (text.back() == '\r' || text.back() == '\n' ||
                                     text.back() == ' ' || text.back() == '\t'))
                text.pop_back();
        };
        trim(key);
        trim(value);
        const int num = std::atoi(value.c_str());
        if (key == "windowWidth") s.windowWidth = num;
        else if (key == "windowHeight") s.windowHeight = num;
        else if (key == "windowMode") {
            int mode = std::clamp(num, 0, static_cast<int>(WindowMode::Fullscreen));
            s.windowMode = static_cast<WindowMode>(mode);
        } else if (key == "fullscreen") {
            s.windowMode = num != 0 ? WindowMode::Fullscreen : WindowMode::Window;
        } else if (key == "vsync") s.vsync = num != 0;
        else if (key == "integerScale") s.integerScale = num != 0;
        else if (key == "wideScreen") s.wideScreen = num != 0;
        else if (key == "fillWindow") s.fillWindow = num != 0;
        else if (key == "antiAliasing") s.antiAliasing = std::clamp(num, 0, 2);
    }
    if (s.windowWidth < kMinWindowWidth) s.windowWidth = kMinWindowWidth;
    if (s.windowHeight < kMinWindowHeight) s.windowHeight = kMinWindowHeight;
    return s;
}

void applyWindowMode(HWND hwnd, D3D11Renderer& renderer, WindowMode mode,
                     int windowWidth, int windowHeight) {
    switch (mode) {
    case WindowMode::Fullscreen:
        SetWindowLongPtrW(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        renderer.fullscreen(true);
        break;
    case WindowMode::Borderless: {
        SetWindowLongPtrW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        const HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(monitor, &info)) {
            SetWindowPos(hwnd, HWND_TOP, info.rcMonitor.left, info.rcMonitor.top,
                         info.rcMonitor.right - info.rcMonitor.left,
                         info.rcMonitor.bottom - info.rcMonitor.top,
                         SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        }
        break;
    }
    case WindowMode::Window: {
        SetWindowLongPtrW(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        RECT rect{0, 0, windowWidth, windowHeight};
        AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
        const int width = rect.right - rect.left;
        const int height = rect.bottom - rect.top;
        const HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
        if (GetMonitorInfoW(monitor, &info)) {
            x = info.rcWork.left + (info.rcWork.right - info.rcWork.left - width) / 2;
            y = info.rcWork.top + (info.rcWork.bottom - info.rcWork.top - height) / 2;
        }
        SetWindowPos(hwnd, nullptr, x, y, width, height,
                     SWP_NOZORDER | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        break;
    }
    }
}

u16 pollKeyboard() {
    u16 pad = 0;
    auto down = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    if (down(VK_UP) || down('W')) pad |= kSnesPadUp;
    if (down(VK_DOWN) || down('S')) pad |= kSnesPadDown;
    if (down(VK_LEFT) || down('A')) pad |= kSnesPadLeft;
    if (down(VK_RIGHT) || down('D')) pad |= kSnesPadRight;
    if (down('X') || down(VK_SPACE)) pad |= kSnesPadA;
    if (down('Z') || down('K')) pad |= kSnesPadB;
    if (down('C')) pad |= kSnesPadY;
    if (down('V')) pad |= kSnesPadX;
    if (down('Q')) pad |= kSnesPadL;
    if (down('E')) pad |= kSnesPadR;
    if (down(VK_SHIFT)) pad |= kSnesPadSelect;
    if (down(VK_RETURN)) pad |= kSnesPadStart;
    return pad;
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        if (g_renderer && g_rendererReady && wp != SIZE_MINIMIZED) {
            const int w = LOWORD(lp);
            const int h = HIWORD(lp);
            if (w > 0 && h > 0) g_renderer->resize(w, h);
        }
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        RECT r{0, 0, kMinWindowWidth, kMinWindowHeight};
        AdjustWindowRectEx(&r, static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE)), FALSE,
                           static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE)));
        mmi->ptMinTrackSize.x = r.right - r.left;
        mmi->ptMinTrackSize.y = r.bottom - r.top;
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 (reinterpret_cast<DPI_AWARENESS_CONTEXT>(-4))
#endif
    if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        SetProcessDPIAware();

    const std::string exeDir = executableDirectory();
    const std::string settingsPath = joinPath(exeDir, "settings.ini");
    const GameSettings settings = loadSettings(settingsPath);
    Log::instance().setFile(joinPath(exeDir, "game.log"));
    Log::instance().setDebugEnabled(false);
    Log::instance().write(LogLevel::Info, "SNES game starting");
    Log::instance().write(LogLevel::Info,
                          "Settings: window=" + std::to_string(settings.windowWidth) + "x" +
                              std::to_string(settings.windowHeight) + " mode=" +
                              std::to_string(static_cast<int>(settings.windowMode)) + " vsync=" +
                              (settings.vsync ? "1" : "0") + " integerScale=" +
                              (settings.integerScale ? "1" : "0") + " wideScreen=" +
                              (settings.wideScreen ? "1" : "0") + " fillWindow=" +
                              (settings.fillWindow ? "1" : "0") + " antiAliasing=" +
                              std::to_string(settings.antiAliasing));

    const std::string ownPath = ownExecutablePath();
    const SnesEmbeddedRom embedded = readEmbeddedSnesRom(ownPath);
    if (!embedded.present || embedded.data.empty()) {
        return showError(L"No embedded SNES ROM (SNESROM1 trailer) found in this executable.");
    }
    Log::instance().write(LogLevel::Info,
                          "Using embedded SNES ROM (" + std::to_string(embedded.data.size()) + " bytes)");

    SnesRom rom;
    if (!rom.loadFromMemory(embedded.data, "embedded.sfc")) {
        return showError(L"The embedded SNES ROM is not a valid SNES image.");
    }
    Log::instance().write(LogLevel::Info,
                          "ROM: " + rom.info.title + " (" + snesMapModeName(rom.info.mapMode) + ", " +
                              std::to_string(rom.size()) + " bytes)");

    SnesMachine machine;
    if (!machine.loadRom(rom)) {
        return showError(L"Could not map the embedded SNES ROM.");
    }

    // Persistent native cache next to the executable: snes_cache/<key>.snc.
    const std::string cacheDir = joinPath(exeDir, kSnesCacheDirName);
    const std::string cachePath =
        joinPath(cacheDir, snesCacheKey(rom.sha256, "cpu65c816-v1", "x64") + kSnesCacheExtension);
    {
        const SnesCacheResult cache = loadSnesCache(machine.jit(), rom, cachePath);
        if (cache.ok)
            Log::instance().write(LogLevel::Info,
                                  "Native cache loaded: " + std::to_string(cache.entries) + " blocks");
        else
            Log::instance().write(LogLevel::Info, "No usable native cache (" + cache.error + "); compiling on demand");
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = L"RetroRecompSnesGame";
    // The generic game icon (id 2) compiled from resources/snesgame.rc.
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(RETRO_ICON_GAME));
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = reinterpret_cast<HICON>(
        LoadImageW(instance, MAKEINTRESOURCEW(RETRO_ICON_GAME), IMAGE_ICON, 16, 16,
                   LR_DEFAULTCOLOR));
    if (!wc.hIconSm) wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    // Create the standard window first, centred on the primary work area.
    RECT windowRect{0, 0, settings.windowWidth, settings.windowHeight};
    AdjustWindowRect(&windowRect, WS_OVERLAPPEDWINDOW, FALSE);
    const int windowW = windowRect.right - windowRect.left;
    const int windowH = windowRect.bottom - windowRect.top;
    int posX = CW_USEDEFAULT, posY = CW_USEDEFAULT;
    {
        const HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(primary, &info)) {
            posX = info.rcWork.left + (info.rcWork.right - info.rcWork.left - windowW) / 2;
            posY = info.rcWork.top + (info.rcWork.bottom - info.rcWork.top - windowH) / 2;
        }
    }
    const std::wstring title = toWide(rom.info.title.empty() ? "SNES" : rom.info.title) + L" - Retro Recomp (SNES)";
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                posX, posY, windowW, windowH, nullptr, nullptr, instance, nullptr);
    if (!hwnd) return showError(L"Failed to create the game window.");

    D3D11Renderer renderer;
    if (!renderer.init(hwnd, settings.windowWidth, settings.windowHeight, settings.vsync)) {
        DestroyWindow(hwnd);
        return showError(L"Direct3D 11 initialization failed.");
    }
    g_renderer = &renderer;
    g_rendererReady = true;
    if (settings.windowMode != WindowMode::Window)
        applyWindowMode(hwnd, renderer, settings.windowMode, settings.windowWidth, settings.windowHeight);

    // 320x224 presentation staging texture: SNES 256x224 centred with side
    // borders matching the renderer's clear colour so letterboxed margins blend
    // with the background; present() crops the borders when filling the window.
    std::vector<u32> stage(static_cast<size_t>(kStageWidth) * kSourceHeight, 0xFF050508u);

    timeBeginPeriod(1);
    LARGE_INTEGER freq, start, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    // 59.92 Hz SNES NTSC frame interval.
    const double frameSeconds = (262.0 * 341.0) / 21477272.0; // ~1/59.92
    double nextFrame = 0.0;
    u64 frames = 0;
    bool quit = false;
    while (!quit) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { quit = true; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (quit) break;

        machine.runFrame(pollKeyboard());
        const SnesFramebuffer& fb = machine.framebuffer();
        for (int y = 0; y < kSourceHeight; ++y) {
            std::memcpy(stage.data() + static_cast<size_t>(y) * kStageWidth + 32,
                        fb.data() + static_cast<size_t>(y) * fb.width(),
                        static_cast<size_t>(kSourceWidth) * sizeof(u32));
        }
        renderer.upload(stage.data(), kStageWidth, kSourceHeight);
        RECT client{};
        GetClientRect(hwnd, &client);
        const int clientW = client.right - client.left;
        const int clientH = client.bottom - client.top;
        renderer.present(settings.vsync, settings.integerScale, settings.wideScreen,
                         settings.fillWindow, clientW, clientH, settings.antiAliasing,
                         false, false, false, kSourceWidth);
        ++frames;

        QueryPerformanceCounter(&now);
        const double elapsed = static_cast<double>(now.QuadPart - start.QuadPart) / static_cast<double>(freq.QuadPart);
        nextFrame += frameSeconds;
        if (elapsed - nextFrame > 0.25) nextFrame = elapsed;
        const double sleepMs = (nextFrame - elapsed) * 1000.0;
        if (sleepMs > 0.25) Sleep(static_cast<DWORD>(sleepMs > 2.0 ? sleepMs - 1.0 : 1.0));
    }
    timeEndPeriod(1);
    g_rendererReady = false;
    g_renderer = nullptr;

    // Persist runtime-discovered blocks back into the cache.
    ensureDirectory(cacheDir);
    std::string cacheError;
    const bool saved = saveSnesCache(machine.jit(), machine.bus(), rom, cachePath, cacheError);
    Log::instance().write(LogLevel::Info,
                          std::string("Game stats: frames=") + std::to_string(frames) +
                              " jit_blocks=" + std::to_string(machine.jit().blocks().size()) +
                              " cache_saved=" + (saved ? "1" : "0") +
                              (saved ? "" : (" (" + cacheError + ")")));
    renderer.shutdown();
    return 0;
}
