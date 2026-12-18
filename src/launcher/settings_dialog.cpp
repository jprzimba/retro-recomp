#include "launcher/settings_dialog.h"
#include "common/log.h"
#include "common/paths.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

#ifndef EM_SETBKGNDCOLOR
#define EM_SETBKGNDCOLOR (WM_USER + 67)
#endif

namespace RetroRecomp {
namespace {

std::string u(const std::wstring& s) { return toUtf8(s); }

struct SettingsDialog {
    PresentationSettings* settings = nullptr;
    HWND hwnd = nullptr;
    HWND resolution = nullptr;
    HWND volume = nullptr;
    HWND musicVolume = nullptr;
    HWND sfxVolume = nullptr;
    HWND antiAliasing = nullptr;
    HWND windowMode = nullptr;
    HWND vsync = nullptr;
    HWND integerScale = nullptr;
    HWND wideScreen = nullptr;
    HWND fillWindow = nullptr;
    HWND fps = nullptr;
    HWND audio = nullptr;
    HWND sixButton = nullptr;
    HWND debugLog = nullptr;
    HFONT font = nullptr;
    bool ok = false;
};

HBRUSH g_settingsBackground = nullptr;
HBRUSH g_settingsEditBackground = nullptr;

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
    const WindowMode windowModes[] = {WindowMode::Borderless, WindowMode::Fullscreen,
                                      WindowMode::Window};
    int modeSel = static_cast<int>(SendMessageW(dlg.windowMode, CB_GETCURSEL, 0, 0));
    dlg.settings->windowMode = windowModes[std::clamp(modeSel, 0, 2)];
    dlg.settings->vsync = SendMessageW(dlg.vsync, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->integerScale = SendMessageW(dlg.integerScale, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->wideScreen = SendMessageW(dlg.wideScreen, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->fillWindow = SendMessageW(dlg.fillWindow, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->showFps = SendMessageW(dlg.fps, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->audioEnabled = SendMessageW(dlg.audio, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->sixButton = SendMessageW(dlg.sixButton, BM_GETCHECK, 0, 0) == BST_CHECKED;
    dlg.settings->debugLogging = SendMessageW(dlg.debugLog, BM_GETCHECK, 0, 0) == BST_CHECKED;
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
                                          WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                          180, 18, 180, 200, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(dlg->resolution, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
        SetWindowTheme(dlg->resolution, L"DarkMode_Explorer", nullptr);
        const wchar_t* modes[] = {L"960x540", L"1024x768", L"1280x720", L"1600x900", L"1920x1080"};
        for (auto* m : modes) SendMessageW(dlg->resolution, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m));
        char current[32];
        std::snprintf(current, sizeof current, "%dx%d", dlg->settings->windowWidth, dlg->settings->windowHeight);
        int sel = -1;
        for (int i = 0; i < 5; ++i) {
            wchar_t buf[32];
            SendMessageW(dlg->resolution, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(buf));
            if (u(buf) == current) { sel = i; break; }
        }
        if (sel < 0) {
            wchar_t buf[32]{};
            MultiByteToWideChar(CP_UTF8, 0, current, -1, buf, 32);
            SendMessageW(dlg->resolution, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(buf));
            sel = 5;
        }
        SendMessageW(dlg->resolution, CB_SETCURSEL, sel, 0);

        auto volEdit = [&](int y, int value) -> HWND {
            HWND h = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER, 180, y, 80, 24,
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
                                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                            180, 160, 180, 160, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(dlg->antiAliasing, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
        SetWindowTheme(dlg->antiAliasing, L"DarkMode_Explorer", nullptr);
        const wchar_t* aaModes[] = {L"Off (pixel sharp)", L"FXAA", L"Smooth + sharp"};
        for (auto* m : aaModes)
            SendMessageW(dlg->antiAliasing, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m));
        SendMessageW(dlg->antiAliasing, CB_SETCURSEL,
                     static_cast<WPARAM>(dlg->settings->antiAliasing), 0);

        auto check = [&](const wchar_t* t, int x, int y, int cw, bool v) {
            HWND h = CreateWindowExW(0, L"BUTTON", t, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                     x, y, cw, 24, hwnd, nullptr, nullptr, nullptr);
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
            SendMessageW(h, BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0);
            SetWindowTheme(h, L"DarkMode_Explorer", nullptr);
            return h;
        };
        text(L"Window mode", 20, 196, 160, 22);
        dlg->windowMode = CreateWindowExW(WS_EX_CLIENTEDGE, WC_COMBOBOXW, L"",
                                          WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                          180, 194, 180, 120, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(dlg->windowMode, WM_SETFONT, reinterpret_cast<WPARAM>(dlg->font), TRUE);
        SetWindowTheme(dlg->windowMode, L"DarkMode_Explorer", nullptr);
        const wchar_t* windowModes[] = {L"Borderless", L"Fullscreen", L"Window"};
        for (auto* m : windowModes)
            SendMessageW(dlg->windowMode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m));
        const WindowMode modeOrder[] = {WindowMode::Borderless, WindowMode::Fullscreen,
                                        WindowMode::Window};
        int modeSel = 2;
        for (int i = 0; i < 3; ++i) {
            if (modeOrder[i] == dlg->settings->windowMode) { modeSel = i; break; }
        }
        SendMessageW(dlg->windowMode, CB_SETCURSEL, modeSel, 0);
        dlg->vsync = check(L"VSync", 20, 224, 260, dlg->settings->vsync);
        dlg->integerScale = check(L"Integer scaling", 20, 252, 260, dlg->settings->integerScale);
        dlg->wideScreen = check(L"Wide screen (16:9)", 20, 280, 260, dlg->settings->wideScreen);
        dlg->fillWindow = check(L"Fill window (stretch)", 20, 308, 260, dlg->settings->fillWindow);
        dlg->fps = check(L"Show FPS counter", 20, 336, 260, dlg->settings->showFps);
        dlg->audio = check(L"Enable audio", 20, 364, 260, dlg->settings->audioEnabled);
        dlg->sixButton = check(L"Six-button controller", 20, 392, 260, dlg->settings->sixButton);
        dlg->debugLog = check(L"Debug logging", 20, 420, 260, dlg->settings->debugLogging);

        HWND okBtn = CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                     150, 460, 100, 30, hwnd, reinterpret_cast<HMENU>(1), nullptr, nullptr);
        HWND cancelBtn = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                         260, 460, 100, 30, hwnd, reinterpret_cast<HMENU>(2), nullptr, nullptr);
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

} // namespace

void drawDarkButton(const DRAWITEMSTRUCT* dis) {
    const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    const bool hot = (dis->itemState & ODS_HOTLIGHT) != 0;
    COLORREF top = RGB(52, 60, 80);
    COLORREF bottom = RGB(32, 37, 52);
    COLORREF border = RGB(84, 102, 140);
    if (disabled) {
        top = RGB(44, 47, 56);
        bottom = RGB(34, 37, 45);
        border = RGB(54, 58, 68);
    } else if (pressed) {
        top = RGB(0, 105, 205);
        bottom = RGB(0, 78, 175);
        border = RGB(110, 185, 255);
    } else if (hot) {
        top = RGB(66, 76, 102);
        bottom = RGB(42, 49, 67);
        border = RGB(110, 132, 172);
    }
    const COLORREF fg = disabled ? RGB(110, 115, 128) : RGB(235, 240, 250);
    HDC dc = dis->hDC;
    const RECT rc = dis->rcItem;
    HRGN rgn = CreateRoundRectRgn(rc.left, rc.top, rc.right, rc.bottom, 7, 7);
    SelectClipRgn(dc, rgn);
    const int h = rc.bottom - rc.top;
    const int bands = 16;
    for (int i = 0; i < bands; ++i) {
        const double t = bands == 1 ? 0.0 : static_cast<double>(i) / (bands - 1);
        auto ch = [t](COLORREF a, COLORREF b) {
            return static_cast<int>(GetRValue(a) + (static_cast<int>(GetRValue(b)) - GetRValue(a)) * t + 0.5);
        };
        auto chg = [t](COLORREF a, COLORREF b) {
            return static_cast<int>(GetGValue(a) + (static_cast<int>(GetGValue(b)) - GetGValue(a)) * t + 0.5);
        };
        auto chb = [t](COLORREF a, COLORREF b) {
            return static_cast<int>(GetBValue(a) + (static_cast<int>(GetBValue(b)) - GetBValue(a)) * t + 0.5);
        };
        HBRUSH brush = CreateSolidBrush(RGB(ch(top, bottom), chg(top, bottom), chb(top, bottom)));
        const RECT band{rc.left, rc.top + h * i / bands, rc.right, rc.top + h * (i + 1) / bands};
        FillRect(dc, &band, brush);
        DeleteObject(brush);
    }
    SelectClipRgn(dc, nullptr);
    DeleteObject(rgn);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldPen = SelectObject(dis->hDC, pen);
    HGDIOBJ oldBrush = SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
    RoundRect(dis->hDC, rc.left, rc.top, rc.right, rc.bottom, 7, 7);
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

bool showSettings(HINSTANCE instance, HWND owner, PresentationSettings& settings, const wchar_t* title) {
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
    RECT r{0, 0, 400, 514};
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
    HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, L"MDLauncherSettings", title,
                                WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                                CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                                owner, nullptr, instance, &dlg);
    if (!hwnd) return false;
    logDebug("Settings: window created hwnd=%p", hwnd);
    EnableWindow(owner, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    SetFocus(dlg.resolution);
    MSG msg;
    while (IsWindow(hwnd) && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_QUIT) break;
        // F2 acts as OK: apply/save and close without requiring a mouse click.
        if ((msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) &&
            msg.wParam == VK_F2) {
            readSettingsControls(dlg);
            dlg.ok = true;
            DestroyWindow(hwnd);
            continue;
        }
        // Some controls (notably a dropdown-list ComboBox) claim Tab via
        // WM_GETDLGCODE, so IsDialogMessage would leave focus on them. Move the
        // focus explicitly between WS_TABSTOP controls.
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_TAB) {
            HWND focus = GetFocus();
            HWND next = GetNextDlgTabItem(hwnd, focus,
                                          (GetKeyState(VK_SHIFT) & 0x8000) != 0);
            if (next && next != focus) SetFocus(next);
            continue;
        }
        if (IsDialogMessageW(hwnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
    return dlg.ok;
}

} // namespace RetroRecomp
