#include "launcher/launcher_ui.h"
#include "common/log.h"
#include "common/paths.h"
#include "common/game_release.h"
#include "common/resource_ids.h"
#include "recompiler/cache.h"
#include <commdlg.h>
#include <commctrl.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <dwmapi.h>
#ifndef EM_SETBKGNDCOLOR
#define EM_SETBKGNDCOLOR (WM_USER + 67)
#endif
#include <filesystem>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <process.h>

namespace md {
namespace {
constexpr int ID_ROM_EDIT = 1001;
constexpr int ID_BROWSE = 1002;
constexpr int ID_RECOMPILE = 1003;
constexpr int ID_START = 1004;
constexpr int ID_SETTINGS = 1005;
constexpr int ID_CLEAR = 1006;
constexpr int ID_PROGRESS = 1007;
constexpr int ID_LOG = 1008;
constexpr int ID_STATUS = 1009;
inline HMENU idMenu(int id) { return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)); }
constexpr int WM_APP_LOG = WM_APP + 1;
constexpr int WM_APP_PROGRESS = WM_APP + 2;
constexpr int WM_APP_RECOMPILE_DONE = WM_APP + 3;
constexpr int WM_APP_GAME_DONE = WM_APP + 4;

LauncherWindow* g_launcher = nullptr;

struct GameLaunchContext {
    HWND launcher = nullptr;
    std::string exePath;
    std::string workingDirectory;
};

unsigned __stdcall gameThreadProc(void* param) {
    auto* ctx = static_cast<GameLaunchContext*>(param);
    std::string error;
    std::wstring exe = toWide(ctx->exePath);
    std::wstring directory = toWide(ctx->workingDirectory);
    std::wstring command = L"\"" + exe + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
                       nullptr, directory.empty() ? nullptr : directory.c_str(),
                       &si, &pi)) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (code != 0) error = "Game exited with code " + std::to_string(code);
    } else {
        error = "Could not launch " + ctx->exePath;
    }
    PostMessageW(ctx->launcher, WM_APP_GAME_DONE, 0,
                 reinterpret_cast<LPARAM>(new std::string(error)));
    delete ctx;
    return 0;
}

std::wstring w(const std::string& s) { return toWide(s); }
std::string u(const std::wstring& s) { return toUtf8(s); }

// The launcher remembers the last ROM in a small state file so settings.ini
// contains only game settings. The packaged game embeds its ROM and does not
// need this file.
std::string lastRomStatePath() {
    return joinPath(findProjectRoot(), "last_rom.txt");
}

std::string readLastRomPath() {
    std::ifstream f(toWide(lastRomStatePath()));
    if (!f) return {};
    std::string line;
    std::getline(f, line);
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
    return line;
}

void writeLastRomPath(const std::string& path) {
    std::ofstream f(toWide(lastRomStatePath()), std::ios::trunc);
    if (f) f << path << "\n";
}

struct SettingsDialog {
    Settings* settings = nullptr;
    HWND hwnd = nullptr;
    HWND resolution = nullptr;
    HWND volume = nullptr;
    HWND musicVolume = nullptr;
    HWND sfxVolume = nullptr;
    HWND antiAliasing = nullptr;
    HWND bloom = nullptr;
    HWND crt = nullptr;
    HWND sharpen = nullptr;
    HWND fullscreen = nullptr;
    HWND vsync = nullptr;
    HWND integerScale = nullptr;
    HWND wideScreen = nullptr;
    HWND fillWindow = nullptr;
    HWND fps = nullptr;
    HWND audio = nullptr;
    HWND sixButton = nullptr;
    HFONT font = nullptr;
    bool ok = false;
};

HBRUSH g_settingsBackground = nullptr;
HBRUSH g_settingsEditBackground = nullptr;

// Shared owner-draw painting so the modal Settings buttons match the launcher.
void drawDarkButton(const DRAWITEMSTRUCT* dis) {
    bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    COLORREF bg = disabled ? RGB(40, 43, 52) : pressed ? RGB(45, 75, 140) : RGB(34, 39, 52);
    COLORREF fg = disabled ? RGB(110, 115, 128) : RGB(235, 240, 250);
    HBRUSH brush = CreateSolidBrush(bg);
    FillRect(dis->hDC, &dis->rcItem, brush);
    DeleteObject(brush);
    HPEN pen = CreatePen(PS_SOLID, 1, disabled ? RGB(50, 54, 64) : RGB(70, 90, 130));
    HGDIOBJ oldPen = SelectObject(dis->hDC, pen);
    HGDIOBJ oldBrush = SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
    Rectangle(dis->hDC, dis->rcItem.left, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom);
    SelectObject(dis->hDC, oldBrush);
    SelectObject(dis->hDC, oldPen);
    DeleteObject(pen);
    wchar_t text[128]{};
    GetWindowTextW(dis->hwndItem, text, 128);
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(dis->hwndItem, WM_GETFONT, 0, 0));
    HGDIOBJ oldFont = font ? SelectObject(dis->hDC, font) : nullptr;
    SetBkMode(dis->hDC, TRANSPARENT);
    SetTextColor(dis->hDC, fg);
    DrawTextW(dis->hDC, text, -1, const_cast<RECT*>(&dis->rcItem),
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (oldFont) SelectObject(dis->hDC, oldFont);
}

// Reads the live controls into the pending settings. Must be called before the
// dialog window (and its children) is destroyed.
void readSettingsControls(SettingsDialog& dlg) {
    wchar_t buf[32]{};
    int sel = static_cast<int>(SendMessageW(dlg.resolution, CB_GETCURSEL, 0, 0));
    if (sel >= 0) {
        SendMessageW(dlg.resolution, CB_GETLBTEXT, sel, reinterpret_cast<LPARAM>(buf));
        std::string res = u(buf);
        auto x = res.find('x');
        if (x != std::string::npos) {
            dlg.settings->windowWidth = std::atoi(res.substr(0, x).c_str());
            dlg.settings->windowHeight = std::atoi(res.substr(x + 1).c_str());
        }
    }
    buf[0] = 0;
    GetWindowTextW(dlg.volume, buf, 32);
    dlg.settings->volume = std::clamp(static_cast<int>(wcstol(buf, nullptr, 10)), 0, 100) / 100.0f;
    buf[0] = 0;
    GetWindowTextW(dlg.musicVolume, buf, 32);
    dlg.settings->musicVolume = std::clamp(static_cast<int>(wcstol(buf, nullptr, 10)), 0, 100);
    buf[0] = 0;
    GetWindowTextW(dlg.sfxVolume, buf, 32);
    dlg.settings->sfxVolume = std::clamp(static_cast<int>(wcstol(buf, nullptr, 10)), 0, 100);
    int aaSel = static_cast<int>(SendMessageW(dlg.antiAliasing, CB_GETCURSEL, 0, 0));
    dlg.settings->antiAliasing = static_cast<AntiAliasing>(std::clamp(aaSel, 0, 2));
    dlg.settings->bloom = SendMessageW(dlg.bloom, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->crt = SendMessageW(dlg.crt, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->sharpen = SendMessageW(dlg.sharpen, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->fullscreen = SendMessageW(dlg.fullscreen, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->vsync = SendMessageW(dlg.vsync, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->integerScale = SendMessageW(dlg.integerScale, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->wideScreen = SendMessageW(dlg.wideScreen, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->fillWindow = SendMessageW(dlg.fillWindow, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->showFps = SendMessageW(dlg.fps, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->audioEnabled = SendMessageW(dlg.audio, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->sixButton = SendMessageW(dlg.sixButton, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

LRESULT CALLBACK SettingsProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* dlg = reinterpret_cast<SettingsDialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, RGB(218, 224, 238));
        SetBkColor(dc, RGB(24, 27, 36));
        return reinterpret_cast<LRESULT>(g_settingsBackground);
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, RGB(218, 224, 238));
        SetBkColor(dc, RGB(12, 14, 19));
        return reinterpret_cast<LRESULT>(g_settingsEditBackground);
    }
    case WM_CTLCOLORLISTBOX: {
        HDC dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, RGB(218, 224, 238));
        SetBkColor(dc, RGB(12, 14, 19));
        return reinterpret_cast<LRESULT>(g_settingsEditBackground);
    }
    case WM_CTLCOLORBTN: {
        HDC dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, RGB(218, 224, 238));
        SetBkColor(dc, RGB(24, 27, 36));
        return reinterpret_cast<LRESULT>(g_settingsBackground);
    }
    case WM_DRAWITEM: {
        auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if (dis && dis->CtlType == ODT_BUTTON) {
            drawDarkButton(dis);
            return TRUE;
        }
        return FALSE;
    }
    case WM_CREATE: {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        dlg = reinterpret_cast<SettingsDialog*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(dlg));
        dlg->hwnd = hwnd;
        logDebug("Settings: WM_CREATE");
        dlg->font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
        SetWindowTheme(hwnd, L"DarkMode_Explorer", nullptr);
        auto text = [&](const wchar_t* t, int x, int y, int cw, int ch) {
            HWND h = CreateWindowExW(0, L"STATIC", t, WS_CHILD | WS_VISIBLE,
                                     x, y, cw, ch, hwnd, nullptr, nullptr, nullptr);
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
            return h;
        };
        text(L"Resolution", 20, 20, 160, 22);
        dlg->resolution = CreateWindowExW(WS_EX_CLIENTEDGE, WC_COMBOBOXW, L"",
                                          WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                                          180, 18, 180, 200, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(dlg->resolution, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
        SetWindowTheme(dlg->resolution, L"DarkMode_Explorer", nullptr);
        const wchar_t* modes[] = {L"960x540", L"1024x768", L"1280x720", L"1600x900", L"1920x1080"};
        for (auto* m : modes) SendMessageW(dlg->resolution, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m));
        char current[32];
        std::snprintf(current, sizeof current, "%dx%d", dlg->settings->windowWidth, dlg->settings->windowHeight);
        int sel = 2;
        for (int i = 0; i < 5; ++i) {
            wchar_t buf[32];
            SendMessageW(dlg->resolution, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(buf));
            if (u(buf) == current) sel = i;
        }
        SendMessageW(dlg->resolution, CB_SETCURSEL, sel, 0);

        auto volEdit = [&](int y, int value) -> HWND {
            HWND h = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                     WS_CHILD | WS_VISIBLE | ES_NUMBER, 180, y, 80, 24,
                                     hwnd, nullptr, nullptr, nullptr);
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
            SendMessageW(h, EM_SETBKGNDCOLOR, 0, RGB(12, 14, 19));
            wchar_t buf[16];
            swprintf_s(buf, L"%d", value);
            SetWindowTextW(h, buf);
            return h;
        };
        text(L"Master volume (0-100)", 20, 60, 160, 22);
        dlg->volume = volEdit(58, static_cast<int>(dlg->settings->volume * 100.0f));
        text(L"Music volume (0-100)", 20, 94, 160, 22);
        dlg->musicVolume = volEdit(92, dlg->settings->musicVolume);
        text(L"Effects volume (0-100)", 20, 128, 160, 22);
        dlg->sfxVolume = volEdit(126, dlg->settings->sfxVolume);

        text(L"Anti-aliasing", 20, 162, 160, 22);
        dlg->antiAliasing = CreateWindowExW(WS_EX_CLIENTEDGE, WC_COMBOBOXW, L"",
                                            WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                                            180, 160, 180, 160, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(dlg->antiAliasing, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
        SetWindowTheme(dlg->antiAliasing, L"DarkMode_Explorer", nullptr);
        const wchar_t* aaModes[] = {L"Off (pixel sharp)", L"FXAA", L"FXAA + smooth"};
        for (auto* m : aaModes)
            SendMessageW(dlg->antiAliasing, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m));
        SendMessageW(dlg->antiAliasing, CB_SETCURSEL,
                     static_cast<WPARAM>(dlg->settings->antiAliasing), 0);

        auto check = [&](const wchar_t* t, int x, int y, int cw, bool v) {
            HWND h = CreateWindowExW(0, L"BUTTON", t, WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                     x, y, cw, 24, hwnd, nullptr, nullptr, nullptr);
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
            SendMessageW(h, BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0);
            SetWindowTheme(h, L"DarkMode_Explorer", nullptr);
            return h;
        };
        text(L"Effects", 20, 196, 70, 22);
        dlg->bloom = check(L"Bloom", 95, 194, 70, dlg->settings->bloom);
        dlg->crt = check(L"CRT/LCD", 175, 194, 80, dlg->settings->crt);
        dlg->sharpen = check(L"Sharpen (CAS)", 265, 194, 115, dlg->settings->sharpen);
        dlg->fullscreen = check(L"Fullscreen", 20, 228, 260, dlg->settings->fullscreen);
        dlg->vsync = check(L"VSync", 20, 256, 260, dlg->settings->vsync);
        dlg->integerScale = check(L"Integer scaling", 20, 284, 260, dlg->settings->integerScale);
        dlg->wideScreen = check(L"Wide screen (16:9)", 20, 312, 260, dlg->settings->wideScreen);
        dlg->fillWindow = check(L"Fill window (stretch)", 20, 340, 260, dlg->settings->fillWindow);
        dlg->fps = check(L"Show FPS counter", 20, 368, 260, dlg->settings->showFps);
        dlg->audio = check(L"Enable audio", 20, 396, 260, dlg->settings->audioEnabled);
        dlg->sixButton = check(L"Six-button controller", 20, 424, 260, dlg->settings->sixButton);

        HWND okBtn = CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                     150, 464, 100, 30, hwnd, reinterpret_cast<HMENU>(1), nullptr, nullptr);
        HWND cancelBtn = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                         260, 464, 100, 30, hwnd, reinterpret_cast<HMENU>(2), nullptr, nullptr);
        SendMessageW(okBtn, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
        SendMessageW(cancelBtn, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == 1) {
            if (dlg) readSettingsControls(*dlg);
            if (dlg) dlg->ok = true;
            DestroyWindow(hwnd);
        } else if (LOWORD(wp) == 2) {
            DestroyWindow(hwnd);
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

bool showSettings(HINSTANCE instance, HWND owner, Settings& settings) {
    logDebug("Settings: opening");
    if (!g_settingsBackground) g_settingsBackground = CreateSolidBrush(RGB(24, 27, 36));
    if (!g_settingsEditBackground) g_settingsEditBackground = CreateSolidBrush(RGB(12, 14, 19));
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = SettingsProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = g_settingsBackground;
    wc.lpszClassName = L"MDLauncherSettings";
    RegisterClassExW(&wc);

    SettingsDialog dlg;
    dlg.settings = &settings;
    RECT r{0, 0, 400, 518};
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
    HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, L"MDLauncherSettings", L"Settings",
                                WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                                CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                                owner, nullptr, instance, &dlg);
    if (!hwnd) return false;
    logDebug("Settings: window created hwnd=%p", hwnd);
    EnableWindow(owner, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    MSG msg;
    while (IsWindow(hwnd) && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_QUIT) break;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
    return dlg.ok;
}
} // namespace

bool LauncherWindow::create(HINSTANCE instance, int showCommand) {
    instance_ = instance;
    g_launcher = this;
    settings_.load();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"MDRecompilerLauncher";
    wc.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(MD_ICON_LAUNCHER));
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = reinterpret_cast<HICON>(
        LoadImageW(instance_, MAKEINTRESOURCEW(MD_ICON_LAUNCHER), IMAGE_ICON, 16, 16,
                   LR_DEFAULTCOLOR));
    if (!wc.hIconSm) wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int ww = 980, wh = 680;
    hwnd_ = CreateWindowExW(0, L"MDRecompilerLauncher",
                            L"Mega Drive Native Recompiler Launcher",
                            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                            work.left + (work.right - work.left - ww) / 2,
                            work.top + (work.bottom - work.top - wh) / 2,
                            ww, wh, nullptr, nullptr, instance, this);
    if (!hwnd_) return false;

    backgroundBrush_ = CreateSolidBrush(RGB(16, 18, 24));
    panelBrush_ = CreateSolidBrush(RGB(24, 27, 36));
    editBrush_ = CreateSolidBrush(RGB(12, 14, 19));
    titleFont_ = CreateFontW(-30, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI Semibold");
    subtitleFont_ = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    bodyFont_ = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    logFont_ = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           FIXED_PITCH | FF_MODERN, L"Consolas");

    createControls();
    layout();
    // Enable the Windows 11 dark-mode title bar and control theme where available.
    BOOL darkMode = TRUE;
    DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));
    SetWindowTheme(hwnd_, L"DarkMode_Explorer", nullptr);
    SetWindowTheme(romEdit_, L"DarkMode_Explorer", nullptr);
    SetWindowTheme(logEdit_, L"DarkMode_Explorer", nullptr);
    SendMessageW(romEdit_, EM_SETBKGNDCOLOR, 0, RGB(12, 14, 19));
    SendMessageW(logEdit_, EM_SETBKGNDCOLOR, 0, RGB(12, 14, 19));
    for (HWND h : {browse_, recompile_, start_, settingsButton_, clearCache_})
        SetWindowTheme(h, L"DarkMode_Explorer", nullptr);
    ShowWindow(hwnd_, showCommand);
    UpdateWindow(hwnd_);

    Log::instance().setSink([this](LogLevel level, const std::string& line) {
        if (closing_.load()) return;
        auto* copy = new std::string(line);
        PostMessageW(hwnd_, WM_APP_LOG, static_cast<WPARAM>(level), reinterpret_cast<LPARAM>(copy));
    });

    std::string defaultRom;
    const std::string lastRom = readLastRomPath();
    if (!lastRom.empty() && std::filesystem::exists(toWide(lastRom)))
        defaultRom = lastRom;
    else {
        std::string root = findProjectRoot();
        std::string candidate = joinPath(root, "Shinobi III.bin");
        if (std::filesystem::exists(toWide(candidate))) defaultRom = candidate;
    }
    if (!defaultRom.empty()) loadRom(defaultRom);
    else {
        SetWindowTextW(romEdit_, L"Select a Sega Mega Drive ROM (.bin, .md, .gen)");
        SetWindowTextW(info_, L"");
        setStatus("No ROM selected. Place Shinobi III.bin in the project root or browse for a ROM.");
    }
    appendLog("[Launcher] Ready.");
    return true;
}

void LauncherWindow::createControls() {
    auto text = [&](const wchar_t* t, DWORD style = SS_LEFT) {
        return CreateWindowExW(0, L"STATIC", t, WS_CHILD | WS_VISIBLE | style,
                               0, 0, 10, 10, hwnd_, nullptr, instance_, nullptr);
    };
    title_ = text(L"MEGA DRIVE NATIVE RECOMPILER", SS_LEFT);
    subtitle_ = text(L"Motorola 68000 \x2192 x86-64 native recompilation \x2022 Shinobi III", SS_LEFT);
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(titleFont_), TRUE);
    SendMessageW(subtitle_, WM_SETFONT, reinterpret_cast<WPARAM>(subtitleFont_), TRUE);

    romLabel_ = text(L"ROM IMAGE");
    SendMessageW(romLabel_, WM_SETFONT, reinterpret_cast<WPARAM>(subtitleFont_), TRUE);
    romEdit_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                               WS_CHILD | WS_VISIBLE | ES_READONLY | ES_AUTOHSCROLL,
                               0, 0, 10, 10, hwnd_, idMenu(ID_ROM_EDIT), instance_, nullptr);
    browse_ = CreateWindowExW(0, L"BUTTON", L"Browse...", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                              0, 0, 10, 10, hwnd_, idMenu(ID_BROWSE), instance_, nullptr);
    info_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT,
                            0, 0, 10, 10, hwnd_, nullptr, instance_, nullptr);

    recompile_ = CreateWindowExW(0, L"BUTTON", L"Recompile ROM", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                 0, 0, 10, 10, hwnd_, idMenu(ID_RECOMPILE), instance_, nullptr);
    start_ = CreateWindowExW(0, L"BUTTON", L"Start Game", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                             0, 0, 10, 10, hwnd_, idMenu(ID_START), instance_, nullptr);
    settingsButton_ = CreateWindowExW(0, L"BUTTON", L"Settings", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                      0, 0, 10, 10, hwnd_, idMenu(ID_SETTINGS), instance_, nullptr);
    clearCache_ = CreateWindowExW(0, L"BUTTON", L"Clear Cache", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                  0, 0, 10, 10, hwnd_, idMenu(ID_CLEAR), instance_, nullptr);
    progress_ = CreateWindowExW(0, PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE,
                                0, 0, 10, 10, hwnd_, idMenu(ID_PROGRESS), instance_, nullptr);
    SendMessageW(progress_, PBM_SETRANGE32, 0, 100);
    status_ = text(L"", SS_LEFT);
    logEdit_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                               WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | WS_VSCROLL |
                               ES_AUTOVSCROLL | ES_NOHIDESEL,
                               0, 0, 10, 10, hwnd_, idMenu(ID_LOG), instance_, nullptr);

    for (HWND h : {romEdit_, info_, status_, logEdit_})
        SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    SendMessageW(logEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(logFont_), TRUE);
    for (HWND h : {browse_, recompile_, start_, settingsButton_, clearCache_})
        SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    SendMessageW(status_, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    updateButtons();
}

void LauncherWindow::layout() {
    if (!hwnd_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    int wdt = rc.right, hgt = rc.bottom;
    int margin = 28;
    MoveWindow(title_, margin, 18, wdt - margin * 2, 38, TRUE);
    MoveWindow(subtitle_, margin, 56, wdt - margin * 2, 24, TRUE);
    MoveWindow(romLabel_, margin, 92, 200, 20, TRUE);
    MoveWindow(romEdit_, margin, 112, wdt - margin * 2 - 120, 28, TRUE);
    MoveWindow(browse_, wdt - margin - 110, 111, 110, 30, TRUE);
    MoveWindow(info_, margin, 148, wdt - margin * 2, 82, TRUE);
    int buttonY = 238;
    MoveWindow(recompile_, margin, buttonY, 150, 40, TRUE);
    MoveWindow(start_, margin + 162, buttonY, 150, 40, TRUE);
    MoveWindow(settingsButton_, margin + 324, buttonY, 120, 40, TRUE);
    MoveWindow(clearCache_, margin + 456, buttonY, 120, 40, TRUE);
    MoveWindow(progress_, margin, buttonY + 52, wdt - margin * 2, 14, TRUE);
    MoveWindow(status_, margin, buttonY + 72, wdt - margin * 2, 22, TRUE);
    int logTop = buttonY + 104;
    MoveWindow(logEdit_, margin, logTop, wdt - margin * 2, hgt - logTop - 20, TRUE);
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void LauncherWindow::paintChrome(HDC dc) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    FillRect(dc, &rc, backgroundBrush_);
    RECT accent{28, 84, 120, 87};
    HBRUSH accentBrush = CreateSolidBrush(RGB(80, 130, 240));
    FillRect(dc, &accent, accentBrush);
    DeleteObject(accentBrush);
}

void LauncherWindow::updateButtons() {
    EnableWindow(recompile_, romLoaded_ && !working_ && !gameRunning_);
    EnableWindow(start_, compiled_ && !working_ && !gameRunning_);
    EnableWindow(browse_, !working_ && !gameRunning_);
    EnableWindow(settingsButton_, !working_ && !gameRunning_);
    EnableWindow(clearCache_, !working_ && !gameRunning_);
}

void LauncherWindow::setStatus(const std::string& text) {
    statusText_ = text;
    if (status_) SetWindowTextW(status_, w(text).c_str());
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void LauncherWindow::appendLog(const std::string& line) {
    if (!logEdit_) return;
    int len = GetWindowTextLengthW(logEdit_);
    SendMessageW(logEdit_, EM_SETSEL, len, len);
    std::string text = line + "\r\n";
    SendMessageW(logEdit_, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(w(text).c_str()));
    SendMessageW(logEdit_, EM_SCROLLCARET, 0, 0);
}

void LauncherWindow::loadRom(const std::string& path) {
    Rom rom;
    if (!rom.load(path)) {
        romLoaded_ = compiled_ = false;
        SetWindowTextW(romEdit_, w(path).c_str());
        SetWindowTextW(info_, L"Could not read the selected file.");
        setStatus("ROM load failed.");
        updateButtons();
        return;
    }
    rom_ = std::move(rom);
    romLoaded_ = true;
    compiled_ = false;
    report_ = {};
    SetWindowTextW(romEdit_, w(rom_.path).c_str());
    writeLastRomPath(rom_.path);
    updateRomInfo();
    const std::string releaseDir = joinPath(findProjectRoot(), "Release");
    compiled_ = releaseBuildMatches(releaseDir, rom_.path, rom_.sha256);
    updateButtons();
    appendLog("[ROM] Loaded " + rom_.fileName + " (" + std::to_string(rom_.size()) + " bytes)");
    if (!rom_.header.valid)
        appendLog("[ROM] Validation: " + rom_.header.validationMessage);
    else
        appendLog("[ROM] Valid Mega Drive ROM: " + rom_.header.internationalName);
    if (compiled_) {
        appendLog("[Release] Existing build ready: " + releaseExePath(rom_.path, releaseDir));
        setStatus("Ready to play. Start Game is enabled.");
    } else {
        setStatus("ROM loaded. Recompile ROM to create the Release build.");
    }
}

void LauncherWindow::updateRomInfo() {
    std::ostringstream os;
    if (!romLoaded_) { SetWindowTextW(info_, L""); return; }
    os << rom_.header.internationalName << "\r\n";
    os << "System: " << rom_.header.systemName << "   Region: " << rom_.header.region
       << "   Size: " << rom_.size() << " bytes\r\n";
    os << "SHA-256: " << rom_.sha256 << "\r\n";
    char checksum[96];
    std::snprintf(checksum, sizeof checksum,
                  "Header checksum: %04X   Computed: %04X   Reset entry: $%06X",
                  rom_.header.checksum, rom_.checksumComputed, rom_.read32(4));
    os << checksum;
    if (!rom_.header.validationMessage.empty())
        os << "\r\nNote: " << rom_.header.validationMessage;
    SetWindowTextW(info_, w(os.str()).c_str());
}

void LauncherWindow::browseRom() {
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Mega Drive ROMs (*.bin;*.md;*.gen)\0*.bin;*.md;*.gen\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) loadRom(u(file));
}

void LauncherWindow::startRecompile() {
    if (!romLoaded_) { browseRom(); if (!romLoaded_) return; }
    if (working_) return;
    working_ = true;
    compiled_ = false;
    updateButtons();
    SendMessageW(progress_, PBM_SETPOS, 0, 0);
    appendLog("[Recompile] Starting for " + rom_.fileName);
    setStatus("Recompiling...");
    std::string romPath = rom_.path;
    Rom romCopy = rom_;
    std::string cacheDir = joinPath(findProjectRoot(), "cache");
    worker_ = std::thread([this, romCopy, cacheDir]() mutable {
        RecompileReport report = recompileRom(romCopy, cacheDir, [this](const std::string& stage,
                                                                       int pct, const std::string& detail) {
            auto* msg = new std::string(stage + ": " + detail);
            PostMessageW(hwnd_, WM_APP_PROGRESS, static_cast<WPARAM>(pct), reinterpret_cast<LPARAM>(msg));
        });
        auto* result = new RecompileReport(std::move(report));
        PostMessageW(hwnd_, WM_APP_RECOMPILE_DONE, 0, reinterpret_cast<LPARAM>(result));
    });
}

void LauncherWindow::startGame() {
    if (!compiled_ || gameRunning_) return;
    const std::string root = findProjectRoot();
    const std::string releaseDir = joinPath(root, "Release");
    if (!releaseBuildMatches(releaseDir, rom_.path, rom_.sha256)) {
        compiled_ = false;
        updateButtons();
        setStatus("Recompile ROM to create the Release build.");
        return;
    }

    // Apply the current launcher options without requiring a recompilation.
    // The packaged game embeds its ROM; settings.ini contains game options only.
    if (!settings_.save(joinPath(releaseDir, "settings.ini")))
        appendLog("[Release] Could not update settings.ini.");
    std::error_code legacyEc;
    std::filesystem::remove(toWide(joinPath(releaseDir, "game.ini")), legacyEc);

    const std::string exe = releaseExePath(rom_.path, releaseDir);
    working_ = true;
    gameRunning_ = true;
    updateButtons();
    setStatus("Launching game...");
    appendLog("[Game] Launching " + exe);
    ShowWindow(hwnd_, SW_HIDE);
    auto* ctx = new GameLaunchContext{hwnd_, exe, releaseDir};
    gameThread_ = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, gameThreadProc, ctx, 0, nullptr));
    if (!gameThread_) {
        delete ctx;
        gameRunning_ = false;
        working_ = false;
        ShowWindow(hwnd_, SW_SHOW);
        updateButtons();
        setStatus("Could not start the game process.");
    }
}

void LauncherWindow::clearCache() {
    std::string cacheDir = joinPath(findProjectRoot(), "cache");
    int removed = 0;
    std::error_code ec;
    if (std::filesystem::exists(cacheDir)) {
        for (auto& entry : std::filesystem::directory_iterator(cacheDir, ec)) {
            if (entry.path().extension() == ".mdc") {
                std::filesystem::remove(entry.path(), ec);
                ++removed;
            }
        }
    }
    const std::string releaseDir = joinPath(findProjectRoot(), "Release");
    appendLog("[Cache] Removed " + std::to_string(removed) + " cache file(s).");
    compiled_ = releaseBuildMatches(releaseDir, rom_.path, rom_.sha256);
    report_ = {};
    updateButtons();
    setStatus(compiled_ ? "Cache cleared. Release build is still ready."
                        : "Recompilation cache cleared.");
}

void LauncherWindow::openSettings() {
    Settings copy = settings_;
    if (showSettings(instance_, hwnd_, copy)) {
        settings_ = copy;
        settings_.save();
        Log::instance().setDebugEnabled(settings_.debugLogging);
        appendLog("[Settings] Saved.");
    }
}

LRESULT CALLBACK LauncherWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    LauncherWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<LauncherWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<LauncherWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
    if (msg == WM_NCCREATE) self->hwnd_ = hwnd;
    return self->handle(msg, wp, lp);
}

LRESULT LauncherWindow::handle(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd_, &ps);
        paintChrome(dc);
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        mmi->ptMinTrackSize.x = 780;
        mmi->ptMinTrackSize.y = 560;
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wp);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(200, 208, 224));
        return reinterpret_cast<LRESULT>(backgroundBrush_);
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(wp);
        SetBkColor(dc, RGB(12, 14, 19));
        SetTextColor(dc, RGB(210, 218, 235));
        return reinterpret_cast<LRESULT>(editBrush_);
    }
    case WM_DRAWITEM: {
        auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        drawDarkButton(dis);
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_BROWSE: browseRom(); return 0;
        case ID_RECOMPILE: startRecompile(); return 0;
        case ID_START: startGame(); return 0;
        case ID_SETTINGS: openSettings(); return 0;
        case ID_CLEAR: clearCache(); return 0;
        default: return 0;
        }
    case WM_APP_LOG: {
        auto* line = reinterpret_cast<std::string*>(lp);
        if (line) { appendLog(*line); delete line; }
        return 0;
    }
    case WM_APP_PROGRESS: {
        auto* msgText = reinterpret_cast<std::string*>(lp);
        if (msgText) {
            appendLog("[Recompile] " + *msgText + " (" + std::to_string(wp) + "%)");
            delete msgText;
        }
        SendMessageW(progress_, PBM_SETPOS, wp, 0);
        setStatus(wp < 100 ? "Recompiling..." : "Finalizing...");
        return 0;
    }
    case WM_APP_RECOMPILE_DONE: {
        std::unique_ptr<RecompileReport> report(reinterpret_cast<RecompileReport*>(lp));
        if (worker_.joinable()) worker_.join();
        working_ = false;
        if (report) {
            report_ = std::move(*report);
            compiled_ = report_.ok;
            if (compiled_) {
                appendLog("[Recompile] Complete: " + std::to_string(report_.blocksPrecompiled) +
                          " blocks generated, " + std::to_string(report_.blocksFromCache) +
                          " cache hits, " + std::to_string(report_.nativeCodeBytes) + " bytes of x64 code.");
                appendLog("[Recompile] Cache: " + report_.cachePath);

                // Package a self-contained playable folder at <root>/Release.
                const std::string releaseDir = joinPath(findProjectRoot(), "Release");
                const std::string gameExe = joinPath(executableDirectory(), "mdgame.exe");
                settings_.save();
                std::string buildError;
                const bool packaged =
                    writeReleaseBuild(gameExe, releaseDir, rom_.path, rom_.sha256, rom_.data,
                                      report_.cachePath, buildError);
                if (packaged) {
                    settings_.save(joinPath(releaseDir, "settings.ini"));
                    appendLog("[Recompile] Release build: " +
                              releaseExePath(rom_.path, releaseDir));
                } else {
                    appendLog("[Recompile] Release build failed: " + buildError);
                }

                compiled_ = releaseBuildMatches(releaseDir, rom_.path, rom_.sha256);
                if (compiled_)
                    setStatus("Release build ready. Start Game is enabled.");
                else
                    setStatus("Recompiled, but the Release build is not ready: " + buildError);
                SendMessageW(progress_, PBM_SETPOS, 100, 0);
            } else {
                appendLog("[Recompile] FAILED: " + report_.error);
                setStatus("Recompilation failed: " + report_.error);
                SendMessageW(progress_, PBM_SETPOS, 0, 0);
            }
            updateButtons();
        }
        return 0;
    }
    case WM_APP_GAME_DONE: {
        auto* message = reinterpret_cast<std::string*>(lp);
        if (gameThread_) { CloseHandle(gameThread_); gameThread_ = nullptr; }
        ShowWindow(hwnd_, SW_SHOW);
        SetForegroundWindow(hwnd_);
        gameRunning_ = false;
        working_ = false;
        updateButtons();
        if (message && !message->empty()) {
            setStatus("Game ended with an error: " + *message);
            appendLog("[Game] Error: " + *message);
        } else {
            setStatus("Game closed.");
        }
        delete message;
        return 0;
    }
    case WM_CLOSE:
        if (gameRunning_ || working_) {
            if (MessageBoxW(hwnd_, L"A background task is running. Close anyway?",
                            L"Mega Drive Native Recompiler", MB_ICONQUESTION | MB_YESNO) != IDYES)
                return 0;
        }
        closing_.store(true);
        if (worker_.joinable()) worker_.join();
        if (gameThread_) { WaitForSingleObject(gameThread_, 5000); CloseHandle(gameThread_); gameThread_ = nullptr; }
        DestroyWindow(hwnd_);
        return 0;
    case WM_DESTROY:
        Log::instance().setSink({});
        g_launcher = nullptr;
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

} // namespace md



