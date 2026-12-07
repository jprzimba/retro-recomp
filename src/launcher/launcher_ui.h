#pragma once
#include "launcher/settings.h"
#include "common/rom.h"
#include "recompiler/recompiler.h"
#include <windows.h>
#include <atomic>
#include <memory>
#include <string>
#include <thread>

namespace md {

class LauncherWindow {
public:
    bool create(HINSTANCE instance, int showCommand);
    HWND hwnd() const { return hwnd_; }
    Settings& settings() { return settings_; }
    const Settings& settings() const { return settings_; }

private:
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT, WPARAM, LPARAM);

    void createControls();
    void layout();
    void loadRom(const std::string& path);
    void browseRom();
    void startRecompile();
    void startGame();
    void clearCache();
    void openSettings();
    void appendLog(const std::string& line);
    void updateRomInfo();
    void updateButtons();
    void setStatus(const std::string& text);
    void paintChrome(HDC dc);

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    Settings settings_;
    Rom rom_;
    bool romLoaded_ = false;
    bool compiled_ = false;
    bool working_ = false;
    bool gameRunning_ = false;
    RecompileReport report_;
    std::thread worker_;
    std::atomic<bool> closing_{false};
    HANDLE gameThread_ = nullptr;

    HWND title_ = nullptr;
    HWND subtitle_ = nullptr;
    HWND romLabel_ = nullptr;
    HWND romEdit_ = nullptr;
    HWND browse_ = nullptr;
    HWND info_ = nullptr;
    HWND recompile_ = nullptr;
    HWND start_ = nullptr;
    HWND settingsButton_ = nullptr;
    HWND clearCache_ = nullptr;
    HWND progress_ = nullptr;
    HWND status_ = nullptr;
    HWND logEdit_ = nullptr;

    HFONT titleFont_ = nullptr;
    HFONT subtitleFont_ = nullptr;
    HFONT bodyFont_ = nullptr;
    HFONT logFont_ = nullptr;
    HBRUSH backgroundBrush_ = nullptr;
    HBRUSH panelBrush_ = nullptr;
    HBRUSH editBrush_ = nullptr;
    std::string statusText_;
};

} // namespace md
