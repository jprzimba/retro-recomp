// snesgame - standalone SNES game host.
//
// Reads the SNES ROM embedded in this executable's SNESROM1 trailer, loads the
// matching `.snc` native cache from snes_cache/ next to the executable, runs
// the SNES machine (native JIT 65C816 + PPU + APU mailbox), and presents the
// 256x224 framebuffer through D3D11. No launcher UI and no external ROM file
// are required.
#include "common/log.h"
#include "common/paths.h"
#include "renderer/d3d11_renderer.h"
#include "snes/cache.h"
#include "snes/embedded_rom.h"
#include "snes/machine.h"
#include "snes/recompiler/jit.h"
#include "snes/rom.h"
#include <windows.h>
#include <mmsystem.h>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;

namespace {

constexpr int kWindowW = 768;
constexpr int kWindowH = 672;

std::string ownExecutablePath() {
    wchar_t buf[32768]{};
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(32768));
    return n ? toUtf8(buf) : std::string{};
}

int showError(const std::wstring& text) {
    MessageBoxW(nullptr, text.c_str(), L"Retro Recomp - SNES", MB_ICONERROR);
    return 1;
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
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
        DestroyWindow(hwnd);
        return 0;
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
    Log::instance().setFile(joinPath(exeDir, "game.log"));
    Log::instance().setDebugEnabled(false);
    Log::instance().write(LogLevel::Info, "SNES game starting");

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
    wc.lpszClassName = L"RetroRecompSnesGame";
    RegisterClassExW(&wc);

    RECT rc{0, 0, kWindowW, kWindowH};
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    const std::wstring title = toWide(rom.info.title.empty() ? "SNES" : rom.info.title) + L" - Retro Recomp (SNES)";
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                100, 100, rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, instance, nullptr);
    if (!hwnd) return showError(L"Failed to create the game window.");

    D3D11Renderer renderer;
    if (!renderer.init(hwnd, kWindowW, kWindowH, true)) {
        DestroyWindow(hwnd);
        return showError(L"Direct3D 11 initialization failed.");
    }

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
        renderer.upload(machine.framebuffer().data(), machine.framebuffer().width(),
                        machine.framebuffer().height());
        RECT client{};
        GetClientRect(hwnd, &client);
        renderer.present(true, true, false, false, client.right - client.left, client.bottom - client.top,
                         0, false, false, false, machine.framebuffer().width());
        ++frames;

        QueryPerformanceCounter(&now);
        const double elapsed = static_cast<double>(now.QuadPart - start.QuadPart) / static_cast<double>(freq.QuadPart);
        nextFrame += frameSeconds;
        if (elapsed - nextFrame > 0.25) nextFrame = elapsed;
        const double sleepMs = (nextFrame - elapsed) * 1000.0;
        if (sleepMs > 0.25) Sleep(static_cast<DWORD>(sleepMs > 2.0 ? sleepMs - 1.0 : 1.0));
    }
    timeEndPeriod(1);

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
