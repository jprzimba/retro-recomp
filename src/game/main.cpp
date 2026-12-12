#include "launcher/game_host.h"
#include "launcher/settings.h"
#include "common/embedded_rom.h"
#include "common/game_release.h"
#include "common/log.h"
#include "common/paths.h"
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <filesystem>
#include <string>

namespace {
std::string ownExecutablePath() {
    wchar_t buf[32768]{};
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(32768));
    return n ? md::toUtf8(buf) : std::string{};
}

int showError(const wchar_t* text) {
    MessageBoxW(nullptr, text, L"Shinobi III - Native Recompiler", MB_ICONERROR);
    return 1;
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 (reinterpret_cast<DPI_AWARENESS_CONTEXT>(-4))
#endif
    if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        SetProcessDPIAware();
    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&icc);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    const std::string exeDir = md::executableDirectory();
    md::Log::instance().setFile(md::joinPath(exeDir, "game.log"));
    md::Log::instance().setDebugEnabled(false);
    md::Log::instance().write(md::LogLevel::Info, "Game starting");

    md::Settings settings;
    settings.load(md::joinPath(exeDir, "settings.ini"));

    // The launcher embeds the ROM in the release executable; the external ROM
    // and game.ini are not required when the trailer is present.
    const md::EmbeddedRom embedded = md::readEmbeddedRom(ownExecutablePath());
    std::string error;
    bool ok = false;
    if (embedded.present) {
        md::Log::instance().write(md::LogLevel::Info,
                                  "Using embedded ROM (" + std::to_string(embedded.data.size()) +
                                      " bytes)");
        ok = md::GameHost::run(instance, std::string(), settings, error, exeDir,
                               &embedded.data, "Shinobi III (embedded)");
    } else {
        std::string romPath = md::readIniValue(md::joinPath(exeDir, "game.ini"), "romPath");
        if (romPath.empty()) {
            CoUninitialize();
            return showError(L"Embedded ROM not found and game.ini has no romPath entry.");
        }
        std::filesystem::path path(md::toWide(romPath));
        if (path.is_relative()) path = std::filesystem::path(md::toWide(exeDir)) / path;
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            CoUninitialize();
            const std::wstring message = L"ROM not found:\n" + path.wstring();
            return showError(message.c_str());
        }
        const std::string romPathStr = md::toUtf8(path.wstring());
        ok = md::GameHost::run(instance, romPathStr, settings, error, exeDir);
    }

    if (!ok && !error.empty()) {
        MessageBoxW(nullptr, md::toWide(error).c_str(), L"Shinobi III - Native Recompiler",
                    MB_ICONERROR);
    }
    CoUninitialize();
    return ok ? 0 : 1;
}
