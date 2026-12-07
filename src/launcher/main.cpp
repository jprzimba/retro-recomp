#include "launcher/launcher_ui.h"
#include "common/log.h"
#include "common/paths.h"
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    SetProcessDPIAware();
    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&icc);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    md::Log::instance().setFile(md::joinPath(md::findProjectRoot(), "build/launcher.log"));
    md::Log::instance().setDebugEnabled(false);
    md::Log::instance().write(md::LogLevel::Info, "Launcher starting");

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
