#include "launcher/launcher_ui.h"
#include "launcher/game_host.h"
#include "launcher/settings.h"
#include "common/log.h"
#include "common/paths.h"
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>
#include <filesystem>
#include <string>

namespace {

std::string commandLineRomPath() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::string result;
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring arg = argv[i];
            if ((arg == L"--play" || arg == L"--rom" || arg == L"-p") && i + 1 < argc) {
                result = RetroRecomp::toUtf8(argv[++i]);
                break;
            }
        }
        LocalFree(argv);
    }
    return result;
}

// Runs the game without showing the launcher. Used by --play and by the
// per-ROM play executable generated after a successful recompile.
int runDirectPlay(HINSTANCE instance, std::string romPath) {
    RetroRecomp::Settings settings;
    settings.load();

    std::filesystem::path path(RetroRecomp::toWide(romPath));
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        const std::string root = RetroRecomp::findProjectRoot();
        const std::filesystem::path exeDir(RetroRecomp::toWide(RetroRecomp::executableDirectory()));
        const std::filesystem::path byExe = exeDir / path.filename();
        const std::filesystem::path byRoot = std::filesystem::path(RetroRecomp::toWide(root)) / path.filename();
        if (std::filesystem::exists(byExe, ec))
            path = byExe;
        else if (!root.empty() && std::filesystem::exists(byRoot, ec))
            path = byRoot;
    }
    if (!std::filesystem::exists(path, ec)) {
        const std::wstring message = L"ROM not found:\n" + path.wstring();
        MessageBoxW(nullptr, message.c_str(), L"Retro Recomp", MB_ICONERROR);
        return 1;
    }

    const std::string resolvedRom = RetroRecomp::toUtf8(path.wstring());
    RetroRecomp::Log::instance().write(RetroRecomp::LogLevel::Info, "Direct play: " + resolvedRom);
    std::string error;
    const bool ok = RetroRecomp::GameHost::run(instance, resolvedRom, settings, error);
    if (!ok && !error.empty()) {
        MessageBoxW(nullptr, RetroRecomp::toWide(error).c_str(), L"Retro Recomp",
                    MB_ICONERROR);
    }
    return ok ? 0 : 1;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 (reinterpret_cast<DPI_AWARENESS_CONTEXT>(-4))
#endif
    if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        SetProcessDPIAware();
    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&icc);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    RetroRecomp::Log::instance().setFile(RetroRecomp::joinPath(RetroRecomp::findProjectRoot(), "build/launcher.log"));
    RetroRecomp::Log::instance().setDebugEnabled(false);
    RetroRecomp::Log::instance().write(RetroRecomp::LogLevel::Info, "Launcher starting");

    // Run the game directly when --play/--rom is supplied.
    std::string romPath = commandLineRomPath();
    if (!romPath.empty()) {
        const int result = runDirectPlay(instance, romPath);
        CoUninitialize();
        return result;
    }

    RetroRecomp::LauncherWindow launcher;
    if (!launcher.create(instance, showCommand)) {
        MessageBoxW(nullptr, L"Failed to create the launcher window.", L"Retro Recomp",
                    MB_ICONERROR);
        CoUninitialize();
        return 1;
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    return 0;
}
