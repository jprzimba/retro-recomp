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
                result = md::toUtf8(argv[++i]);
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
    md::Settings settings;
    settings.load();

    std::filesystem::path path(md::toWide(romPath));
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        const std::string root = md::findProjectRoot();
        const std::filesystem::path exeDir(md::toWide(md::executableDirectory()));
        const std::filesystem::path byExe = exeDir / path.filename();
        const std::filesystem::path byRoot = std::filesystem::path(md::toWide(root)) / path.filename();
        if (std::filesystem::exists(byExe, ec)) path = byExe;
        else if (!root.empty() && std::filesystem::exists(byRoot, ec)) path = byRoot;
    }
    if (!std::filesystem::exists(path, ec)) {
        const std::wstring message = L"ROM not found:\n" + path.wstring();
        MessageBoxW(nullptr, message.c_str(), L"Shinobi III - Native Recompiler", MB_ICONERROR);
        return 1;
    }

    const std::string resolvedRom = md::toUtf8(path.wstring());
    md::Log::instance().write(md::LogLevel::Info, "Direct play: " + resolvedRom);
    std::string error;
    const bool ok = md::GameHost::run(instance, resolvedRom, settings, error);
    if (!ok && !error.empty()) {
        MessageBoxW(nullptr, md::toWide(error).c_str(), L"Shinobi III - Native Recompiler",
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

    md::Log::instance().setFile(md::joinPath(md::findProjectRoot(), "build/launcher.log"));
    md::Log::instance().setDebugEnabled(false);
    md::Log::instance().write(md::LogLevel::Info, "Launcher starting");

    // Run the game directly when --play/--rom is supplied.
    std::string romPath = commandLineRomPath();
    if (!romPath.empty()) {
        const int result = runDirectPlay(instance, romPath);
        CoUninitialize();
        return result;
    }

    md::LauncherWindow launcher;
    if (!launcher.create(instance, showCommand)) {
        MessageBoxW(nullptr, L"Failed to create the launcher window.", L"Mega Drive Native Recompiler",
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
