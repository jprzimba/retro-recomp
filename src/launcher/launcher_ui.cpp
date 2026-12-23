#include "launcher/launcher_ui.h"
#include "launcher/settings_dialog.h"
#include "core/snes/game_id.h"
#include "renderer/input_device.h"
#include "common/sony_pad.h"
#include <xinput.h>
#include "common/log.h"
#include "common/paths.h"
#include "common/archive.h"
#include "core/megadrive/game_release.h"
#include "common/resource_ids.h"
#include "core/megadrive/recompiler/cache.h"
#include "core/snes/cache.h"
#include "core/snes/patches.h"
#include "core/snes/release.h"
#include "core/psx/release.h"
#include "core/psx/recompiler/jit.h"
#include "core/mastersystem/release.h"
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

namespace RetroRecomp {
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
		constexpr int ID_TAB_PLAY = 1010;
		constexpr int ID_TAB_SETTINGS = 1011;
		constexpr int ID_QUEUE_LIST = 1012;
		constexpr int ID_QUEUE_REMOVE = 1013;
		constexpr int ID_QUEUE_CLEAR = 1014;
		constexpr UINT_PTR ID_CAPTURE_TIMER = 2001;
		inline HMENU idMenu(int id) {
			return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id));
		}
		constexpr int WM_APP_LOG = WM_APP + 1;
		constexpr int WM_APP_PROGRESS = WM_APP + 2;
		constexpr int WM_APP_RECOMPILE_DONE = WM_APP + 3;
		constexpr int WM_APP_GAME_DONE = WM_APP + 4;
		constexpr int WM_APP_TASK_PROGRESS = WM_APP + 5;
		constexpr int WM_APP_LOAD_DONE = WM_APP + 6;

		LauncherWindow* g_launcher = nullptr;

		struct GameLaunchContext {
			HWND launcher = nullptr;
			std::string exePath;
			std::string workingDirectory;
			std::string arguments; // optional single quoted argument (ROM path)
		};

		struct TaskProgressMessage {
			int percent = 0;
			std::string status;
		};

		struct PsxLoadResult {
			bool ok = false;
			std::string path;
			std::string detail;
			RetroRecomp::psx::PsxDisc disc;
			std::string error;
		};

		struct PsxCompileResult {
			bool ok = false;
			bool packaged = false;
			std::string cachePath;
			std::string releaseExe;
			std::string error;
		};

		struct SmsCompileResult {
			bool ok = false;
			std::string releaseExe;
			std::string error;
		};

		unsigned __stdcall gameThreadProc(void* param) {
			auto* ctx = static_cast<GameLaunchContext*>(param);
			std::string error;
			std::wstring exe = toWide(ctx->exePath);
			std::wstring directory = toWide(ctx->workingDirectory);
			std::wstring command = L"\"" + exe + L"\"";
			if (!ctx->arguments.empty()) {
				command += L" \"" + toWide(ctx->arguments) + L"\"";
			}
			STARTUPINFOW si {};
			si.cb = sizeof(si);
			PROCESS_INFORMATION pi {};
			if (CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, directory.empty() ? nullptr : directory.c_str(), &si, &pi)) {
				WaitForSingleObject(pi.hProcess, INFINITE);
				DWORD code = 0;
				GetExitCodeProcess(pi.hProcess, &code);
				CloseHandle(pi.hThread);
				CloseHandle(pi.hProcess);
				if (code != 0) {
					error = "Game exited with code " + std::to_string(code);
				}
			} else {
				error = "Could not launch " + ctx->exePath;
			}
			PostMessageW(ctx->launcher, WM_APP_GAME_DONE, 0, reinterpret_cast<LPARAM>(new std::string(error)));
			delete ctx;
			return 0;
		}

		std::wstring w(const std::string &s) {
			return toWide(s);
		}
		std::string u(const std::wstring &s) {
			return toUtf8(s);
		}

		std::string archiveCacheRoot() {
			const std::string root = findProjectRoot();
			return joinPath(root.empty() ? currentDirectory() : root, "build\\archive_cache");
		}

		// The launcher remembers the last ROM in a small state file so settings.ini
		// contains only game settings. The packaged game embeds its ROM and does not
		// need this file.
		std::string lastRomStatePath() {
			return joinPath(findProjectRoot(), "last_rom.txt");
		}

		std::string readLastRomPath() {
			std::ifstream f(toWide(lastRomStatePath()));
			if (!f) {
				return {};
			}
			std::string line;
			std::getline(f, line);
			while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
				line.pop_back();
			}
			return line;
		}

		void writeLastRomPath(const std::string &path) {
			std::ofstream f(toWide(lastRomStatePath()), std::ios::trunc);
			if (f) {
				f << path << "\n";
			}
		}

	} // namespace

	bool LauncherWindow::create(HINSTANCE instance, int showCommand) {
		instance_ = instance;
		g_launcher = this;
		settings_.load();

		WNDCLASSEXW wc {};
		wc.cbSize = sizeof(wc);
		wc.style = CS_HREDRAW | CS_VREDRAW;
		wc.lpfnWndProc = WndProc;
		wc.hInstance = instance;
		wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
		wc.hbrBackground = nullptr;
		wc.lpszClassName = L"RetroRecompLauncher";
		wc.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(RETRO_ICON_LAUNCHER));
		if (!wc.hIcon) {
			wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
		}
		wc.hIconSm = reinterpret_cast<HICON>(
			LoadImageW(instance_, MAKEINTRESOURCEW(RETRO_ICON_LAUNCHER), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR)
		);
		if (!wc.hIconSm) {
			wc.hIconSm = wc.hIcon;
		}
		RegisterClassExW(&wc);

		RECT work {};
		SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
		int ww = 1180, wh = 760;
		hwnd_ = CreateWindowExW(0, L"RetroRecompLauncher", L"Retro Recomp Launcher", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, work.left + (work.right - work.left - ww) / 2, work.top + (work.bottom - work.top - wh) / 2, ww, wh, nullptr, nullptr, instance, this);
		if (!hwnd_) {
			return false;
		}

		backgroundBrush_ = CreateSolidBrush(RGB(16, 18, 24));
		panelBrush_ = CreateSolidBrush(RGB(24, 27, 36));
		editBrush_ = CreateSolidBrush(RGB(12, 14, 19));
		// Scale font sizes to the window DPI so text stays crisp and
		// consistently sized on scaled displays (per-monitor V2 aware).
		const UINT dpi = [this] {
			const UINT d = GetDpiForWindow(hwnd_);
			return d != 0 ? d : 96;
		}();
		auto fontPx = [dpi](int px) { return -MulDiv(px, static_cast<int>(dpi), 96); };
		titleFont_ = CreateFontW(fontPx(30), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI Semibold");
		subtitleFont_ = CreateFontW(fontPx(15), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
		bodyFont_ = CreateFontW(fontPx(15), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
		logFont_ = CreateFontW(fontPx(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
		tabFont_ = CreateFontW(fontPx(17), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI Semibold");

		createControls();
		layout();
		registerSonyRawInput(hwnd_);
		// Enable the Windows 11 dark-mode title bar and control theme where available.
		BOOL darkMode = TRUE;
		DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));
		SetWindowTheme(hwnd_, L"DarkMode_Explorer", nullptr);
		SetWindowTheme(romEdit_, L"DarkMode_Explorer", nullptr);
		SetWindowTheme(logEdit_, L"DarkMode_Explorer", nullptr);
		SendMessageW(romEdit_, EM_SETBKGNDCOLOR, 0, RGB(12, 14, 19));
		SendMessageW(logEdit_, EM_SETBKGNDCOLOR, 0, RGB(12, 14, 19));
		for (HWND h : { browse_, recompile_, start_, settingsButton_, clearCache_ }) {
			SetWindowTheme(h, L"DarkMode_Explorer", nullptr);
		}
		ShowWindow(hwnd_, showCommand);
		UpdateWindow(hwnd_);

		Log::instance().setSink([this](LogLevel level, const std::string &line) {
			if (closing_.load()) {
				return;
			}
			auto* copy = new std::string(line);
			PostMessageW(hwnd_, WM_APP_LOG, static_cast<WPARAM>(level), reinterpret_cast<LPARAM>(copy));
		});

		std::string defaultRom;
		const std::string lastRom = readLastRomPath();
		if (!lastRom.empty() && std::filesystem::exists(toWide(lastRom))) {
			defaultRom = lastRom;
		} else {
			std::string root = findProjectRoot();
			std::string candidate = joinPath(root, "Shinobi III.bin");
			if (std::filesystem::exists(toWide(candidate))) {
				defaultRom = candidate;
			}
		}
		if (!defaultRom.empty()) {
			loadRom(defaultRom);
		} else {
			SetWindowTextW(romEdit_, L"Select a ROM (.bin, .md, .gen, .smd, .smc, .sfc, .swc, .fig, .sms, .zip, .rar, .7z)");
			setStatus("No ROM selected. Place Shinobi III.bin in the project root or browse for a ROM.");
		}
		appendLog("[Launcher] Ready.");
		return true;
	}

	void LauncherWindow::createControls() {
		auto text = [&](const wchar_t* t, DWORD style = SS_LEFT) {
			return CreateWindowExW(0, L"STATIC", t, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, hwnd_, nullptr, instance_, nullptr);
		};
		title_ = text(L"RETRO RECOMP", SS_LEFT);
		subtitle_ = text(L"Retro platforms \x2192 native PC code \x2022 Mega Drive: 68000 \x2192 x86-64 \x2022 SNES: 65C816 \x2192 x86-64 \x2022 PlayStation: MIPS R3000A \x2192 x86-64", SS_LEFT);
		SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(titleFont_), TRUE);
		SendMessageW(subtitle_, WM_SETFONT, reinterpret_cast<WPARAM>(subtitleFont_), TRUE);

		romLabel_ = text(L"ROM IMAGE");
		SendMessageW(romLabel_, WM_SETFONT, reinterpret_cast<WPARAM>(subtitleFont_), TRUE);
		romEdit_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_READONLY | ES_AUTOHSCROLL, 0, 0, 10, 10, hwnd_, idMenu(ID_ROM_EDIT), instance_, nullptr);
		browse_ = CreateWindowExW(0, L"BUTTON", L"Browse...", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 10, 10, hwnd_, idMenu(ID_BROWSE), instance_, nullptr);
		queueList_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY, 0, 0, 10, 10, hwnd_, idMenu(ID_QUEUE_LIST), instance_, nullptr);
		queueRemove_ = CreateWindowExW(0, L"BUTTON", L"Remove", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 10, 10, hwnd_, idMenu(ID_QUEUE_REMOVE), instance_, nullptr);
		queueClear_ = CreateWindowExW(0, L"BUTTON", L"Clear Queue", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 10, 10, hwnd_, idMenu(ID_QUEUE_CLEAR), instance_, nullptr);
		SetWindowTheme(queueList_, L"DarkMode_Explorer", nullptr);
		info_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 10, 10, hwnd_, nullptr, instance_, nullptr);

		recompile_ = CreateWindowExW(0, L"BUTTON", L"Recompile ROM", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 10, 10, hwnd_, idMenu(ID_RECOMPILE), instance_, nullptr);
		start_ = CreateWindowExW(0, L"BUTTON", L"Start Game", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 10, 10, hwnd_, idMenu(ID_START), instance_, nullptr);
		settingsButton_ = CreateWindowExW(0, L"BUTTON", L"Settings", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 10, 10, hwnd_, idMenu(ID_SETTINGS), instance_, nullptr);
		clearCache_ = CreateWindowExW(0, L"BUTTON", L"Clear Cache", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 10, 10, hwnd_, idMenu(ID_CLEAR), instance_, nullptr);
		playTab_ = CreateWindowExW(0, L"BUTTON", L"PLAY", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 10, 10, hwnd_, idMenu(ID_TAB_PLAY), instance_, nullptr);
		settingsTab_ = CreateWindowExW(0, L"BUTTON", L"SETTINGS", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 10, 10, hwnd_, idMenu(ID_TAB_SETTINGS), instance_, nullptr);
		// Hidden: paintChrome draws a custom gradient progress bar at this
		// control's rect and reads the position from it.
		progress_ = CreateWindowExW(0, PROGRESS_CLASSW, L"", WS_CHILD, 0, 0, 10, 10, hwnd_, idMenu(ID_PROGRESS), instance_, nullptr);
		SendMessageW(progress_, PBM_SETRANGE32, 0, 100);
		status_ = text(L"", SS_LEFT);
		logEdit_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL | ES_NOHIDESEL, 0, 0, 10, 10, hwnd_, idMenu(ID_LOG), instance_, nullptr);

		for (HWND h : { romEdit_, info_, status_, logEdit_, queueList_ }) {
			SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
		}
		SendMessageW(logEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(logFont_), TRUE);
		for (HWND h : { browse_, recompile_, start_, settingsButton_, clearCache_, queueRemove_, queueClear_ }) {
			SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
		}
		for (HWND h : { playTab_, settingsTab_ }) {
			SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(tabFont_), TRUE);
		}
		SendMessageW(status_, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
		// These texts are drawn owner-side in paintChrome (see the note
		// there); the STATIC controls stay hidden and are never shown.
		for (HWND h : { title_, subtitle_, romLabel_, info_, status_ }) {
			ShowWindow(h, SW_HIDE);
		}
		updateButtons();
	}

	void LauncherWindow::layout() {
		if (!hwnd_) {
			return;
		}
		RECT rc {};
		GetClientRect(hwnd_, &rc);
		int wdt = rc.right, hgt = rc.bottom;
		int margin = 28;
		MoveWindow(title_, margin, 14, wdt - margin * 2, 36, TRUE);
		MoveWindow(subtitle_, margin, 52, wdt - margin * 2, 22, TRUE);
		MoveWindow(playTab_, margin, 86, 180, 38, TRUE);
		MoveWindow(settingsTab_, margin + 188, 86, 180, 38, TRUE);
		if (activeTab_ == Tab::Play) {
			MoveWindow(romLabel_, margin, 142, 200, 20, TRUE);
			MoveWindow(romEdit_, margin, 162, wdt - margin * 2 - 120, 28, TRUE);
			MoveWindow(browse_, wdt - margin - 110, 161, 110, 30, TRUE);
			MoveWindow(info_, margin, 198, wdt - margin * 2, 82, TRUE);
			int buttonY = 288;
			MoveWindow(recompile_, margin, buttonY, 150, 40, TRUE);
			MoveWindow(start_, margin + 162, buttonY, 150, 40, TRUE);
			MoveWindow(settingsButton_, margin + 324, buttonY, 120, 40, TRUE);
			MoveWindow(clearCache_, margin + 456, buttonY, 120, 40, TRUE);
			MoveWindow(progress_, margin, buttonY + 50, wdt - margin * 2, 18, TRUE);
			MoveWindow(status_, margin, buttonY + 72, wdt - margin * 2, 22, TRUE);
			const int queueY = buttonY + 104;
			MoveWindow(queueList_, margin, queueY, wdt - margin * 2 - 250, 84, TRUE);
			MoveWindow(queueRemove_, wdt - margin - 240, queueY, 110, 32, TRUE);
			MoveWindow(queueClear_, wdt - margin - 120, queueY, 120, 32, TRUE);
			int logTop = queueY + 94;
			MoveWindow(logEdit_, margin, logTop, wdt - margin * 2, hgt - logTop - 20, TRUE);
		}
		InvalidateRect(hwnd_, nullptr, TRUE);
	}

	namespace {
		// Vertical banded gradient fill (top to bottom), the building block for
		// the launcher's layered surfaces. Bands are cheap and avoid depending
		// on alpha blending for the whole client area.
		COLORREF lerpColor(COLORREF a, COLORREF b, double t) {
			auto ch = [t](COLORREF x, COLORREF y) {
				return static_cast<int>(x + (static_cast<int>(y) - static_cast<int>(x)) * t + 0.5);
			};
			return RGB(ch(GetRValue(a), GetRValue(b)), ch(GetGValue(a), GetGValue(b)), ch(GetBValue(a), GetBValue(b)));
		}

		void fillGradient(HDC dc, const RECT &rc, COLORREF top, COLORREF bottom) {
			const int h = rc.bottom - rc.top;
			if (h <= 0) {
				return;
			}
			const int bands = std::min(48, h);
			for (int i = 0; i < bands; ++i) {
				const int y0 = rc.top + h * i / bands;
				const int y1 = rc.top + h * (i + 1) / bands;
				HBRUSH brush = CreateSolidBrush(lerpColor(top, bottom, bands == 1 ? 0.0 : static_cast<double>(i) / (bands - 1)));
				const RECT band { rc.left, y0, rc.right, y1 };
				FillRect(dc, &band, brush);
				DeleteObject(brush);
			}
		}

		void fillRoundGradient(HDC dc, const RECT &rc, COLORREF top, COLORREF bottom, int radius) {
			HRGN rgn = CreateRoundRectRgn(rc.left, rc.top, rc.right, rc.bottom, radius, radius);
			SelectClipRgn(dc, rgn);
			fillGradient(dc, rc, top, bottom);
			SelectClipRgn(dc, nullptr);
			DeleteObject(rgn);
		}

		// Large soft ellipses in dark blue tones over the background gradient,
		// suggesting the blurred artwork backdrop of the reference design.
		void drawGlow(HDC dc, int cx, int cy, int radius, COLORREF glow, COLORREF bg) {
			for (int i = 8; i >= 1; --i) {
				const int r = radius * i / 8;
				const COLORREF c = lerpColor(bg, glow, 0.55 * (1.0 - static_cast<double>(i) / 9.0));
				HBRUSH brush = CreateSolidBrush(c);
				HGDIOBJ oldBrush = SelectObject(dc, brush);
				HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
				Ellipse(dc, cx - r, cy - r * 2 / 3, cx + r, cy + r * 2 / 3);
				SelectObject(dc, oldPen);
				SelectObject(dc, oldBrush);
				DeleteObject(brush);
			}
		}

		// Angled tab shape (slanted right edge) with a vertical gradient, used
		// for the main tabs, the Settings category tabs and the bottom buttons.
		void drawAngledTab(HDC dc, const RECT &rc, bool selected, const wchar_t* text, HFONT font) {
			const int slant = 16;
			POINT pts[4] = { { rc.left, rc.bottom }, { rc.left, rc.top }, { rc.right - slant, rc.top }, { rc.right, rc.bottom } };
			HRGN rgn = CreatePolygonRgn(pts, 4, WINDING);
			SelectClipRgn(dc, rgn);
			if (selected) {
				fillGradient(dc, rc, RGB(28, 145, 255), RGB(0, 98, 210));
			} else {
				fillGradient(dc, rc, RGB(54, 62, 80), RGB(31, 35, 48));
			}
			SelectClipRgn(dc, nullptr);
			DeleteObject(rgn);
			HPEN pen = CreatePen(PS_SOLID, 1, selected ? RGB(125, 195, 255) : RGB(82, 97, 126));
			HGDIOBJ oldPen = SelectObject(dc, pen);
			HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
			Polygon(dc, pts, 4);
			SelectObject(dc, oldBrush);
			SelectObject(dc, oldPen);
			DeleteObject(pen);
			HGDIOBJ oldFont = SelectObject(dc, font);
			SetBkMode(dc, TRANSPARENT);
			SetTextColor(dc, selected ? RGB(255, 255, 255) : RGB(175, 186, 205));
			RECT tr = rc;
			tr.right -= slant / 2;
			DrawTextW(dc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
			SelectObject(dc, oldFont);
		}
	} // namespace

	void LauncherWindow::paintChrome(HDC dc) {
		RECT rc {};
		GetClientRect(hwnd_, &rc);
		const COLORREF bgTop = RGB(27, 33, 50);
		const COLORREF bgBottom = RGB(10, 12, 18);
		fillGradient(dc, rc, bgTop, bgBottom);
		drawGlow(dc, rc.right - 140, 40, 300, RGB(38, 62, 110), bgTop);
		drawGlow(dc, 40, rc.bottom - 30, 230, RGB(26, 36, 64), bgBottom);
		if (activeTab_ == Tab::Settings) {
			paintSettings(dc);
			return;
		}
		// Owner-drawn heading texts (the STATIC controls for these are kept
		// hidden; their themed erase painted white bands over the gradient
		// in interactive rendering).
		{
			SetBkMode(dc, TRANSPARENT);
			HGDIOBJ oldFont = SelectObject(dc, titleFont_);
			SetTextColor(dc, RGB(235, 240, 250));
			RECT titleRect { 28, 14, rc.right - 28, 50 };
			DrawTextW(dc, L"RETRO RECOMP", -1, &titleRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
			SelectObject(dc, oldFont);
			oldFont = SelectObject(dc, subtitleFont_);
			SetTextColor(dc, RGB(170, 182, 205));
			RECT subRect { 28, 52, rc.right - 28, 74 };
			DrawTextW(dc, L"Retro platforms \x2192 native PC code \x2022 Mega Drive: 68000 \x2192 x86-64 \x2022 SNES: 65C816 \x2192 x86-64 \x2022 PlayStation: MIPS R3000A \x2192 x86-64", -1, &subRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
			SelectObject(dc, oldFont);
			oldFont = SelectObject(dc, subtitleFont_);
			SetTextColor(dc, RGB(130, 170, 255));
			RECT labelRect { 28, 142, 228, 162 };
			DrawTextW(dc, L"ROM IMAGE", -1, &labelRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
			SelectObject(dc, oldFont);
			if (!statusText_.empty()) {
				oldFont = SelectObject(dc, bodyFont_);
				SetTextColor(dc, RGB(180, 192, 214));
				RECT statusRect { 28, 360, rc.right - 28, 382 };
				const std::wstring status = w(statusText_);
				DrawTextW(dc, status.c_str(), -1, &statusRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
				SelectObject(dc, oldFont);
			}
		}
		// ROM info card behind the info text.
		if (romLoaded_ || true) {
			RECT card { 28, 198, rc.right - 28, 280 };
			fillRoundGradient(dc, card, RGB(24, 29, 42), RGB(16, 19, 29), 8);
			HPEN pen = CreatePen(PS_SOLID, 1, RGB(52, 64, 92));
			HGDIOBJ oldPen = SelectObject(dc, pen);
			HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
			RoundRect(dc, card.left, card.top, card.right, card.bottom, 8, 8);
			SelectObject(dc, oldBrush);
			SelectObject(dc, oldPen);
			DeleteObject(pen);
		}
		if (!infoText_.empty()) {
			HGDIOBJ oldFont = SelectObject(dc, bodyFont_);
			SetBkMode(dc, TRANSPARENT);
			SetTextColor(dc, RGB(200, 208, 224));
			RECT infoRect { 42, 201, rc.right - 42, 276 };
			const std::wstring info = w(infoText_);
			DrawTextW(dc, info.c_str(), -1, &infoRect, DT_LEFT | DT_TOP | DT_WORDBREAK);
			SelectObject(dc, oldFont);
		}
		// Custom progress bar (the themed progress control is hidden).
		{
			RECT track { 28, 338, rc.right - 28, 356 };
			fillRoundGradient(dc, track, RGB(34, 40, 56), RGB(24, 28, 40), 8);
			const int pos = std::clamp(static_cast<int>(SendMessageW(progress_, PBM_GETPOS, 0, 0)), 0, 100);
			if (pos > 0) {
				RECT fill = track;
				fill.right = track.left + (track.right - track.left) * pos / 100;
				if (fill.right > fill.left + 8) {
					fillGradient(dc, fill, RGB(60, 170, 255), RGB(0, 110, 225));
				}
			}
			HPEN pen = CreatePen(PS_SOLID, 1, RGB(58, 70, 98));
			HGDIOBJ oldPen = SelectObject(dc, pen);
			HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
			RoundRect(dc, track.left, track.top, track.right, track.bottom, 8, 8);
			SelectObject(dc, oldBrush);
			SelectObject(dc, oldPen);
			DeleteObject(pen);
			if (loading_ || working_ || pos > 0) {
				wchar_t pctBuf[16] {};
				std::swprintf(pctBuf, sizeof(pctBuf) / sizeof(pctBuf[0]), L"%d%%", pos);
				HGDIOBJ oldFont = SelectObject(dc, logFont_);
				SetBkMode(dc, TRANSPARENT);
				SetTextColor(dc, RGB(235, 242, 255));
				RECT pctRect = track;
				pctRect.right -= 10;
				DrawTextW(dc, pctBuf, -1, &pctRect, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
				SelectObject(dc, oldFont);
			}
		}
	}

	namespace {
		// Settings rows, modelled on the in-game Extras steppers: one list per
		// category tab (Video / Audio / Controls), a description panel for the
		// selected row, and click/key capture for remappable bindings.
		enum class RowKind {
			WindowMode,
			Resolution,
			Toggle,
			AntiAliasing,
			GraphicsProfile,
			DlssMode,
			Percent,
			BindKeyboard,
			BindXbox,
			BindSony,
			Header,
		};
		enum class ToggleField {
			Vsync,
			IntegerScale,
			WideScreen,
			FillWindow,
			ShowFps,
			DebugLogging,
			AudioEnabled,
			HighQualityAudio,
			BassBoost,
			SixButton,
			ApplySfa2Patches,
		};
		enum class PercentField { Master,
			                      Music,
			                      Sfx };

		struct SettingsRowDef {
			const wchar_t* label;
			const wchar_t* desc;
			RowKind kind;
			int param; // ToggleField / PercentField / PadAction, by kind
			int player = 0; // binding rows only: 0 = Player 1, 1 = Player 2
			u8 bindingPlatform = 0; // binding rows: 0 = Mega Drive, 1 = SNES, 2 = PlayStation, 3 = Master System
		};

		const wchar_t* const kActionLabels[PA_Count] = {
			L"D-Pad Up", L"D-Pad Down", L"D-Pad Left", L"D-Pad Right",
			L"B", L"C", L"A", L"Start", L"Z", L"Y", L"X", L"Mode"
		};

		const wchar_t* const kSnesActionLabels[snes::kSnesActionCount] = {
			L"D-Pad Up", L"D-Pad Down", L"D-Pad Left", L"D-Pad Right",
			L"A", L"B", L"X", L"Y", L"L", L"R", L"Start", L"Select"
		};

		const wchar_t* const kPsxActionLabels[psx::kPsxActionCount] = {
			L"D-Pad Up", L"D-Pad Down", L"D-Pad Left", L"D-Pad Right",
			L"Triangle", L"Circle", L"Cross", L"Square",
			L"L1", L"L2", L"R1", L"R2",
			L"L3", L"R3", L"Start", L"Select"
		};

		const wchar_t* const kSmsActionLabels[mastersystem::kSmsActionCount] = {
			L"D-Pad Up", L"D-Pad Down", L"D-Pad Left", L"D-Pad Right",
			L"Button 1", L"Button 2", L"Pause"
		};

		const std::vector<SettingsRowDef> &settingsRowsForCategory(int category, RomPlatform platform, bool showSfa2Patches) {
			const bool snes = platform == RomPlatform::Snes;
			const bool psx = platform == RomPlatform::Psx;
			const bool sms = platform == RomPlatform::MasterSystem;
			static const std::vector<SettingsRowDef> kVideo = {
				{ L"Window Mode", L"Window: resizable window. Borderless: borderless window at the selected resolution. Fullscreen: exclusive full screen.", RowKind::WindowMode, 0 },
				{ L"Resolution", L"Game window resolution (Window and Borderless modes).", RowKind::Resolution, 0 },
				{ L"VSync", L"Synchronize presentation with the display refresh rate.", RowKind::Toggle, static_cast<int>(ToggleField::Vsync) },
				{ L"Integer Scaling", L"Scale the 320x224 picture by whole pixels for a crisp, undistorted image.", RowKind::Toggle, static_cast<int>(ToggleField::IntegerScale) },
				{ L"Wide Screen", L"Present the picture in a 16:9 frame.", RowKind::Toggle, static_cast<int>(ToggleField::WideScreen) },
				{ L"Fill Window", L"Stretch the picture to fill the window, ignoring aspect ratio.", RowKind::Toggle, static_cast<int>(ToggleField::FillWindow) },
				{ L"Anti-Aliasing", L"Off is pixel-sharp. FXAA softens edges; Smooth+Sharp upscales smoothly and re-sharpens.", RowKind::AntiAliasing, 0 },
				{ L"Graphics Profile", L"Classic preserves the original D3D11 pixel-art path. Enhanced uses the D3D12 scene-relighting path. RTX Remastered uses real DXR ray-traced shadows, ambient occlusion and reflections over the reconstructed 2.5D scene.", RowKind::GraphicsProfile, 0 },
				{ L"DLSS", L"NVIDIA DLSS Super Resolution or DLAA for Enhanced/RTX Remastered (Auto = Quality when supported). Off disables temporal upscaling; Classic ignores this setting.", RowKind::DlssMode, 0 },
				{ L"Show FPS", L"Show the frame rate in the game window title bar.", RowKind::Toggle, static_cast<int>(ToggleField::ShowFps) },
				{ L"Debug Logging", L"Write detailed emulator diagnostics to the log file.", RowKind::Toggle, static_cast<int>(ToggleField::DebugLogging) },
			};
			static const std::vector<SettingsRowDef> kAudio = {
				{ L"Enable Audio", L"Master switch for game audio output.", RowKind::Toggle, static_cast<int>(ToggleField::AudioEnabled) },
				{ L"Master Volume", L"Overall output volume.", RowKind::Percent, static_cast<int>(PercentField::Master) },
				{ L"Music Volume", L"Music channels/voices volume.", RowKind::Percent, static_cast<int>(PercentField::Music) },
				{ L"SFX Volume", L"Effects/sound-effect voices volume.", RowKind::Percent, static_cast<int>(PercentField::Sfx) },
				{ L"High Quality Audio", L"Higher-quality audio rendering (2x oversampled FM on Mega Drive; cubic resampling on SNES).", RowKind::Toggle, static_cast<int>(ToggleField::HighQualityAudio) },
				{ L"Bass Boost", L"A +12 dB low shelf below ~160 Hz on the final mix.", RowKind::Toggle, static_cast<int>(ToggleField::BassBoost) },
			};
			static const std::vector<SettingsRowDef> kAudioSnes = [] {
				std::vector<SettingsRowDef> rows = kAudio;
				rows.push_back({ L"Apply Patches", L"Street Fighter Alpha 2 (USA): shortens the pre-fight SPC700 audio upload pause after ROUND 1 FIGHT! and restores Sodom's name (fixes KATANA). Applied when the game starts; other ROMs are unaffected.", RowKind::Toggle, static_cast<int>(ToggleField::ApplySfa2Patches) });
				return rows;
			}();
			static const std::vector<SettingsRowDef> kControls = [] {
				std::vector<SettingsRowDef> rows;
				rows.push_back({ L"6-Button Pad", L"Enable the 6-button controller protocol (X/Y/Z/Mode actions). Some games require the 3-button protocol.",
				                 RowKind::Toggle, static_cast<int>(ToggleField::SixButton) });
				// One full device section per player. Gamepads are assigned by
				// connection order (first pad = Player 1, second = Player 2),
				// so capturing a Player 2 pad binding means pressing the button
				// on the second connected pad.
				static constexpr const wchar_t* kPlayerHeaders[2][3] = {
					{ L"PLAYER 1 - KEYBOARD", L"PLAYER 1 - XBOX CONTROLLER",
					  L"PLAYER 1 - PLAYSTATION (DUALSHOCK 4 / DUALSENSE)" },
					{ L"PLAYER 2 - KEYBOARD", L"PLAYER 2 - XBOX CONTROLLER",
					  L"PLAYER 2 - PLAYSTATION (DUALSHOCK 4 / DUALSENSE)" }
				};
				for (int player = 0; player < 2; ++player) {
					rows.push_back({ kPlayerHeaders[player][0], L"", RowKind::Header, 0 });
					for (int i = 0; i < PA_Count; ++i) {
						rows.push_back({ kActionLabels[i], L"Click (or press Enter) and press a key. Esc cancels; Backspace/Delete unbinds.",
						                 RowKind::BindKeyboard, i, player });
					}
					rows.push_back({ kPlayerHeaders[player][1], L"", RowKind::Header, 0 });
					for (int i = 0; i < PA_Count; ++i) {
						rows.push_back({ kActionLabels[i], L"Click (or press Enter) and press a button on this player's controller (Player 1: first connected pad, Player 2: second). Esc cancels.",
						                 RowKind::BindXbox, i, player });
					}
					rows.push_back({ kPlayerHeaders[player][2], L"", RowKind::Header, 0 });
					for (int i = 0; i < PA_Count; ++i) {
						rows.push_back({ kActionLabels[i], L"Click (or press Enter) and press a button on this player's PlayStation controller (Player 1: first pad seen, Player 2: second). Esc cancels.",
						                 RowKind::BindSony, i, player });
					}
				}
				return rows;
			}();
			static const std::vector<SettingsRowDef> kControlsSnes = [] {
				std::vector<SettingsRowDef> rows;
				// SNES controls use the separate SnesPadAction set (A/B/X/Y/L/R and
				// Start/Select) and snes* keys, independent from the Mega Drive pad.
				static constexpr const wchar_t* kPlayerHeaders[2][3] = {
					{ L"PLAYER 1 - KEYBOARD", L"PLAYER 1 - XBOX CONTROLLER",
					  L"PLAYER 1 - PLAYSTATION (DUALSHOCK 4 / DUALSENSE)" },
					{ L"PLAYER 2 - KEYBOARD", L"PLAYER 2 - XBOX CONTROLLER",
					  L"PLAYER 2 - PLAYSTATION (DUALSHOCK 4 / DUALSENSE)" }
				};
				for (int player = 0; player < 2; ++player) {
					rows.push_back({ kPlayerHeaders[player][0], L"", RowKind::Header, 0 });
					for (int i = 0; i < snes::kSnesActionCount; ++i) {
						rows.push_back({ kSnesActionLabels[i], L"Click (or press Enter) and press a key. Esc cancels; Backspace/Delete unbinds.",
						                 RowKind::BindKeyboard, i, player, true });
					}
					rows.push_back({ kPlayerHeaders[player][1], L"", RowKind::Header, 0 });
					for (int i = 0; i < snes::kSnesActionCount; ++i) {
						rows.push_back({ kSnesActionLabels[i], L"Click (or press Enter) and press a button on this player's controller (Player 1: first connected pad, Player 2: second). Esc cancels.",
						                 RowKind::BindXbox, i, player, true });
					}
					rows.push_back({ kPlayerHeaders[player][2], L"", RowKind::Header, 0 });
					for (int i = 0; i < snes::kSnesActionCount; ++i) {
						rows.push_back({ kSnesActionLabels[i], L"Click (or press Enter) and press a button on this player's PlayStation controller (Player 1: first pad seen, Player 2: second). Esc cancels.",
						                 RowKind::BindSony, i, player, true });
					}
				}
				return rows;
			}();
			static const std::vector<SettingsRowDef> kControlsSms = [] {
				std::vector<SettingsRowDef> rows;
				static constexpr const wchar_t* kPlayerHeaders[2][3] = {
					{ L"PLAYER 1 - KEYBOARD", L"PLAYER 1 - XBOX CONTROLLER",
					  L"PLAYER 1 - PLAYSTATION (DUALSHOCK 4 / DUALSENSE)" },
					{ L"PLAYER 2 - KEYBOARD", L"PLAYER 2 - XBOX CONTROLLER",
					  L"PLAYER 2 - PLAYSTATION (DUALSHOCK 4 / DUALSENSE)" }
				};
				for (int player = 0; player < 2; ++player) {
					rows.push_back({ kPlayerHeaders[player][0], L"", RowKind::Header, 0 });
					for (int i = 0; i < mastersystem::kSmsActionCount; ++i) {
						rows.push_back({ kSmsActionLabels[i], L"Click (or press Enter) and press a key. Esc cancels; Backspace/Delete unbinds.",
						                 RowKind::BindKeyboard, i, player, 3 });
					}
					rows.push_back({ kPlayerHeaders[player][1], L"", RowKind::Header, 0 });
					for (int i = 0; i < mastersystem::kSmsActionCount; ++i) {
						rows.push_back({ kSmsActionLabels[i], L"Click (or press Enter) and press a button on this player's controller (Player 1: first connected pad, Player 2: second). Esc cancels.",
						                 RowKind::BindXbox, i, player, 3 });
					}
					rows.push_back({ kPlayerHeaders[player][2], L"", RowKind::Header, 0 });
					for (int i = 0; i < mastersystem::kSmsActionCount; ++i) {
						rows.push_back({ kSmsActionLabels[i], L"Click (or press Enter) and press a button on this player's PlayStation controller (Player 1: first pad seen, Player 2: second). Esc cancels.",
						                 RowKind::BindSony, i, player, 3 });
					}
				}
				return rows;
			}();
			static const std::vector<SettingsRowDef> kControlsPsx = [] {
				std::vector<SettingsRowDef> rows;
				static constexpr const wchar_t* kPlayerHeaders[2][3] = {
					{ L"PLAYER 1 - KEYBOARD", L"PLAYER 1 - XBOX CONTROLLER",
					  L"PLAYER 1 - PLAYSTATION (DUALSHOCK 4 / DUALSENSE)" },
					{ L"PLAYER 2 - KEYBOARD", L"PLAYER 2 - XBOX CONTROLLER",
					  L"PLAYER 2 - PLAYSTATION (DUALSHOCK 4 / DUALSENSE)" }
				};
				for (int player = 0; player < 2; ++player) {
					rows.push_back({ kPlayerHeaders[player][0], L"", RowKind::Header, 0 });
					for (int i = 0; i < psx::kPsxActionCount; ++i) {
						rows.push_back({ kPsxActionLabels[i], L"Click (or press Enter) and press a key. Esc cancels; Backspace/Delete unbinds.",
						                 RowKind::BindKeyboard, i, player, 2 });
					}
					rows.push_back({ kPlayerHeaders[player][1], L"", RowKind::Header, 0 });
					for (int i = 0; i < psx::kPsxActionCount; ++i) {
						rows.push_back({ kPsxActionLabels[i], L"Click (or press Enter) and press a button on this player's controller (Player 1: first connected pad, Player 2: second). Esc cancels.",
						                 RowKind::BindXbox, i, player, 2 });
					}
					rows.push_back({ kPlayerHeaders[player][2], L"", RowKind::Header, 0 });
					for (int i = 0; i < psx::kPsxActionCount; ++i) {
						rows.push_back({ kPsxActionLabels[i], L"Click (or press Enter) and press a button on this player's PlayStation controller (Player 1: first pad seen, Player 2: second). Esc cancels.",
						                 RowKind::BindSony, i, player, 2 });
					}
				}
				return rows;
			}();
			if (category == 1) {
				return showSfa2Patches ? kAudioSnes : kAudio;
			}
			if (category == 2) {
				if (psx) {
					return kControlsPsx;
				}
				if (sms) {
					return kControlsSms;
				}
				return snes ? kControlsSnes : kControls;
			}
			return kVideo;
		}

		bool rowSelectable(const SettingsRowDef &row) {
			return row.kind != RowKind::Header;
		}

		std::wstring keyName(int vk) {
			if (vk == 0) {
				return L"\u2014";
			}
			switch (vk) {
				case VK_UP:
					return L"Up Arrow";
				case VK_DOWN:
					return L"Down Arrow";
				case VK_LEFT:
					return L"Left Arrow";
				case VK_RIGHT:
					return L"Right Arrow";
				case VK_RETURN:
					return L"Enter";
				case VK_SPACE:
					return L"Space";
				case VK_ESCAPE:
					return L"Esc";
				case VK_BACK:
					return L"Backspace";
				case VK_DELETE:
					return L"Delete";
				case VK_SHIFT:
					return L"Shift";
				case VK_CONTROL:
					return L"Ctrl";
				case VK_MENU:
					return L"Alt";
				case VK_TAB:
					return L"Tab";
				case VK_HOME:
					return L"Home";
				case VK_END:
					return L"End";
				case VK_PRIOR:
					return L"PgUp";
				case VK_NEXT:
					return L"PgDn";
				case VK_OEM_1:
					return L";";
				case VK_OEM_PLUS:
					return L"=";
				case VK_OEM_COMMA:
					return L",";
				case VK_OEM_MINUS:
					return L"-";
				case VK_OEM_PERIOD:
					return L".";
				case VK_OEM_2:
					return L"/";
				case VK_OEM_3:
					return L"`";
				case VK_OEM_4:
					return L"[";
				case VK_OEM_5:
					return L"\\";
				case VK_OEM_6:
					return L"]";
				case VK_OEM_7:
					return L"'";
				default:
					break;
			}
			if (vk >= '0' && vk <= '9') {
				return std::wstring(1, static_cast<wchar_t>(vk));
			}
			if (vk >= 'A' && vk <= 'Z') {
				return std::wstring(1, static_cast<wchar_t>(vk));
			}
			if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
				return L"Num " + std::to_wstring(vk - VK_NUMPAD0);
			}
			if (vk >= VK_F1 && vk <= VK_F12) {
				return L"F" + std::to_wstring(vk - VK_F1 + 1);
			}
			wchar_t buf[64] {};
			const UINT scan = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
			if (scan && GetKeyNameTextW(static_cast<LONG>(scan) << 16, buf, 64) > 0) {
				return buf;
			}
			return L"VK " + std::to_wstring(vk);
		}

		std::wstring maskNames(u32 mask, const std::pair<u32, const wchar_t*>* table, size_t count) {
			if (mask == 0) {
				return L"\u2014";
			}
			std::wstring out;
			u32 known = 0;
			for (size_t i = 0; i < count; ++i) {
				if (mask & table[i].first) {
					known |= table[i].first;
					if (!out.empty()) {
						out += L" + ";
					}
					out += table[i].second;
				}
			}
			if (const u32 rest = mask & ~known) {
				if (!out.empty()) {
					out += L" + ";
				}
				wchar_t buf[16];
				std::swprintf(buf, 16, L"0x%04X", rest);
				out += buf;
			}
			return out;
		}

		std::wstring xboxMaskName(u16 mask) {
			static constexpr std::pair<u32, const wchar_t*> kNames[] = {
				{ 0x0001, L"D-Up" }, { 0x0002, L"D-Down" }, { 0x0004, L"D-Left" }, { 0x0008, L"D-Right" }, { 0x0010, L"Start" }, { 0x0020, L"Back" }, { 0x0040, L"LS" }, { 0x0080, L"RS" }, { 0x0100, L"LB" }, { 0x0200, L"RB" }, { 0x1000, L"A" }, { 0x2000, L"B" }, { 0x4000, L"X" }, { 0x8000, L"Y" }
			};
			return maskNames(mask, kNames, std::size(kNames));
		}

		std::wstring sonyMaskName(u32 mask) {
			static constexpr std::pair<u32, const wchar_t*> kNames[] = {
				{ SonyDpadUp, L"D-Up" }, { SonyDpadDown, L"D-Down" }, { SonyDpadLeft, L"D-Left" }, { SonyDpadRight, L"D-Right" }, { SonyCross, L"Cross" }, { SonyCircle, L"Circle" }, { SonySquare, L"Square" }, { SonyTriangle, L"Triangle" }, { SonyL1, L"L1" }, { SonyR1, L"R1" }, { SonyL2, L"L2" }, { SonyR2, L"R2" }, { SonyShare, L"Share" }, { SonyOptions, L"Options" }, { SonyPs, L"PS" }, { SonyTouchpad, L"Touchpad" }, { SonyL3, L"L3" }, { SonyR3, L"R3" }, { SonyMute, L"Mute" }
			};
			return maskNames(mask, kNames, std::size(kNames));
		}

		// Shared geometry for the Settings view (paint and hit-testing agree).
		constexpr int kSettingsMargin = 28;
		constexpr int kCategoryY = 138;
		constexpr int kCategoryH = 38;
		constexpr int kListY = 190;
		constexpr int kRowSlotH = 38;
		constexpr int kRowH = 34;

		RECT categoryRect(int clientW, int index) {
			(void)clientW;
			return RECT { kSettingsMargin + index * 176, kCategoryY, kSettingsMargin + index * 176 + 168, kCategoryY + kCategoryH };
		}
		RECT settingsListRect(const RECT &rc) {
			const int w = (rc.right - kSettingsMargin * 2) * 62 / 100;
			return RECT { kSettingsMargin, kListY, kSettingsMargin + w, rc.bottom - 96 };
		}
		RECT settingsDescRect(const RECT &rc) {
			const RECT list = settingsListRect(rc);
			return RECT { list.right + 24, kListY, rc.right - kSettingsMargin, rc.bottom - 96 };
		}
		RECT settingsRowRect(const RECT &rc, int visibleIndex) {
			const RECT list = settingsListRect(rc);
			const int y = list.top + visibleIndex * kRowSlotH;
			return RECT { list.left, y, list.right, y + kRowH };
		}
		RECT settingsBackRect(const RECT &rc) {
			return RECT { rc.right - kSettingsMargin - 120, rc.bottom - 54, rc.right - kSettingsMargin, rc.bottom - 16 };
		}
		RECT settingsResetRect(const RECT &rc) {
			const RECT back = settingsBackRect(rc);
			return RECT { back.left - 220, back.top, back.left - 12, back.bottom };
		}
	} // namespace

	void LauncherWindow::drawTabButton(const DRAWITEMSTRUCT* dis, int tabIndex) {
		const bool selected = (tabIndex == 0 && activeTab_ == Tab::Play) || (tabIndex == 1 && activeTab_ == Tab::Settings);
		drawAngledTab(dis->hDC, dis->rcItem, selected, tabIndex == 0 ? L"PLAY" : L"SETTINGS", tabFont_);
		if (dis->itemState & ODS_FOCUS) {
			RECT focus = dis->rcItem;
			InflateRect(&focus, -4, -4);
			FrameRect(dis->hDC, &focus, reinterpret_cast<HBRUSH>(GetStockObject(GRAY_BRUSH)));
		}
	}

	void LauncherWindow::paintSettings(HDC dc) {
		RECT rc {};
		GetClientRect(hwnd_, &rc);
		// Category tabs.
		static constexpr const wchar_t* kCategories[] = { L"VIDEO", L"AUDIO", L"CONTROLS" };
		for (int i = 0; i < 3; ++i) {
			const RECT cr = categoryRect(rc.right, i);
			drawAngledTab(dc, cr, i == settingsCategory_, kCategories[i], tabFont_);
		}

		const auto &rows = settingsRowsForCategory(settingsCategory_, platformInfo_.platform, sfa2PatchesAvailable());
		const RECT list = settingsListRect(rc);
		const int visible = std::max(1, static_cast<int>(list.bottom - list.top) / kRowSlotH);
		// Draw the visible window of rows.
		for (int v = 0; v < visible; ++v) {
			const int idx = settingsScroll_ + v;
			if (idx >= static_cast<int>(rows.size())) {
				break;
			}
			const SettingsRowDef &row = rows[idx];
			const RECT rr = settingsRowRect(rc, v);
			const bool selected = idx == settingsRow_;
			const bool hovered = idx == hoverRow_;
			if (row.kind == RowKind::Header) {
				HGDIOBJ oldFont = SelectObject(dc, tabFont_);
				SetBkMode(dc, TRANSPARENT);
				SetTextColor(dc, RGB(120, 140, 175));
				RECT tr = rr;
				tr.left += 10;
				DrawTextW(dc, row.label, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
				SelectObject(dc, oldFont);
				continue;
			}
			if (selected) {
				fillRoundGradient(dc, rr, RGB(30, 150, 255), RGB(0, 102, 214), 6);
			} else if (hovered) {
				fillRoundGradient(dc, rr, RGB(56, 64, 84), RGB(40, 46, 62), 6);
			} else {
				fillRoundGradient(dc, rr, RGB(42, 47, 62), RGB(30, 34, 46), 6);
			}
			{
				HPEN pen = CreatePen(PS_SOLID, 1, selected ? RGB(125, 195, 255) : RGB(64, 76, 104));
				HGDIOBJ oldPen = SelectObject(dc, pen);
				HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
				RoundRect(dc, rr.left, rr.top, rr.right, rr.bottom, 6, 6);
				SelectObject(dc, oldBrush);
				SelectObject(dc, oldPen);
				DeleteObject(pen);
			}
			const COLORREF fg = selected ? RGB(255, 255, 255) : RGB(215, 222, 238);
			const COLORREF dimFg = selected ? RGB(190, 220, 255) : RGB(130, 140, 165);
			HGDIOBJ oldFont = SelectObject(dc, bodyFont_);
			SetBkMode(dc, TRANSPARENT);
			RECT labelRect { rr.left + 14, rr.top, rr.left + 300, rr.bottom };
			SetTextColor(dc, fg);
			DrawTextW(dc, row.label, -1, &labelRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
			// Value with stepper arrows on both sides.
			const int arrowL = rr.right - 252;
			const int arrowR = rr.right - 38;
			std::wstring value;
			const bool capturingThis = captureKind_ != CaptureKind::None && idx == settingsRow_;
			if (capturingThis) {
				value = L"Press a key / button...";
			} else {
				value = rowValueText(idx);
			}
			RECT valueRect { arrowL + 30, rr.top, arrowR, rr.bottom };
			SetTextColor(dc, fg);
			DrawTextW(dc, value.c_str(), -1, &valueRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
			const bool isBind = row.kind == RowKind::BindKeyboard || row.kind == RowKind::BindXbox || row.kind == RowKind::BindSony;
			if (!isBind) {
				// Small boxed stepper buttons flanking the value.
				auto arrowBox = [&](int bx, bool right) {
					RECT box { bx, rr.top + 5, bx + 26, rr.bottom - 5 };
					HPEN pen = CreatePen(PS_SOLID, 1, selected ? RGB(170, 215, 255) : RGB(96, 110, 140));
					HGDIOBJ op = SelectObject(dc, pen);
					HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
					RoundRect(dc, box.left, box.top, box.right, box.bottom, 4, 4);
					SelectObject(dc, ob);
					SelectObject(dc, op);
					DeleteObject(pen);
					const int cx = bx + 13;
					const int cy = (rr.top + rr.bottom) / 2;
					POINT pts[3] = { { cx + (right ? -5 : 5), cy - 6 },
						             { cx + (right ? -5 : 5), cy + 6 },
						             { cx + (right ? 5 : -5), cy } };
					HBRUSH ab = CreateSolidBrush(dimFg);
					HGDIOBJ ob2 = SelectObject(dc, ab);
					HGDIOBJ op2 = SelectObject(dc, GetStockObject(NULL_PEN));
					Polygon(dc, pts, 3);
					SelectObject(dc, op2);
					SelectObject(dc, ob2);
					DeleteObject(ab);
				};
				arrowBox(arrowL, false);
				arrowBox(arrowR, true);
				// Option tick marks under the value (count/index by kind).
				int tickCount = 0;
				int tickIndex = -1;
				switch (row.kind) {
					case RowKind::WindowMode:
						tickCount = 3;
						tickIndex = static_cast<int>(settings_.windowMode);
						break;
					case RowKind::AntiAliasing:
						tickCount = 3;
						tickIndex = static_cast<int>(settings_.antiAliasing);
						break;
					case RowKind::GraphicsProfile:
						tickCount = 3;
						tickIndex = static_cast<int>(settings_.graphicsProfile);
						break;
					case RowKind::DlssMode:
						tickCount = 7;
						tickIndex = static_cast<int>(settings_.dlssMode);
						break;
					case RowKind::Toggle: {
						tickCount = 2;
						bool on = false;
						switch (static_cast<ToggleField>(row.param)) {
							case ToggleField::Vsync:
								on = settings_.vsync;
								break;
							case ToggleField::IntegerScale:
								on = settings_.integerScale;
								break;
							case ToggleField::WideScreen:
								on = settings_.wideScreen;
								break;
							case ToggleField::FillWindow:
								on = settings_.fillWindow;
								break;
							case ToggleField::ShowFps:
								on = settings_.showFps;
								break;
							case ToggleField::DebugLogging:
								on = settings_.debugLogging;
								break;
							case ToggleField::AudioEnabled:
								on = settings_.audioEnabled;
								break;
							case ToggleField::HighQualityAudio:
								on = settings_.highQualityAudio;
								break;
							case ToggleField::BassBoost:
								on = settings_.bassBoost;
								break;
							case ToggleField::SixButton:
								on = settings_.sixButton;
								break;
							case ToggleField::ApplySfa2Patches:
								on = settings_.applySfa2Patches;
								break;
						}
						tickIndex = on ? 1 : 0;
						break;
					}
					case RowKind::Resolution:
						tickCount = 5;
						break;
					default:
						break;
				}
				if (tickCount > 0) {
					const int totalW = tickCount * 16 - 6;
					const int cx = (valueRect.left + valueRect.right) / 2;
					for (int t = 0; t < tickCount; ++t) {
						const int x0 = cx - totalW / 2 + t * 16;
						HBRUSH tb = CreateSolidBrush(t == tickIndex ? RGB(255, 255, 255) : dimFg);
						const RECT tick { x0, rr.bottom - 8, x0 + 10, rr.bottom - 6 };
						FillRect(dc, &tick, tb);
						DeleteObject(tb);
					}
				}
			}
			SelectObject(dc, oldFont);
		}
		// Scrollbar thumb (like the reference image's thin white bar).
		if (static_cast<int>(rows.size()) > visible) {
			const int trackX = list.right + 6;
			RECT track { trackX, list.top, trackX + 5, list.bottom };
			HBRUSH tb = CreateSolidBrush(RGB(40, 44, 58));
			FillRect(dc, &track, tb);
			DeleteObject(tb);
			const int thumbH = std::max(24, static_cast<int>(list.bottom - list.top) * visible / static_cast<int>(rows.size()));
			const int maxScroll = static_cast<int>(rows.size()) - visible;
			const int thumbY = list.top + (maxScroll > 0 ? (list.bottom - list.top - thumbH) * settingsScroll_ / maxScroll : 0);
			RECT thumb { trackX, thumbY, trackX + 5, thumbY + thumbH };
			HBRUSH wb = CreateSolidBrush(RGB(230, 235, 245));
			FillRect(dc, &thumb, wb);
			DeleteObject(wb);
		}
		// Description panel for the selected row, on a translucent-style card.
		if (settingsRow_ >= 0 && settingsRow_ < static_cast<int>(rows.size())) {
			const SettingsRowDef &row = rows[settingsRow_];
			const RECT dr = settingsDescRect(rc);
			fillRoundGradient(dc, dr, RGB(26, 32, 48), RGB(16, 20, 30), 10);
			HPEN pen = CreatePen(PS_SOLID, 1, RGB(56, 70, 102));
			HGDIOBJ oldPen = SelectObject(dc, pen);
			HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
			RoundRect(dc, dr.left, dr.top, dr.right, dr.bottom, 10, 10);
			SelectObject(dc, oldBrush);
			SelectObject(dc, oldPen);
			DeleteObject(pen);
			HGDIOBJ oldFont = SelectObject(dc, tabFont_);
			SetBkMode(dc, TRANSPARENT);
			SetTextColor(dc, RGB(110, 185, 255));
			RECT title { dr.left + 18, dr.top + 14, dr.right - 18, dr.top + 40 };
			DrawTextW(dc, row.label, -1, &title, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS);
			SelectObject(dc, oldFont);
			HGDIOBJ oldBody = SelectObject(dc, bodyFont_);
			SetTextColor(dc, RGB(205, 213, 230));
			RECT body { dr.left + 18, dr.top + 48, dr.right - 18, dr.bottom - 14 };
			DrawTextW(dc, row.desc, -1, &body, DT_LEFT | DT_TOP | DT_WORDBREAK);
			SelectObject(dc, oldBody);
		}
		// Bottom-right action buttons (angled, like the reference design).
		drawAngledTab(dc, settingsResetRect(rc), false, L"RESET TO DEFAULT", tabFont_);
		drawAngledTab(dc, settingsBackRect(rc), true, L"BACK", tabFont_);
	}

	void LauncherWindow::commitSettings() {
		settings_.save();
		Log::instance().setDebugEnabled(settings_.debugLogging);
	}

	void LauncherWindow::switchTab(Tab tab) {
		if (activeTab_ == tab) {
			return;
		}
		if (captureKind_ != CaptureKind::None) {
			finishCapture(true);
		}
		activeTab_ = tab;
		const int show = tab == Tab::Play ? SW_SHOW : SW_HIDE;
		for (HWND h : { romEdit_, browse_, recompile_, start_, settingsButton_, clearCache_, logEdit_,
		                queueList_, queueRemove_, queueClear_ }) {
			ShowWindow(h, show);
		}
		if (tab == Tab::Settings) {
			SetFocus(hwnd_);
			settingsSelectRelative(0);
		}
		layout();
		InvalidateRect(playTab_, nullptr, TRUE);
		InvalidateRect(settingsTab_, nullptr, TRUE);
	}

	std::wstring LauncherWindow::rowValueText(int rowIndex) const {
		const SettingsRowDef &row = settingsRowsForCategory(settingsCategory_, platformInfo_.platform, sfa2PatchesAvailable())[rowIndex];
		switch (row.kind) {
			case RowKind::WindowMode: {
				static constexpr const wchar_t* kNames[] = { L"Window", L"Borderless", L"Fullscreen" };
				return kNames[std::clamp(static_cast<int>(settings_.windowMode), 0, 2)];
			}
			case RowKind::Resolution: {
				wchar_t buf[32];
				std::swprintf(buf, 32, L"%d x %d", settings_.windowWidth, settings_.windowHeight);
				return buf;
			}
			case RowKind::Toggle: {
				bool on = false;
				switch (static_cast<ToggleField>(row.param)) {
					case ToggleField::Vsync:
						on = settings_.vsync;
						break;
					case ToggleField::IntegerScale:
						on = settings_.integerScale;
						break;
					case ToggleField::WideScreen:
						on = settings_.wideScreen;
						break;
					case ToggleField::FillWindow:
						on = settings_.fillWindow;
						break;
					case ToggleField::ShowFps:
						on = settings_.showFps;
						break;
					case ToggleField::DebugLogging:
						on = settings_.debugLogging;
						break;
					case ToggleField::AudioEnabled:
						on = settings_.audioEnabled;
						break;
					case ToggleField::HighQualityAudio:
						on = settings_.highQualityAudio;
						break;
					case ToggleField::BassBoost:
						on = settings_.bassBoost;
						break;
					case ToggleField::SixButton:
						on = settings_.sixButton;
						break;
					case ToggleField::ApplySfa2Patches:
						on = settings_.applySfa2Patches;
						break;
				}
				return on ? L"On" : L"Off";
			}
			case RowKind::AntiAliasing: {
				static constexpr const wchar_t* kNames[] = { L"Off", L"FXAA", L"Smooth+Sharp" };
				return kNames[std::clamp(static_cast<int>(settings_.antiAliasing), 0, 2)];
			}
			case RowKind::GraphicsProfile: {
				static constexpr const wchar_t* kNames[] = { L"Classic", L"Enhanced", L"RTX Remastered" };
				return kNames[std::clamp(static_cast<int>(settings_.graphicsProfile), 0, 2)];
			}
			case RowKind::DlssMode: {
				static constexpr const wchar_t* kNames[] = { L"Off", L"Auto", L"Quality", L"Balanced", L"Performance", L"Ultra Performance", L"DLAA" };
				return kNames[std::clamp(static_cast<int>(settings_.dlssMode), 0, 6)];
			}
			case RowKind::Percent: {
				int pct = 0;
				switch (static_cast<PercentField>(row.param)) {
					case PercentField::Master:
						pct = static_cast<int>(std::lround(settings_.volume * 100.0f));
						break;
					case PercentField::Music:
						pct = settings_.musicVolume;
						break;
					case PercentField::Sfx:
						pct = settings_.sfxVolume;
						break;
				}
				return std::to_wstring(std::clamp(pct, 0, 100)) + L"%";
			}
			case RowKind::BindKeyboard:
				if (row.bindingPlatform == 3) {
					return keyName(settings_.smsPlayerBindings[row.player].keyboardVk[row.param]);
				}
				if (row.bindingPlatform == 2) {
					return keyName(settings_.psxPlayerBindings[row.player].keyboardVk[row.param]);
				}
				if (row.bindingPlatform == 1) {
					return keyName(settings_.snesPlayerBindings[row.player].keyboardVk[row.param]);
				}
				return keyName(settings_.playerBindings[row.player].keyboardVk[row.param]);
			case RowKind::BindXbox:
				if (row.bindingPlatform == 3) {
					return xboxMaskName(settings_.smsPlayerBindings[row.player].xinputMask[row.param]);
				}
				if (row.bindingPlatform == 2) {
					return xboxMaskName(settings_.psxPlayerBindings[row.player].xinputMask[row.param]);
				}
				if (row.bindingPlatform == 1) {
					return xboxMaskName(settings_.snesPlayerBindings[row.player].xinputMask[row.param]);
				}
				return xboxMaskName(settings_.playerBindings[row.player].xinputMask[row.param]);
			case RowKind::BindSony:
				if (row.bindingPlatform == 3) {
					return sonyMaskName(settings_.smsPlayerBindings[row.player].sonyMask[row.param]);
				}
				if (row.bindingPlatform == 2) {
					return sonyMaskName(settings_.psxPlayerBindings[row.player].sonyMask[row.param]);
				}
				if (row.bindingPlatform == 1) {
					return sonyMaskName(settings_.snesPlayerBindings[row.player].sonyMask[row.param]);
				}
				return sonyMaskName(settings_.playerBindings[row.player].sonyMask[row.param]);
			case RowKind::Header:
				return L"";
		}
		return L"";
	}

	void LauncherWindow::settingsAdjustSelected(int delta) {
		const auto &rows = settingsRowsForCategory(settingsCategory_, platformInfo_.platform, sfa2PatchesAvailable());
		if (settingsRow_ < 0 || settingsRow_ >= static_cast<int>(rows.size())) {
			return;
		}
		const SettingsRowDef &row = rows[settingsRow_];
		const int step = delta > 0 ? 1 : -1;
		switch (row.kind) {
			case RowKind::Header:
				return;
			case RowKind::BindKeyboard:
				startCapture(CaptureKind::Keyboard);
				return;
			case RowKind::BindXbox:
				startCapture(CaptureKind::Xbox);
				return;
			case RowKind::BindSony:
				startCapture(CaptureKind::Sony);
				return;
			case RowKind::WindowMode: {
				int v = (static_cast<int>(settings_.windowMode) + step + 3) % 3;
				settings_.windowMode = static_cast<WindowMode>(v);
				break;
			}
			case RowKind::AntiAliasing: {
				int v = (static_cast<int>(settings_.antiAliasing) + step + 3) % 3;
				settings_.antiAliasing = static_cast<AntiAliasing>(v);
				break;
			}
			case RowKind::GraphicsProfile: {
				int v = (static_cast<int>(settings_.graphicsProfile) + step + 3) % 3;
				settings_.graphicsProfile = static_cast<GraphicsProfile>(v);
				break;
			}
			case RowKind::DlssMode: {
				int v = (static_cast<int>(settings_.dlssMode) + step + 7) % 7;
				settings_.dlssMode = static_cast<DlssMode>(v);
				break;
			}
			case RowKind::Resolution: {
				static constexpr std::pair<int, int> kPresets[] = {
					{ 960, 540 }, { 1024, 768 }, { 1280, 720 }, { 1600, 900 }, { 1920, 1080 }
				};
				std::vector<std::pair<int, int>> options(std::begin(kPresets), std::end(kPresets));
				const std::pair<int, int> current { settings_.windowWidth, settings_.windowHeight };
				int index = -1;
				for (int i = 0; i < static_cast<int>(options.size()); ++i) {
					if (options[i] == current) {
						index = i;
					}
				}
				if (index < 0) {
					index = 0;
					while (index < static_cast<int>(options.size()) && options[index].first < current.first) {
						++index;
					}
					options.insert(options.begin() + index, current);
				}
				index = (index + step + static_cast<int>(options.size())) % static_cast<int>(options.size());
				settings_.windowWidth = options[index].first;
				settings_.windowHeight = options[index].second;
				break;
			}
			case RowKind::Toggle: {
				auto flip = [](bool &b) { b = !b; };
				switch (static_cast<ToggleField>(row.param)) {
					case ToggleField::Vsync:
						flip(settings_.vsync);
						break;
					case ToggleField::IntegerScale:
						flip(settings_.integerScale);
						break;
					case ToggleField::WideScreen:
						flip(settings_.wideScreen);
						break;
					case ToggleField::FillWindow:
						flip(settings_.fillWindow);
						break;
					case ToggleField::ShowFps:
						flip(settings_.showFps);
						break;
					case ToggleField::DebugLogging:
						flip(settings_.debugLogging);
						break;
					case ToggleField::AudioEnabled:
						flip(settings_.audioEnabled);
						break;
					case ToggleField::HighQualityAudio:
						flip(settings_.highQualityAudio);
						break;
					case ToggleField::BassBoost:
						flip(settings_.bassBoost);
						break;
					case ToggleField::SixButton:
						flip(settings_.sixButton);
						break;
					case ToggleField::ApplySfa2Patches:
						flip(settings_.applySfa2Patches);
						break;
				}
				break;
			}
			case RowKind::Percent: {
				switch (static_cast<PercentField>(row.param)) {
					case PercentField::Master: {
						int pct = std::clamp(static_cast<int>(std::lround(settings_.volume * 100.0f)) + step * 5, 0, 100);
						settings_.volume = static_cast<float>(pct) / 100.0f;
						break;
					}
					case PercentField::Music:
						settings_.musicVolume = std::clamp(settings_.musicVolume + step * 5, 0, 100);
						break;
					case PercentField::Sfx:
						settings_.sfxVolume = std::clamp(settings_.sfxVolume + step * 5, 0, 100);
						break;
				}
				break;
			}
		}
		commitSettings();
		InvalidateRect(hwnd_, nullptr, TRUE);
	}

	bool LauncherWindow::sfa2PatchesAvailable() const {
		return platformInfo_.platform == RomPlatform::Snes && !snesRom_.sha256.empty() && snesRom_.sha256 == snes::kSfa2UsaSha256;
	}

	void LauncherWindow::settingsSelectRelative(int delta) {
		const auto &rows = settingsRowsForCategory(settingsCategory_, platformInfo_.platform, sfa2PatchesAvailable());
		if (rows.empty()) {
			return;
		}
		const int n = static_cast<int>(rows.size());
		int idx = std::clamp(settingsRow_, 0, n - 1);
		if (delta != 0) {
			int next = idx;
			for (int tries = 0; tries < n; ++tries) {
				next = (next + (delta > 0 ? 1 : -1) + n) % n;
				if (rowSelectable(rows[next])) {
					break;
				}
			}
			idx = next;
		} else if (!rowSelectable(rows[idx])) {
			for (int t = 0; t < n; ++t) {
				idx = (idx + 1) % n;
				if (rowSelectable(rows[idx])) {
					break;
				}
			}
		}
		settingsRow_ = idx;
		RECT rc {};
		GetClientRect(hwnd_, &rc);
		const RECT list = settingsListRect(rc);
		const int visible = std::max(1, static_cast<int>(list.bottom - list.top) / kRowSlotH);
		if (settingsRow_ < settingsScroll_) {
			settingsScroll_ = settingsRow_;
		}
		if (settingsRow_ >= settingsScroll_ + visible) {
			settingsScroll_ = settingsRow_ - visible + 1;
		}
		settingsScroll_ = std::clamp(settingsScroll_, 0, std::max(0, n - visible));
	}

	namespace {
		// The XInput pad assigned to a player slot follows connection order
		// (first connected pad = Player 1, second = Player 2), matching
		// pollGameInput; a lone pad on user index 2 still counts as the first.
		bool assignedXboxState(int player, XINPUT_STATE &out) {
			int slot = 0;
			for (DWORD user = 0; user < XUSER_MAX_COUNT; ++user) {
				XINPUT_STATE xi {};
				if (XInputGetState(user, &xi) != ERROR_SUCCESS) {
					continue;
				}
				if (slot++ == player) {
					out = xi;
					return true;
				}
			}
			return false;
		}
	} // namespace

	void LauncherWindow::startCapture(CaptureKind kind) {
		const auto &rows = settingsRowsForCategory(settingsCategory_, platformInfo_.platform, sfa2PatchesAvailable());
		if (settingsRow_ < 0 || settingsRow_ >= static_cast<int>(rows.size())) {
			return;
		}
		captureKind_ = kind;
		captureAction_ = rows[settingsRow_].param;
		capturePlayer_ = rows[settingsRow_].player;
		captureSnes_ = rows[settingsRow_].bindingPlatform == 1;
		capturePsx_ = rows[settingsRow_].bindingPlatform == 2;
		captureSms_ = rows[settingsRow_].bindingPlatform == 3;
		auto xinputButtons = [](const XINPUT_STATE &xi) {
			u16 buttons = xi.Gamepad.wButtons;
			if (xi.Gamepad.bLeftTrigger > 30) {
				buttons = static_cast<u16>(buttons | 0x0400);
			}
			if (xi.Gamepad.bRightTrigger > 30) {
				buttons = static_cast<u16>(buttons | 0x0800);
			}
			return buttons;
		};
		if (kind == CaptureKind::Xbox) {
			XINPUT_STATE xi {};
			captureBaselineX_ = assignedXboxState(capturePlayer_, xi) ? xinputButtons(xi) : 0;
		} else if (kind == CaptureKind::Sony) {
			captureBaselineSony_ = pollSonyAbstract(capturePlayer_);
		}
		SetTimer(hwnd_, ID_CAPTURE_TIMER, 50, nullptr);
		SetFocus(hwnd_);
		InvalidateRect(hwnd_, nullptr, TRUE);
	}

	void LauncherWindow::finishCapture(bool cancelled) {
		(void)cancelled;
		captureKind_ = CaptureKind::None;
		captureAction_ = -1;
		capturePlayer_ = 0;
		captureSnes_ = false;
		capturePsx_ = false;
		captureSms_ = false;
		KillTimer(hwnd_, ID_CAPTURE_TIMER);
		InvalidateRect(hwnd_, nullptr, TRUE);
	}

	void LauncherWindow::pollCapturePads() {
		if (captureKind_ == CaptureKind::Xbox && captureAction_ >= 0) {
			XINPUT_STATE xi {};
			if (!assignedXboxState(capturePlayer_, xi)) {
				return;
			}
			u16 buttons = xi.Gamepad.wButtons;
			if (xi.Gamepad.bLeftTrigger > 30) {
				buttons = static_cast<u16>(buttons | 0x0400);
			}
			if (xi.Gamepad.bRightTrigger > 30) {
				buttons = static_cast<u16>(buttons | 0x0800);
			}
			const u16 diff = static_cast<u16>(buttons & ~captureBaselineX_);
			if (diff) {
				if (captureSms_) {
					settings_.smsPlayerBindings[capturePlayer_].xinputMask[captureAction_] = diff;
				} else if (capturePsx_) {
					settings_.psxPlayerBindings[capturePlayer_].xinputMask[captureAction_] = diff;
				} else if (captureSnes_) {
					settings_.snesPlayerBindings[capturePlayer_].xinputMask[captureAction_] = diff;
				} else {
					settings_.playerBindings[capturePlayer_].xinputMask[captureAction_] = diff;
				}
				commitSettings();
				finishCapture(false);
			}
		} else if (captureKind_ == CaptureKind::Sony && captureAction_ >= 0) {
			const u32 diff = pollSonyAbstract(capturePlayer_) & ~captureBaselineSony_;
			if (diff) {
				if (captureSms_) {
					settings_.smsPlayerBindings[capturePlayer_].sonyMask[captureAction_] = diff;
				} else if (capturePsx_) {
					settings_.psxPlayerBindings[capturePlayer_].sonyMask[captureAction_] = diff;
				} else if (captureSnes_) {
					settings_.snesPlayerBindings[capturePlayer_].sonyMask[captureAction_] = diff;
				} else {
					settings_.playerBindings[capturePlayer_].sonyMask[captureAction_] = diff;
				}
				commitSettings();
				finishCapture(false);
			}
		}
	}

	void LauncherWindow::settingsKeyInput(WPARAM vk) {
		if (captureKind_ == CaptureKind::Keyboard) {
			if (vk == VK_ESCAPE) {
				finishCapture(true);
			} else if (vk == VK_BACK || vk == VK_DELETE) {
				if (captureSms_) {
					settings_.smsPlayerBindings[capturePlayer_].keyboardVk[captureAction_] = 0;
				} else if (capturePsx_) {
					settings_.psxPlayerBindings[capturePlayer_].keyboardVk[captureAction_] = 0;
				} else if (captureSnes_) {
					settings_.snesPlayerBindings[capturePlayer_].keyboardVk[captureAction_] = 0;
				} else {
					settings_.playerBindings[capturePlayer_].keyboardVk[captureAction_] = 0;
				}
				commitSettings();
				finishCapture(false);
			} else if (vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU && vk != VK_LWIN && vk != VK_RWIN) {
				if (captureSms_) {
					settings_.smsPlayerBindings[capturePlayer_].keyboardVk[captureAction_] = static_cast<int>(vk);
				} else if (capturePsx_) {
					settings_.psxPlayerBindings[capturePlayer_].keyboardVk[captureAction_] = static_cast<int>(vk);
				} else if (captureSnes_) {
					settings_.snesPlayerBindings[capturePlayer_].keyboardVk[captureAction_] = static_cast<int>(vk);
				} else {
					settings_.playerBindings[capturePlayer_].keyboardVk[captureAction_] = static_cast<int>(vk);
				}
				commitSettings();
				finishCapture(false);
			}
			return;
		}
		if (captureKind_ != CaptureKind::None) {
			if (vk == VK_ESCAPE) {
				finishCapture(true);
			}
			return;
		}
		switch (vk) {
			case VK_UP:
				settingsSelectRelative(-1);
				break;
			case VK_DOWN:
				settingsSelectRelative(1);
				break;
			case VK_LEFT:
				settingsAdjustSelected(-1);
				return;
			case VK_RIGHT:
				settingsAdjustSelected(1);
				return;
			case VK_RETURN:
				settingsAdjustSelected(1);
				return;
			case VK_ESCAPE:
				switchTab(Tab::Play);
				return;
			default:
				return;
		}
		InvalidateRect(hwnd_, nullptr, TRUE);
	}

	void LauncherWindow::updateButtons() {
		const bool hasQueued = firstQueuedIndex() >= 0;
		EnableWindow(recompile_, (romLoaded_ || hasQueued) && !loading_ && !working_ && !gameRunning_);
		EnableWindow(start_, compiled_ && !loading_ && !working_ && !gameRunning_);
		EnableWindow(browse_, !loading_ && !working_ && !gameRunning_);
		EnableWindow(settingsButton_, !loading_ && !working_ && !gameRunning_);
		EnableWindow(clearCache_, !loading_ && !working_ && !gameRunning_);
		EnableWindow(queueList_, !loading_ && !working_ && !gameRunning_);
		const int sel = queueList_ ? static_cast<int>(SendMessageW(queueList_, LB_GETCURSEL, 0, 0)) : -1;
		EnableWindow(queueRemove_, !loading_ && !working_ && !gameRunning_ && sel >= 0);
		EnableWindow(queueClear_, !loading_ && !working_ && !gameRunning_ && !queue_.empty());
	}

	void LauncherWindow::setStatus(const std::string &text) {
		statusText_ = text;
		if (hwnd_) {
			InvalidateRect(hwnd_, nullptr, TRUE);
		}
	}

	void LauncherWindow::appendLog(const std::string &line) {
		if (!logEdit_) {
			return;
		}
		int len = GetWindowTextLengthW(logEdit_);
		SendMessageW(logEdit_, EM_SETSEL, len, len);
		std::string text = line + "\r\n";
		SendMessageW(logEdit_, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(w(text).c_str()));
		SendMessageW(logEdit_, EM_SCROLLCARET, 0, 0);
	}

	void LauncherWindow::setTaskProgress(int percent, const std::string &status) {
		const int pct = std::clamp(percent, 0, 100);
		if (progress_) {
			SendMessageW(progress_, PBM_SETPOS, static_cast<WPARAM>(pct), 0);
		}
		statusText_ = status + " (" + std::to_string(pct) + "%)";
		if (hwnd_) {
			InvalidateRect(hwnd_, nullptr, TRUE);
		}
	}

	void LauncherWindow::loadPsxDiscAsync(const std::string &path, const std::string &detail) {
		if (loadWorker_.joinable()) {
			loadWorker_.join();
		}
		loading_ = true;
		romLoaded_ = false;
		compiled_ = false;
		report_ = {};
		snesReport_ = {};
		SetWindowTextW(romEdit_, w(path).c_str());
		infoText_ = "Loading PlayStation disc image...";
		updateButtons();
		setTaskProgress(0, "Loading PlayStation disc image");
		appendLog("[ROM] Loading PlayStation disc: " + std::filesystem::path(toWide(path)).filename().string() + " ...");
		loadWorker_ = std::thread([this, path, detail]() {
			RetroRecomp::psx::PsxDisc disc;
			auto lastPct = std::make_shared<int>(-1);
			const bool ok = disc.load(path, [this, lastPct](u64 done, u64 total) {
				const int pct = total ? static_cast<int>((done * 100) / total) : 0;
				if (pct == *lastPct || closing_.load()) {
					return;
				}
				*lastPct = pct;
				auto* msg = new TaskProgressMessage { pct, "Loading PlayStation disc (SHA-256)" };
				PostMessageW(hwnd_, WM_APP_TASK_PROGRESS, 0, reinterpret_cast<LPARAM>(msg));
			});
			auto* result = new PsxLoadResult;
			result->ok = ok;
			result->path = path;
			result->detail = detail;
			result->disc = std::move(disc);
			result->error = result->disc.info.validationMessage;
			PostMessageW(hwnd_, WM_APP_LOAD_DONE, ok ? 1 : 0, reinterpret_cast<LPARAM>(result));
		});
	}

	void LauncherWindow::finishPsxDiscLoad(bool ok, const std::string &path, const std::string &detail, const RetroRecomp::psx::PsxDisc &disc, const std::string &error) {
		if (!ok) {
			romLoaded_ = compiled_ = false;
			SetWindowTextW(romEdit_, w(path).c_str());
			infoText_ = "PlayStation disc image could not be loaded: " + (error.empty() ? disc.info.validationMessage : error);
			setStatus("PSX disc load failed.");
			appendLog("[ROM] PlayStation disc load failed: " + infoText_);
			if (progress_) {
				SendMessageW(progress_, PBM_SETPOS, 0, 0);
			}
			updateButtons();
			return;
		}
		psxDisc_ = disc;
		snesRom_ = RetroRecomp::snes::SnesRom {};
		rom_ = Rom {};
		rom_.path = path;
		rom_.fileName = std::filesystem::path(toWide(path)).filename().string();
		platformInfo_.platform = RomPlatform::Psx;
		platformInfo_.consoleName = "Sony PlayStation";
		platformInfo_.detail = detail.empty() ? "PLAYSTATION ISO9660 volume" : detail;
		romLoaded_ = true;
		report_ = {};
		snesReport_ = {};
		SetWindowTextW(romEdit_, w(rom_.path).c_str());
		writeLastRomPath(rom_.path);
		updateRomInfo();
		const std::string releaseDir = joinPath(findProjectRoot(), "ReleasePSX");
		compiled_ = RetroRecomp::psx::psxReleaseBuildMatches(releaseDir, rom_.path, psxDisc_.sha256);
		updateButtons();
		appendLog("[ROM] Loaded " + rom_.fileName + " (" + std::to_string(psxDisc_.info.fileSize) + " bytes)");
		appendLog("[ROM] Console identified: " + platformInfo_.consoleName + " - " + platformInfo_.detail);
		appendLog("[ROM] PSX disc: " + psxDisc_.info.volumeId + " (" + psxDisc_.info.region + "), boot " + psxDisc_.info.bootFile + ", entry $" + [&] { char b[16]; std::snprintf(b, sizeof b, "%08X", psxDisc_.info.entryPc); return std::string(b); }());
		if (compiled_) {
			appendLog("[Release] Existing PSX build ready: " + RetroRecomp::psx::psxReleaseExePath(rom_.path, releaseDir));
			setStatus("Ready to play. Start Game is enabled.");
		} else {
			setStatus("PlayStation disc loaded. Recompile disc to create the ReleasePSX build (a 512 KiB BIOS is required at runtime).");
		}
		if (progress_) {
			SendMessageW(progress_, PBM_SETPOS, 100, 0);
		}
		InvalidateRect(hwnd_, nullptr, TRUE);
	}

	void LauncherWindow::loadRom(const std::string &path) {
		if (RetroRecomp::isArchivePath(path)) {
			std::vector<std::string> files;
			std::string cacheDir;
			std::string error;
			if (!RetroRecomp::extractArchiveCached(path, archiveCacheRoot(), files, cacheDir, error)) {
				romLoaded_ = compiled_ = false;
				SetWindowTextW(romEdit_, w(path).c_str());
				infoText_ = "Could not extract archive: " + error;
				setStatus("Archive load failed.");
				appendLog("[Archive] " + fileName(path) + ": " + error);
				updateButtons();
				return;
			}
			std::string firstRom;
			for (const std::string &file : files) {
				if (RetroRecomp::isRomImageExtension(file)) {
					firstRom = file;
					break;
				}
			}
			if (firstRom.empty()) {
				romLoaded_ = compiled_ = false;
				SetWindowTextW(romEdit_, w(path).c_str());
				infoText_ = "The archive does not contain a supported ROM image.";
				setStatus("No ROM found in archive.");
				appendLog("[Archive] " + fileName(path) + ": no supported ROM image found.");
				updateButtons();
				return;
			}
			loadRom(firstRom);
			return;
		}
		std::string cuePath;
		if (RetroRecomp::psx::resolvePsxCuePathForFile(path, cuePath) && _stricmp(cuePath.c_str(), path.c_str()) != 0) {
			loadRom(cuePath);
			return;
		}
		std::string psxDetail;
		if (RetroRecomp::psx::probePsxImageFile(path, &psxDetail)) {
			loadPsxDiscAsync(path, psxDetail);
			return;
		}

		Rom rom;
		if (!rom.load(path)) {
			romLoaded_ = compiled_ = false;
			SetWindowTextW(romEdit_, w(path).c_str());
			infoText_ = "Could not read the selected file.";
			setStatus("ROM load failed.");
			updateButtons();
			return;
		}
		platformInfo_ = identifyRomPlatform(rom.data, rom.fileName);

		if (platformInfo_.platform == RomPlatform::MasterSystem) {
			// The experimental SMS host runs the ROM directly; there is no
			// native cache or per-ROM release package yet. Never hand the
			// image to the Mega Drive pipeline.
			snesRom_ = RetroRecomp::snes::SnesRom {};
			psxDisc_ = RetroRecomp::psx::PsxDisc {};
			rom_ = std::move(rom);
			romLoaded_ = true;
			compiled_ = false;
			report_ = {};
			snesReport_ = {};
			const bool ok = smsRom_.loadFromMemory(rom_.data, rom_.fileName);
			SetWindowTextW(romEdit_, w(rom_.path).c_str());
			writeLastRomPath(rom_.path);
			updateRomInfo();
			const std::string releaseDir = joinPath(findProjectRoot(), "ReleaseSMS");
			if (ok) {
				compiled_ = RetroRecomp::mastersystem::smsReleaseBuildMatches(releaseDir, rom_.path, smsRom_.sha256());
			}
			updateButtons();
			appendLog("[ROM] Loaded " + rom_.fileName + " (" + std::to_string(rom_.size()) + " bytes)");
			appendLog("[ROM] Console identified: " + platformInfo_.consoleName + " - " + platformInfo_.detail);
			if (ok) {
				appendLog("[ROM] Master System container valid: " + smsRom_.info().sizeName + ", " + smsRom_.info().regionName);
				if (compiled_) {
					appendLog("[Release] Existing SMS build ready: " + RetroRecomp::mastersystem::smsReleaseExePath(rom_.path, releaseDir));
					setStatus("Ready to play. Start Game is enabled.");
				} else {
					setStatus("Master System ROM loaded. Recompile ROM to create the ReleaseSMS build.");
				}
			} else {
				appendLog("[ROM] Master System container invalid: " + smsRom_.info().validationMessage);
				setStatus("ROM loaded, but the Master System container is invalid.");
			}
			return;
		}
		smsRom_ = RetroRecomp::mastersystem::SmsRom {};

		if (platformInfo_.platform == RomPlatform::Snes) {
			const bool containerOk = snesRom_.loadFromMemory(rom.data, rom.fileName);
			psxDisc_ = RetroRecomp::psx::PsxDisc {};
			rom_ = std::move(rom);
			romLoaded_ = true;
			report_ = {};
			snesReport_ = {};
			SetWindowTextW(romEdit_, w(rom_.path).c_str());
			writeLastRomPath(rom_.path);
			updateRomInfo();
			const std::string releaseDir = joinPath(findProjectRoot(), "ReleaseSNES");
			compiled_ = containerOk && RetroRecomp::snes::snesReleaseBuildMatches(releaseDir, rom_.path, snesRom_.sha256);
			updateButtons();
			appendLog("[ROM] Loaded " + rom_.fileName + " (" + std::to_string(rom_.size()) + " bytes)");
			appendLog("[ROM] Console identified: " + platformInfo_.consoleName + " - " + platformInfo_.detail);
			if (containerOk) {
				appendLog("[ROM] SNES container valid: " + snesRom_.info.title + " (" + RetroRecomp::snes::snesMapModeName(snesRom_.info.mapMode) + ", region " + snesRom_.info.regionName + ")");
				appendLog(std::string("[ROM] SNES game id: ") + RetroRecomp::snes::snesGameIdName(RetroRecomp::snes::identifySnesGame(snesRom_.sha256)));
			} else {
				appendLog("[ROM] SNES container invalid: " + snesRom_.info.validationMessage);
				setStatus("ROM loaded, but the SNES container is invalid.");
				return;
			}
			if (compiled_) {
				appendLog("[Release] Existing SNES build ready: " + RetroRecomp::snes::snesReleaseExePath(rom_.path, releaseDir));
				setStatus("Ready to play. Start Game is enabled.");
			} else {
				setStatus("SNES ROM loaded. Recompile ROM to create the ReleaseSNES build.");
			}
			return;
		}

		snesRom_ = RetroRecomp::snes::SnesRom {};
		psxDisc_ = RetroRecomp::psx::PsxDisc {};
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
		if (platformInfo_.platform == RomPlatform::MegaDrive) {
			appendLog("[ROM] Console identified: " + platformInfo_.consoleName + " - " + platformInfo_.detail);
		} else {
			appendLog("[ROM] Console not identified (" + platformInfo_.detail + "); treating the image as Mega Drive.");
		}
		if (!rom_.header.valid) {
			appendLog("[ROM] Validation: " + rom_.header.validationMessage);
		} else {
			appendLog("[ROM] Valid Mega Drive ROM: " + toUtf8(headerNameToWide(rom_.header.internationalName)));
		}
		if (compiled_) {
			appendLog("[Release] Existing build ready: " + releaseExePath(rom_.path, releaseDir));
			setStatus("Ready to play. Start Game is enabled.");
		} else {
			setStatus("ROM loaded. Recompile ROM to create the Release build.");
		}
	}

	void LauncherWindow::updateRomInfo() {
		std::ostringstream os;
		if (!romLoaded_) {
			infoText_.clear();
			return;
		}
		if (platformInfo_.platform == RomPlatform::Psx) {
			const RetroRecomp::psx::PsxDiscInfo &info = psxDisc_.info;
			os << (info.volumeId.empty() ? std::string("PlayStation disc") : info.volumeId) << "\r\n";
			os << "System: Sony PlayStation   Region: " << info.region << "   Size: " << info.fileSize << " bytes\r\n";
			os << "Boot: " << info.bootFile << "   Entry: $";
			char entry[16];
			std::snprintf(entry, sizeof entry, "%08X", info.entryPc);
			os << entry << "   Layout: ";
			switch (info.layout) {
				case RetroRecomp::psx::PsxDiscLayout::Raw2352Mode2:
					os << "MODE2/2352";
					break;
				case RetroRecomp::psx::PsxDiscLayout::Raw2352Mode1:
					os << "MODE1/2352";
					break;
				case RetroRecomp::psx::PsxDiscLayout::Iso9660_2048:
					os << "ISO9660/2048";
					break;
				default:
					os << "Unknown";
					break;
			}
			os << "\r\nSHA-256: " << psxDisc_.sha256 << "\r\n";
			os << "Requires a user-supplied 512 KiB PSX BIOS at runtime (not embedded).";
			infoText_ = os.str();
			if (hwnd_) {
				InvalidateRect(hwnd_, nullptr, TRUE);
			}
			return;
		}
		if (platformInfo_.platform == RomPlatform::MasterSystem) {
			const RetroRecomp::mastersystem::SmsRomInfo &info = smsRom_.info();
			os << "Master System ROM\r\n";
			os << "System: Sega Master System (experimental core)   Region: " << info.regionName
			   << "   Size: " << info.romSize << " bytes (" << info.sizeName << ")\r\n";
			os << "SHA-256: " << rom_.sha256 << "\r\n";
			os << "Mapper: " << (info.codemasters ? "Codemasters/other" : "Sega");
			if (info.hasHeader && info.declaredSize != 0 && info.declaredSize != info.romSize) {
				os << "   Header declares " << info.declaredSize << " bytes";
			}
			os << "\r\nNote: the experimental Master System core is exercised by smstests/smsprobe; launcher play is not available yet.";
			infoText_ = os.str();
			if (hwnd_) {
				InvalidateRect(hwnd_, nullptr, TRUE);
			}
			return;
		}
		if (platformInfo_.platform == RomPlatform::Snes) {
			const RetroRecomp::snes::SnesRomInfo &info = snesRom_.info;
			os << (info.title.empty() ? std::string("SNES ROM") : info.title) << "\r\n";
			os << "System: Super Nintendo (SNES)   Map: " << RetroRecomp::snes::snesMapModeName(info.mapMode)
			   << "   Size: " << rom_.size() << " bytes\r\n";
			os << "Region: " << info.regionName << "   SRAM: " << info.sramSize << " bytes\r\n";
			os << "SHA-256: " << (snesRom_.sha256.empty() ? rom_.sha256 : snesRom_.sha256) << "\r\n";
			char checksum[128];
			std::snprintf(checksum, sizeof checksum, "Checksum: stored %04X   computed %04X   reset entry: $%04X", info.checksum, info.checksumComputed, info.emulationResetVector);
			os << checksum;
			if (!info.validationMessage.empty()) {
				os << "\r\nNote: " << info.validationMessage;
			}
			infoText_ = os.str();
			if (hwnd_) {
				InvalidateRect(hwnd_, nullptr, TRUE);
			}
			return;
		}
		os << toUtf8(headerNameToWide(rom_.header.internationalName)) << "\r\n";
		os << "System: " << rom_.header.systemName << "   Region: " << rom_.header.region
		   << "   Size: " << rom_.size() << " bytes\r\n";
		os << "SHA-256: " << rom_.sha256 << "\r\n";
		char checksum[96];
		std::snprintf(checksum, sizeof checksum, "Header checksum: %04X   Computed: %04X   Reset entry: $%06X", rom_.header.checksum, rom_.checksumComputed, rom_.read32(4));
		os << checksum;
		if (!rom_.header.validationMessage.empty()) {
			os << "\r\nNote: " << rom_.header.validationMessage;
		}
		infoText_ = os.str();
		if (hwnd_) {
			InvalidateRect(hwnd_, nullptr, TRUE);
		}
	}

	int LauncherWindow::firstQueuedIndex() const {
		for (int i = 0; i < static_cast<int>(queue_.size()); ++i) {
			if (queue_[i].status == "Queued") {
				return i;
			}
		}
		return -1;
	}

	void LauncherWindow::refreshQueueList() {
		if (!queueList_) {
			return;
		}
		const int sel = static_cast<int>(SendMessageW(queueList_, LB_GETCURSEL, 0, 0));
		SendMessageW(queueList_, LB_RESETCONTENT, 0, 0);
		for (int i = 0; i < static_cast<int>(queue_.size()); ++i) {
			const std::string text = std::to_string(i + 1) + ". " + queue_[i].fileName + " - " + queue_[i].status;
			SendMessageW(queueList_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w(text).c_str()));
		}
		const int restore = convertingIndex_ >= 0 ? convertingIndex_ : sel;
		if (restore >= 0 && restore < static_cast<int>(queue_.size())) {
			SendMessageW(queueList_, LB_SETCURSEL, restore, 0);
		}
		updateButtons();
	}

	void LauncherWindow::removeSelectedFromQueue() {
		if (working_ || gameRunning_ || !queueList_) {
			return;
		}
		const int sel = static_cast<int>(SendMessageW(queueList_, LB_GETCURSEL, 0, 0));
		if (sel < 0 || sel >= static_cast<int>(queue_.size())) {
			return;
		}
		appendLog("[Queue] Removed " + queue_[sel].fileName);
		queue_.erase(queue_.begin() + sel);
		if (convertingIndex_ > sel) {
			--convertingIndex_;
		}
		refreshQueueList();
	}

	void LauncherWindow::clearQueue() {
		if (working_ || gameRunning_) {
			return;
		}
		queue_.clear();
		convertingIndex_ = -1;
		refreshQueueList();
		appendLog("[Queue] Cleared.");
	}

	void LauncherWindow::browseRom() {
		// Multi-select: OFN_ALLOWMULTISELECT returns the directory in the
		// first string followed by one string per selected file name
		// (a single selection returns just the full path, no second string).
		std::vector<wchar_t> buffer(32768, L'\0');
		OPENFILENAMEW ofn {};
		ofn.lStructSize = sizeof(ofn);
		ofn.hwndOwner = hwnd_;
		ofn.lpstrFilter = L"Retro ROMs (*.bin;*.md;*.gen;*.smd;*.smc;*.sfc;*.swc;*.fig;*.sms;*.cue;*.iso;*.zip;*.rar;*.7z)\0"
						  L"*.bin;*.md;*.gen;*.smd;*.smc;*.sfc;*.swc;*.fig;*.sms;*.cue;*.iso;*.zip;*.rar;*.7z\0"
						  L"Compressed ROM archives (*.zip;*.rar;*.7z)\0*.zip;*.rar;*.7z\0"
						  L"Mega Drive ROMs (*.bin;*.md;*.gen;*.smd)\0*.bin;*.md;*.gen;*.smd\0"
						  L"SNES ROMs (*.smc;*.sfc;*.swc;*.fig)\0*.smc;*.sfc;*.swc;*.fig\0"
						  L"Master System ROMs (*.sms)\0*.sms\0"
						  L"PlayStation images (*.cue;*.bin;*.iso)\0*.cue;*.bin;*.iso\0"
						  L"All files (*.*)\0*.*\0";
		ofn.lpstrFile = buffer.data();
		ofn.nMaxFile = static_cast<DWORD>(buffer.size());
		const std::wstring romsDir = toWide(joinPath(findProjectRoot(), "roms"));
		const std::wstring* initialDir = nullptr;
		std::error_code ec;
		if (std::filesystem::exists(romsDir, ec)) {
			initialDir = &romsDir;
		}
		ofn.lpstrInitialDir = initialDir ? initialDir->c_str() : nullptr;
		ofn.Flags = OFN_EXPLORER | OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
		if (!GetOpenFileNameW(&ofn)) {
			appendLog("[Queue] File dialog failed (CommDlgExtendedError=" + std::to_string(CommDlgExtendedError()) + ").");
			return;
		}

		std::vector<std::string> paths;
		const wchar_t* p = buffer.data();
		const std::wstring first(p);
		p += first.size() + 1;
		if (*p == L'\0') {
			paths.push_back(u(first));
		} else {
			while (*p) {
				const std::wstring name(p);
				paths.push_back(joinPath(u(first), u(name)));
				p += name.size() + 1;
			}
		}
		// Multi-bin PSX dumps (for example data track + CD-DA tracks) belong to
		// one CUE sheet. Collapse track BIN selections to that CUE so the queue
		// produces one self-contained executable instead of one per track.
		// Archives (.zip/.rar/.7z) are extracted into a content-keyed cache and
		// every supported ROM image inside is queued (a multi-ROM archive adds
		// all of its entries).
		std::vector<std::string> resolvedPaths;
		int groupedTracks = 0;
		for (const std::string &path : paths) {
			if (RetroRecomp::isArchivePath(path)) {
				std::vector<std::string> files;
				std::string cacheDir;
				std::string error;
				if (!RetroRecomp::extractArchiveCached(path, archiveCacheRoot(), files, cacheDir, error)) {
					appendLog("[Archive] " + fileName(path) + ": " + error);
					continue;
				}
				std::vector<std::string> archivePaths;
				int archiveGroupedTracks = 0;
				for (const std::string &file : files) {
					if (!RetroRecomp::isRomImageExtension(file)) {
						continue;
					}
					std::string mapped = file;
					std::string cuePath;
					if (RetroRecomp::psx::resolvePsxCuePathForFile(file, cuePath) && _stricmp(cuePath.c_str(), file.c_str()) != 0) {
						mapped = cuePath;
						++archiveGroupedTracks;
					}
					bool duplicate = false;
					for (const std::string &existing : archivePaths) {
						if (_stricmp(existing.c_str(), mapped.c_str()) == 0) {
							duplicate = true;
							break;
						}
					}
					if (!duplicate) {
						archivePaths.push_back(mapped);
					}
				}
				groupedTracks += archiveGroupedTracks;
				appendLog("[Archive] " + fileName(path) + ": extracted " + std::to_string(files.size()) + " file(s), " + std::to_string(archivePaths.size()) + " ROM(s) queued.");
				for (std::string &entry : archivePaths) {
					resolvedPaths.push_back(std::move(entry));
				}
				continue;
			}
			std::string mapped = path;
			std::string cuePath;
			if (RetroRecomp::psx::resolvePsxCuePathForFile(path, cuePath) && _stricmp(cuePath.c_str(), path.c_str()) != 0) {
				mapped = cuePath;
				++groupedTracks;
			}
			resolvedPaths.push_back(mapped);
		}
		int added = 0;
		for (const std::string &path : resolvedPaths) {
			bool exists = false;
			for (const QueueItem &item : queue_) {
				if (_stricmp(item.path.c_str(), path.c_str()) == 0) {
					exists = true;
					break;
				}
			}
			if (exists) {
				continue;
			}
			QueueItem item;
			item.path = path;
			item.fileName = std::filesystem::path(toWide(path)).filename().string();
			if (item.fileName.empty()) {
				item.fileName = path;
			}
			item.status = "Queued";
			queue_.push_back(item);
			++added;
		}
		refreshQueueList();
		if (groupedTracks > 0) {
			appendLog("[Queue] Grouped " + std::to_string(groupedTracks) + " multi-track disc file(s) into their CUE sheet.");
		}
		if (added > 0) {
			appendLog("[Queue] Added " + std::to_string(added) + " ROM(s); " + std::to_string(queue_.size()) + " in queue.");
		}
		if (!resolvedPaths.empty()) {
			loadRom(resolvedPaths.front());
		}
	}

	void LauncherWindow::beginConvertCurrent() {
		working_ = true;
		compiled_ = false;
		updateButtons();
		SendMessageW(progress_, PBM_SETPOS, 0, 0);
		if (convertingIndex_ >= 0 && convertingIndex_ < static_cast<int>(queue_.size())) {
			appendLog("[Queue] Converting " + std::to_string(convertingIndex_ + 1) + "/" + std::to_string(queue_.size()) + ": " + rom_.fileName);
			setStatus("Recompiling (" + std::to_string(convertingIndex_ + 1) + "/" + std::to_string(queue_.size()) + "): " + rom_.fileName);
		} else {
			appendLog("[Recompile] Starting for " + rom_.fileName);
			setStatus("Recompiling...");
		}
		if (platformInfo_.platform == RomPlatform::MasterSystem) {
			const std::string romPath = rom_.path;
			const std::string romSha = smsRom_.sha256();
			const std::string releaseDir = joinPath(findProjectRoot(), "ReleaseSMS");
			const std::string gameExe = joinPath(executableDirectory(), "smsgame.exe");
			worker_ = std::thread([this, romPath, romSha, releaseDir, gameExe]() {
				auto* result = new SmsCompileResult;
				auto lastPct = std::make_shared<int>(-1);
				result->ok = RetroRecomp::mastersystem::writeSmsReleaseBuild(
					gameExe, releaseDir, romPath, romSha, result->error,
					[this, lastPct](u64 done, u64 total) {
						const int pct = total ? static_cast<int>((done * 100) / total) : 0;
						if (pct <= *lastPct) {
							return;
						}
						*lastPct = pct;
						PostMessageW(hwnd_, WM_APP_PROGRESS, static_cast<WPARAM>(pct), reinterpret_cast<LPARAM>(new std::string("Packaging ReleaseSMS executable")));
					}
				);
				if (result->ok) {
					result->releaseExe = RetroRecomp::mastersystem::smsReleaseExePath(romPath, releaseDir);
					result->ok = RetroRecomp::mastersystem::smsReleaseBuildMatches(releaseDir, romPath, romSha);
					if (!result->ok && result->error.empty()) {
						result->error = "release build verification failed";
					}
				} else if (result->error.empty()) {
					result->error = "release packaging failed";
				}
				PostMessageW(hwnd_, WM_APP_RECOMPILE_DONE, 3, reinterpret_cast<LPARAM>(result));
			});
			return;
		}
		if (platformInfo_.platform == RomPlatform::Psx) {
			const RetroRecomp::psx::PsxDisc discCopy = psxDisc_;
			const std::string discPath = rom_.path;
			const std::string cacheDir = joinPath(findProjectRoot(), RetroRecomp::psx::kPsxCacheDirName);
			const std::string releaseDir = joinPath(findProjectRoot(), "ReleasePSX");
			const std::string gameExe = joinPath(executableDirectory(), "psxgame.exe");
			worker_ = std::thread([this, discCopy, discPath, cacheDir, releaseDir, gameExe]() mutable {
				auto postTask = [this](int percent, const std::string &text) {
					if (closing_.load()) {
						return;
					}
					auto* msg = new TaskProgressMessage { percent, text };
					PostMessageW(hwnd_, WM_APP_TASK_PROGRESS, 0, reinterpret_cast<LPARAM>(msg));
				};
				auto* result = new PsxCompileResult;
				postTask(0, "Preparing PlayStation cache");
				std::string cachePath;
				if (!RetroRecomp::psx::writeInitialPsxCache(discCopy, cacheDir, cachePath, result->error)) {
					PostMessageW(hwnd_, WM_APP_RECOMPILE_DONE, 2, reinterpret_cast<LPARAM>(result));
					return;
				}
				result->cachePath = cachePath;
				postTask(5, "Packaging ReleasePSX disc image");
				auto lastPct = std::make_shared<int>(-1);
				const bool packaged = RetroRecomp::psx::writePsxReleaseBuild(
					gameExe, releaseDir, discPath, discCopy, cachePath, result->error,
					[this, lastPct, &postTask](u64 done, u64 total) {
						const int pct = 5 + (total ? static_cast<int>((done * 94) / total) : 0);
						if (pct <= *lastPct) {
							return;
						}
						*lastPct = pct;
						postTask(pct, "Packaging ReleasePSX disc image");
					}
				);
				result->packaged = packaged;
				if (packaged) {
					result->releaseExe = RetroRecomp::psx::psxReleaseExePath(discPath, releaseDir);
					result->ok = RetroRecomp::psx::psxReleaseBuildMatches(releaseDir, discPath, discCopy.sha256);
					if (!result->ok && result->error.empty()) {
						result->error = "release build verification failed";
					}
				} else if (result->error.empty()) {
					result->error = "release packaging failed";
				}
				if (result->ok) {
					postTask(100, "PlayStation release package ready");
				}
				PostMessageW(hwnd_, WM_APP_RECOMPILE_DONE, 2, reinterpret_cast<LPARAM>(result));
			});
			return;
		}
		if (platformInfo_.platform == RomPlatform::Snes) {
			const RetroRecomp::snes::SnesRom romCopy = snesRom_;
			const std::string cacheDir = joinPath(findProjectRoot(), RetroRecomp::snes::kSnesCacheDirName);
			worker_ = std::thread([this, romCopy, cacheDir]() mutable {
				RetroRecomp::snes::SnesRecompileReport report = RetroRecomp::snes::snesRecompileRom(romCopy, cacheDir, [this](const std::string &stage, int pct, const std::string &detail) {
					auto* msg = new std::string(stage + ": " + detail);
					PostMessageW(hwnd_, WM_APP_PROGRESS, static_cast<WPARAM>(pct), reinterpret_cast<LPARAM>(msg));
				});
				auto* result = new RetroRecomp::snes::SnesRecompileReport(std::move(report));
				PostMessageW(hwnd_, WM_APP_RECOMPILE_DONE, 1, reinterpret_cast<LPARAM>(result));
			});
			return;
		}
		Rom romCopy = rom_;
		std::string cacheDir = joinPath(findProjectRoot(), "cache");
		worker_ = std::thread([this, romCopy, cacheDir]() mutable {
			RecompileReport report = recompileRom(romCopy, cacheDir, [this](const std::string &stage, int pct, const std::string &detail) {
				auto* msg = new std::string(stage + ": " + detail);
				PostMessageW(hwnd_, WM_APP_PROGRESS, static_cast<WPARAM>(pct), reinterpret_cast<LPARAM>(msg));
			});
			auto* result = new RecompileReport(std::move(report));
			PostMessageW(hwnd_, WM_APP_RECOMPILE_DONE, 0, reinterpret_cast<LPARAM>(result));
		});
	}

	bool LauncherWindow::startNextInQueue() {
		while (true) {
			const int idx = firstQueuedIndex();
			if (idx < 0) {
				return false;
			}
			convertingIndex_ = idx;
			queue_[idx].status = "Converting";
			refreshQueueList();
			loadRom(queue_[idx].path);
			if (loading_) {
				// PSX disc hashing/parsing runs asynchronously; conversion starts
				// from WM_APP_LOAD_DONE once the disc is ready.
				pendingConvertAfterLoad_ = true;
				return true;
			}
			if (!romLoaded_) {
				queue_[idx].status = "Failed";
				appendLog("[Queue] Could not load " + queue_[idx].fileName + "; skipping.");
				refreshQueueList();
				continue;
			}

			beginConvertCurrent();
			return true;
		}
	}

	void LauncherWindow::startRecompile() {
		if (working_ || loading_) {
			return;
		}
		if (queue_.empty()) {
			if (!romLoaded_) {
				browseRom();
				if (!romLoaded_ && queue_.empty()) {
					return;
				}
			}
			if (queue_.empty() && romLoaded_) {
				queue_.push_back(QueueItem { rom_.path, rom_.fileName, "Queued" });
				refreshQueueList();
			}
		}
		if (convertingIndex_ < 0) {
			queueDoneCount_ = 0;
			queueFailedCount_ = 0;
			// Retry semantics: pressing Recompile again re-queues failures.
			for (QueueItem &item : queue_) {
				if (item.status == "Failed") {
					item.status = "Queued";
				}
			}
			refreshQueueList();
		}
		if (!startNextInQueue()) {
			setStatus("Nothing queued to convert. Browse for one or more ROMs first.");
		}
	}

	void LauncherWindow::startGame() {
		if (!compiled_ || gameRunning_ || loading_ || working_) {
			return;
		}
		if (platformInfo_.platform == RomPlatform::MasterSystem) {
			const std::string releaseDir = joinPath(findProjectRoot(), "ReleaseSMS");
			if (!RetroRecomp::mastersystem::smsReleaseBuildMatches(releaseDir, rom_.path, smsRom_.sha256())) {
				compiled_ = false;
				updateButtons();
				setStatus("Recompile ROM to create the ReleaseSMS build.");
				return;
			}
			settings_.save(joinPath(releaseDir, "settings.ini"));
			const std::string exe = RetroRecomp::mastersystem::smsReleaseExePath(rom_.path, releaseDir);
			working_ = true;
			gameRunning_ = true;
			updateButtons();
			setStatus("Launching Master System game...");
			appendLog("[Game] Launching " + exe);
			ShowWindow(hwnd_, SW_HIDE);
			auto* ctx = new GameLaunchContext { hwnd_, exe, releaseDir, {} };
			gameThread_ = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, gameThreadProc, ctx, 0, nullptr));
			if (!gameThread_) {
				delete ctx;
				gameRunning_ = false;
				working_ = false;
				ShowWindow(hwnd_, SW_SHOW);
				updateButtons();
				setStatus("Could not start the Master System host.");
			}
			return;
		}
		const std::string root = findProjectRoot();
		const bool snes = platformInfo_.platform == RomPlatform::Snes;
		const bool psx = platformInfo_.platform == RomPlatform::Psx;
		const std::string releaseDir = joinPath(root, psx ? "ReleasePSX" : (snes ? "ReleaseSNES" : "Release"));
		if (snes) {
			if (!RetroRecomp::snes::snesReleaseBuildMatches(releaseDir, rom_.path, snesRom_.sha256)) {
				compiled_ = false;
				updateButtons();
				setStatus("Recompile ROM to create the ReleaseSNES build.");
				return;
			}
		} else if (psx) {
			if (!RetroRecomp::psx::psxReleaseBuildMatches(releaseDir, rom_.path, psxDisc_.sha256)) {
				compiled_ = false;
				updateButtons();
				setStatus("Recompile disc to create the ReleasePSX build.");
				return;
			}
		} else if (!releaseBuildMatches(releaseDir, rom_.path, rom_.sha256)) {
			compiled_ = false;
			updateButtons();
			setStatus("Recompile ROM to create the Release build.");
			return;
		}

		// Apply the current launcher options without requiring a recompilation.
		// The packaged game embeds its ROM/disc; settings.ini is owned by the
		// release build and can be edited from the in-game Extras panel.
		if (psx || snes) {
			settings_.save(joinPath(releaseDir, "settings.ini"));
		} else {
			std::error_code legacyEc;
			std::filesystem::remove(toWide(joinPath(releaseDir, "game.ini")), legacyEc);
		}

		const std::string exe = psx ? RetroRecomp::psx::psxReleaseExePath(rom_.path, releaseDir)
									: (snes ? RetroRecomp::snes::snesReleaseExePath(rom_.path, releaseDir) : releaseExePath(rom_.path, releaseDir));
		working_ = true;
		gameRunning_ = true;
		updateButtons();
		setStatus("Launching game...");
		appendLog("[Game] Launching " + exe);
		ShowWindow(hwnd_, SW_HIDE);
		auto* ctx = new GameLaunchContext { hwnd_, exe, releaseDir };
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
		if (platformInfo_.platform == RomPlatform::MasterSystem) {
			setStatus("The experimental Master System core has no persistent cache yet.");
			return;
		}
		const bool snes = platformInfo_.platform == RomPlatform::Snes;
		const bool psx = platformInfo_.platform == RomPlatform::Psx;
		const std::string cacheDir = joinPath(findProjectRoot(), psx ? RetroRecomp::psx::kPsxCacheDirName : (snes ? "snes_cache" : "cache"));
		const std::string ext = psx ? RetroRecomp::psx::kPsxCacheExtension : (snes ? ".snc" : ".mdc");
		int removed = 0;
		std::error_code ec;
		if (std::filesystem::exists(toWide(cacheDir))) {
			for (auto &entry : std::filesystem::directory_iterator(toWide(cacheDir), ec)) {
				if (entry.path().extension() == toWide(ext)) {
					std::filesystem::remove(entry.path(), ec);
					++removed;
				}
			}
		}
		const std::string releaseDir = joinPath(findProjectRoot(), psx ? "ReleasePSX" : (snes ? "ReleaseSNES" : "Release"));
		appendLog("[Cache] Removed " + std::to_string(removed) + " cache file(s).");
		compiled_ = psx ? RetroRecomp::psx::psxReleaseBuildMatches(releaseDir, rom_.path, psxDisc_.sha256)
						: (snes ? RetroRecomp::snes::snesReleaseBuildMatches(releaseDir, rom_.path, snesRom_.sha256) : releaseBuildMatches(releaseDir, rom_.path, rom_.sha256));
		report_ = {};
		snesReport_ = {};
		updateButtons();
		setStatus(compiled_ ? "Cache cleared. Release build is still ready." : "Recompilation cache cleared.");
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
		if (!self) {
			return DefWindowProcW(hwnd, msg, wp, lp);
		}
		if (msg == WM_NCCREATE) {
			self->hwnd_ = hwnd;
		}
		return self->handle(msg, wp, lp);
	}

	LRESULT LauncherWindow::handle(UINT msg, WPARAM wp, LPARAM lp) {
		switch (msg) {
			case WM_CREATE:
				return 0;
			case WM_PAINT: {
				// Double-buffered: the banded gradients repaint measurably, and
				// painting them straight to the screen flickered on every
				// hover/selection change. Render to a compatible bitmap and
				// BitBlt the finished frame in one go.
				PAINTSTRUCT ps;
				HDC dc = BeginPaint(hwnd_, &ps);
				RECT rc {};
				GetClientRect(hwnd_, &rc);
				const int w = std::max(1, static_cast<int>(rc.right));
				const int h = std::max(1, static_cast<int>(rc.bottom));
				HDC mem = CreateCompatibleDC(dc);
				HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
				HGDIOBJ oldBmp = SelectObject(mem, bmp);
				paintChrome(mem);
				BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
				SelectObject(mem, oldBmp);
				DeleteObject(bmp);
				DeleteDC(mem);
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
				mmi->ptMinTrackSize.x = 980;
				mmi->ptMinTrackSize.y = 640;
				return 0;
			}
			case WM_INPUT:
				handleSonyRawInput(lp);
				return DefWindowProcW(hwnd_, msg, wp, lp);
			case WM_TIMER:
				if (wp == ID_CAPTURE_TIMER) {
					pollCapturePads();
				}
				return 0;
			case WM_LBUTTONDOWN: {
				if (activeTab_ != Tab::Settings) {
					return DefWindowProcW(hwnd_, msg, wp, lp);
				}
				const int x = static_cast<short>(LOWORD(lp));
				const int y = static_cast<short>(HIWORD(lp));
				RECT rc {};
				GetClientRect(hwnd_, &rc);
				POINT pt { x, y };
				for (int i = 0; i < 3; ++i) {
					const RECT catRect = categoryRect(rc.right, i);
					if (PtInRect(&catRect, pt)) {
						settingsCategory_ = i;
						settingsRow_ = 0;
						settingsScroll_ = 0;
						hoverRow_ = -1;
						settingsSelectRelative(0);
						SetFocus(hwnd_);
						InvalidateRect(hwnd_, nullptr, TRUE);
						return 0;
					}
				}
				const RECT back = settingsBackRect(rc);
				const RECT reset = settingsResetRect(rc);
				if (PtInRect(&back, pt)) {
					switchTab(Tab::Play);
					return 0;
				}
				if (PtInRect(&reset, pt)) {
					const Settings def;
					if (settingsCategory_ == 0) {
						settings_.windowMode = def.windowMode;
						settings_.windowWidth = def.windowWidth;
						settings_.windowHeight = def.windowHeight;
						settings_.vsync = def.vsync;
						settings_.integerScale = def.integerScale;
						settings_.wideScreen = def.wideScreen;
						settings_.fillWindow = def.fillWindow;
						settings_.antiAliasing = def.antiAliasing;
						settings_.graphicsProfile = def.graphicsProfile;
						settings_.dlssMode = def.dlssMode;
						settings_.showFps = def.showFps;
						settings_.debugLogging = def.debugLogging;
					} else if (settingsCategory_ == 1) {
						settings_.audioEnabled = def.audioEnabled;
						settings_.volume = def.volume;
						settings_.musicVolume = def.musicVolume;
						settings_.sfxVolume = def.sfxVolume;
						settings_.highQualityAudio = def.highQualityAudio;
						settings_.bassBoost = def.bassBoost;
						settings_.applySfa2Patches = def.applySfa2Patches;
					} else {
						settings_.sixButton = def.sixButton;
						if (platformInfo_.platform == RomPlatform::Snes) {
							settings_.resetSnesBindings();
						} else if (platformInfo_.platform == RomPlatform::Psx) {
							settings_.resetPsxBindings();
						} else if (platformInfo_.platform == RomPlatform::MasterSystem) {
							settings_.resetSmsBindings();
						} else {
							settings_.resetBindings();
						}
					}
					commitSettings();
					InvalidateRect(hwnd_, nullptr, TRUE);
					return 0;
				}
				const auto &rows = settingsRowsForCategory(settingsCategory_, platformInfo_.platform, sfa2PatchesAvailable());
				const RECT list = settingsListRect(rc);
				const int visible = std::max(1, static_cast<int>(list.bottom - list.top) / kRowSlotH);
				for (int v = 0; v < visible; ++v) {
					const int idx = settingsScroll_ + v;
					if (idx >= static_cast<int>(rows.size())) {
						break;
					}
					const RECT rr = settingsRowRect(rc, v);
					if (!PtInRect(&rr, pt)) {
						continue;
					}
					const SettingsRowDef &row = rows[idx];
					const bool wasSelected = idx == settingsRow_;
					settingsRow_ = idx;
					SetFocus(hwnd_);
					if (rowSelectable(row)) {
						const bool isBind = row.kind == RowKind::BindKeyboard || row.kind == RowKind::BindXbox || row.kind == RowKind::BindSony;
						if (isBind && wasSelected) {
							startCapture(row.kind == RowKind::BindKeyboard ? CaptureKind::Keyboard : row.kind == RowKind::BindXbox ? CaptureKind::Xbox
							                                                                                                       : CaptureKind::Sony);
						} else if (!isBind) {
							const int arrowL = rr.right - 252;
							const int arrowR = rr.right - 38;
							if (x >= arrowL && x < arrowL + 26) {
								settingsAdjustSelected(-1);
							} else if (x >= arrowR && x < arrowR + 26) {
								settingsAdjustSelected(1);
							} else if (wasSelected) {
								settingsAdjustSelected(1); // click anywhere on the highlighted row cycles it
							}
						}
					}
					InvalidateRect(hwnd_, nullptr, TRUE);
					return 0;
				}
				return 0;
			}
			case WM_LBUTTONDBLCLK: {
				if (activeTab_ != Tab::Settings) {
					return DefWindowProcW(hwnd_, msg, wp, lp);
				}
				const auto &rows = settingsRowsForCategory(settingsCategory_, platformInfo_.platform, sfa2PatchesAvailable());
				if (settingsRow_ < 0 || settingsRow_ >= static_cast<int>(rows.size())) {
					return 0;
				}
				const SettingsRowDef &row = rows[settingsRow_];
				if (row.kind == RowKind::BindKeyboard) {
					startCapture(CaptureKind::Keyboard);
				} else if (row.kind == RowKind::BindXbox) {
					startCapture(CaptureKind::Xbox);
				} else if (row.kind == RowKind::BindSony) {
					startCapture(CaptureKind::Sony);
				}
				return 0;
			}
			case WM_MOUSEMOVE: {
				if (activeTab_ != Tab::Settings) {
					return DefWindowProcW(hwnd_, msg, wp, lp);
				}
				const int x = static_cast<short>(LOWORD(lp));
				const int y = static_cast<short>(HIWORD(lp));
				RECT rc {};
				GetClientRect(hwnd_, &rc);
				POINT pt { x, y };
				const auto &rows = settingsRowsForCategory(settingsCategory_, platformInfo_.platform, sfa2PatchesAvailable());
				const RECT list = settingsListRect(rc);
				const int visible = std::max(1, static_cast<int>(list.bottom - list.top) / kRowSlotH);
				int hover = -1;
				for (int v = 0; v < visible; ++v) {
					const int idx = settingsScroll_ + v;
					if (idx >= static_cast<int>(rows.size())) {
						break;
					}
					const RECT rr = settingsRowRect(rc, v);
					if (PtInRect(&rr, pt)) {
						hover = idx;
					}
				}
				if (hover != hoverRow_) {
					// Invalidate only the two affected rows, not the whole
					// window (full repaints on every mouse-move flickered).
					auto invalidateRow = [&](int idx) {
						if (idx < 0) {
							return;
						}
						const int v = idx - settingsScroll_;
						if (v < 0 || v >= visible) {
							return;
						}
						const RECT rr = settingsRowRect(rc, v);
						InvalidateRect(hwnd_, &rr, FALSE);
					};
					invalidateRow(hoverRow_);
					hoverRow_ = hover;
					invalidateRow(hoverRow_);
				}
				return 0;
			}
			case WM_MOUSEWHEEL: {
				if (activeTab_ != Tab::Settings) {
					return DefWindowProcW(hwnd_, msg, wp, lp);
				}
				const int delta = static_cast<short>(HIWORD(wp));
				const auto &rows = settingsRowsForCategory(settingsCategory_, platformInfo_.platform, sfa2PatchesAvailable());
				RECT rc {};
				GetClientRect(hwnd_, &rc);
				const RECT list = settingsListRect(rc);
				const int visible = std::max(1, static_cast<int>(list.bottom - list.top) / kRowSlotH);
				const int maxScroll = std::max(0, static_cast<int>(rows.size()) - visible);
				settingsScroll_ = std::clamp(settingsScroll_ - (delta / 120) * 3, 0, maxScroll);
				InvalidateRect(hwnd_, nullptr, TRUE);
				return 0;
			}
			case WM_KEYDOWN: {
				if (activeTab_ != Tab::Settings) {
					return DefWindowProcW(hwnd_, msg, wp, lp);
				}
				if (captureKind_ == CaptureKind::Keyboard && (lp & (1 << 30)) == 0) {
					settingsKeyInput(wp);
				} else if (captureKind_ == CaptureKind::Keyboard) {
					// Auto-repeat: consume without changes.
				} else {
					settingsKeyInput(wp);
				}
				return 0;
			}
			case WM_CTLCOLORSTATIC: {
				// Solid brushes matched to the painted gradient/card colours at
				// each static's position (a hollow brush renders white here).
				HDC dc = reinterpret_cast<HDC>(wp);
				SetBkMode(dc, TRANSPARENT);
				const HWND which = reinterpret_cast<HWND>(lp);
				SetTextColor(dc, which == romLabel_ ? RGB(130, 170, 255) : RGB(200, 208, 224));
				static HBRUSH topBrush = CreateSolidBrush(RGB(24, 30, 45));
				static HBRUSH midBrush = CreateSolidBrush(RGB(21, 26, 39));
				static HBRUSH cardBrush = CreateSolidBrush(RGB(22, 26, 38));
				static HBRUSH lowBrush = CreateSolidBrush(RGB(16, 20, 30));
				HBRUSH brush = lowBrush;
				if (which == title_ || which == subtitle_) {
					brush = topBrush;
				} else if (which == romLabel_) {
					brush = midBrush;
				} else if (which == info_) {
					brush = cardBrush;
				}
				return reinterpret_cast<LRESULT>(brush);
			}
			case WM_CTLCOLOREDIT: {
				HDC dc = reinterpret_cast<HDC>(wp);
				SetBkColor(dc, RGB(12, 14, 19));
				SetTextColor(dc, RGB(210, 218, 235));
				return reinterpret_cast<LRESULT>(editBrush_);
			}
			case WM_CTLCOLORLISTBOX: {
				HDC dc = reinterpret_cast<HDC>(wp);
				SetBkColor(dc, RGB(12, 14, 19));
				SetTextColor(dc, RGB(210, 218, 235));
				return reinterpret_cast<LRESULT>(editBrush_);
			}
			case WM_DRAWITEM: {
				auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
				if (dis->CtlID == ID_TAB_PLAY) {
					drawTabButton(dis, 0);
				} else if (dis->CtlID == ID_TAB_SETTINGS) {
					drawTabButton(dis, 1);
				} else {
					drawDarkButton(dis);
				}
				return TRUE;
			}
			case WM_COMMAND:
				if (LOWORD(wp) == ID_QUEUE_LIST && HIWORD(wp) == LBN_SELCHANGE) {
					const int sel = static_cast<int>(SendMessageW(queueList_, LB_GETCURSEL, 0, 0));
					if (sel >= 0 && sel < static_cast<int>(queue_.size()) && !working_ && !gameRunning_) {
						loadRom(queue_[sel].path);
					}
					return 0;
				}
				switch (LOWORD(wp)) {
					case ID_BROWSE:
						browseRom();
						return 0;
					case ID_QUEUE_REMOVE:
						removeSelectedFromQueue();
						return 0;
					case ID_QUEUE_CLEAR:
						clearQueue();
						return 0;
					case ID_RECOMPILE:
						startRecompile();
						return 0;
					case ID_START:
						startGame();
						return 0;
					case ID_SETTINGS:
						switchTab(Tab::Settings);
						return 0;
					case ID_CLEAR:
						clearCache();
						return 0;
					case ID_TAB_PLAY:
						switchTab(Tab::Play);
						return 0;
					case ID_TAB_SETTINGS:
						switchTab(Tab::Settings);
						return 0;
					default:
						return 0;
				}
			case WM_APP_LOG: {
				auto* line = reinterpret_cast<std::string*>(lp);
				if (line) {
					appendLog(*line);
					delete line;
				}
				return 0;
			}
			case WM_APP_PROGRESS: {
				const int pct = static_cast<int>(wp);
				auto* msgText = reinterpret_cast<std::string*>(lp);
				if (msgText) {
					appendLog("[Recompile] " + *msgText + " (" + std::to_string(pct) + "%)");
					setTaskProgress(pct, *msgText);
					delete msgText;
				} else {
					if (progress_) {
						SendMessageW(progress_, PBM_SETPOS, wp, 0);
					}
					InvalidateRect(hwnd_, nullptr, TRUE);
				}
				return 0;
			}
			case WM_APP_TASK_PROGRESS: {
				std::unique_ptr<TaskProgressMessage> progressMsg(reinterpret_cast<TaskProgressMessage*>(lp));
				if (progressMsg) {
					setTaskProgress(progressMsg->percent, progressMsg->status);
				}
				return 0;
			}
			case WM_APP_LOAD_DONE: {
				std::unique_ptr<PsxLoadResult> result(reinterpret_cast<PsxLoadResult*>(lp));
				if (loadWorker_.joinable()) {
					loadWorker_.join();
				}
				loading_ = false;
				const bool convertPending = pendingConvertAfterLoad_;
				pendingConvertAfterLoad_ = false;
				if (result) {
					finishPsxDiscLoad(result->ok, result->path, result->detail, result->disc, result->error);
					if (convertPending) {
						if (result->ok) {
							if (convertingIndex_ >= 0 && convertingIndex_ < static_cast<int>(queue_.size())) {
								beginConvertCurrent();
							} else {
								updateButtons();
							}
						} else if (convertingIndex_ >= 0 && convertingIndex_ < static_cast<int>(queue_.size())) {
							const std::string failedName = queue_[convertingIndex_].fileName;
							queue_[convertingIndex_].status = "Failed";
							appendLog("[Queue] Could not load " + failedName + "; skipping.");
							convertingIndex_ = -1;
							refreshQueueList();
							updateButtons();
							if (!closing_.load()) {
								startNextInQueue();
							}
						} else {
							updateButtons();
						}
					}
				} else {
					updateButtons();
				}
				return 0;
			}
			case WM_APP_RECOMPILE_DONE: {
				auto finishQueueItem = [&]() {
					if (convertingIndex_ >= 0 && convertingIndex_ < static_cast<int>(queue_.size())) {
						const bool okItem = compiled_;
						const std::string finishedName = queue_[convertingIndex_].fileName;
						const int finishedPos = convertingIndex_ + 1;
						const int totalAtFinish = static_cast<int>(queue_.size());
						if (okItem) {
							// Converted successfully: the item leaves the queue.
							++queueDoneCount_;
							appendLog("[Queue] (" + std::to_string(finishedPos) + "/" + std::to_string(totalAtFinish) + ") " + finishedName + ": Done (removed from queue).");
							queue_.erase(queue_.begin() + convertingIndex_);
						} else {
							// Failures stay listed so they can be inspected,
							// removed manually, or retried with Recompile.
							++queueFailedCount_;
							queue_[convertingIndex_].status = "Failed";
							appendLog("[Queue] (" + std::to_string(finishedPos) + "/" + std::to_string(totalAtFinish) + ") " + finishedName + ": Failed (kept in queue).");
						}
						convertingIndex_ = -1;
						refreshQueueList();
						if (!closing_.load() && startNextInQueue()) {
							return;
						}
						appendLog("[Queue] Complete: " + std::to_string(queueDoneCount_) + " converted, " + std::to_string(queueFailedCount_) + " failed.");
						setStatus("Queue complete: " + std::to_string(queueDoneCount_) + " converted, " + std::to_string(queueFailedCount_) + " failed.");
						queueDoneCount_ = 0;
						queueFailedCount_ = 0;
						refreshQueueList();
						updateButtons();
					}
				};

				if (wp == 3) {
					std::unique_ptr<SmsCompileResult> result(reinterpret_cast<SmsCompileResult*>(lp));
					if (worker_.joinable()) {
						worker_.join();
					}
					working_ = false;
					if (result) {
						compiled_ = result->ok;
						if (compiled_) {
							appendLog("[Recompile] Master System release build packaged.");
							const std::string releaseDir = joinPath(findProjectRoot(), "ReleaseSMS");
							const std::string releaseSettings = joinPath(releaseDir, "settings.ini");
							if (!std::filesystem::exists(toWide(releaseSettings))) {
								settings_.save(releaseSettings);
								appendLog("[Recompile] Created initial ReleaseSMS settings: " + releaseSettings);
							} else {
								appendLog("[Recompile] Preserved existing ReleaseSMS settings: " + releaseSettings);
							}
							appendLog("[Recompile] Release build: " + result->releaseExe);
							setStatus("Master System release build ready. Start Game is enabled.");
							if (progress_) {
								SendMessageW(progress_, PBM_SETPOS, 100, 0);
							}
						} else {
							appendLog("[Recompile] FAILED: " + result->error);
							setStatus("Master System recompilation failed: " + result->error);
							if (progress_) {
								SendMessageW(progress_, PBM_SETPOS, 0, 0);
							}
						}
						updateButtons();
						finishQueueItem();
					}
					return 0;
				}

				if (wp == 2) {
					std::unique_ptr<PsxCompileResult> result(reinterpret_cast<PsxCompileResult*>(lp));
					if (worker_.joinable()) {
						worker_.join();
					}
					working_ = false;
					if (result) {
						compiled_ = result->ok;
						if (compiled_) {
							appendLog("[Recompile] PSX disc validated; native JIT baseline compiles blocks on demand and persists them on exit.");
							appendLog("[Recompile] Cache: " + result->cachePath);
							const std::string releaseDir = joinPath(findProjectRoot(), "ReleasePSX");
							const std::string releaseSettings = joinPath(releaseDir, "settings.ini");
							if (!std::filesystem::exists(toWide(releaseSettings))) {
								settings_.save(releaseSettings);
								appendLog("[Recompile] Created initial ReleasePSX settings: " + releaseSettings);
							} else {
								appendLog("[Recompile] Preserved existing ReleasePSX settings: " + releaseSettings);
							}
							appendLog("[Recompile] Release build: " + result->releaseExe);
							setStatus("PlayStation release build ready. Start Game is enabled (BIOS required at runtime).");
							if (progress_) {
								SendMessageW(progress_, PBM_SETPOS, 100, 0);
							}
						} else {
							appendLog("[Recompile] FAILED: " + result->error);
							setStatus("PSX recompilation failed: " + result->error);
							if (progress_) {
								SendMessageW(progress_, PBM_SETPOS, 0, 0);
							}
						}
						updateButtons();
						finishQueueItem();
					}
					return 0;
				}

				if (wp == 1) {
					std::unique_ptr<RetroRecomp::snes::SnesRecompileReport> report(
						reinterpret_cast<RetroRecomp::snes::SnesRecompileReport*>(lp)
					);
					if (worker_.joinable()) {
						worker_.join();
					}
					working_ = false;
					if (report) {
						snesReport_ = *report;
						compiled_ = report->ok;
						if (compiled_) {
							appendLog("[Recompile] Complete: " + std::to_string(report->blocksPrecompiled) + " blocks generated, " + std::to_string(report->blocksFromCache) + " cache hits, " + std::to_string(report->nativeCodeBytes) + " bytes of x64 code.");
							appendLog("[Recompile] Cache: " + report->cachePath);

							// Package a self-contained playable folder at <root>/ReleaseSNES.
							const std::string releaseDir = joinPath(findProjectRoot(), "ReleaseSNES");
							const std::string gameExe = joinPath(executableDirectory(), "snesgame.exe");
							std::string buildError;
							const bool packaged = RetroRecomp::snes::writeSnesReleaseBuild(
								gameExe, releaseDir, rom_.path, snesRom_.sha256, snesRom_.data,
								report->cachePath, buildError
							);
							if (packaged) {
								const std::string releaseSettings = joinPath(releaseDir, "settings.ini");
								if (!std::filesystem::exists(toWide(releaseSettings))) {
									settings_.save(releaseSettings);
									appendLog("[Recompile] Created initial ReleaseSNES settings: " + releaseSettings);
								} else {
									appendLog("[Recompile] Preserved existing ReleaseSNES settings: " + releaseSettings);
								}
								appendLog("[Recompile] Release build: " + RetroRecomp::snes::snesReleaseExePath(rom_.path, releaseDir));
							} else {
								appendLog("[Recompile] Release build failed: " + buildError);
							}
							compiled_ = RetroRecomp::snes::snesReleaseBuildMatches(
								releaseDir, rom_.path, snesRom_.sha256
							);
							if (compiled_) {
								setStatus("SNES release build ready. Start Game is enabled.");
							} else {
								setStatus("Recompiled, but the SNES release build is not ready: " + buildError);
							}
							SendMessageW(progress_, PBM_SETPOS, 100, 0);
						} else {
							appendLog("[Recompile] FAILED: " + report->error);
							setStatus("Recompilation failed: " + report->error);
							SendMessageW(progress_, PBM_SETPOS, 0, 0);
						}
						updateButtons();
						finishQueueItem();
					}
					return 0;
				}

				std::unique_ptr<RecompileReport> report(reinterpret_cast<RecompileReport*>(lp));
				if (worker_.joinable()) {
					worker_.join();
				}
				working_ = false;
				if (report) {
					report_ = std::move(*report);
					compiled_ = report_.ok;
					if (compiled_) {
						appendLog("[Recompile] Complete: " + std::to_string(report_.blocksPrecompiled) + " blocks generated, " + std::to_string(report_.blocksFromCache) + " cache hits, " + std::to_string(report_.nativeCodeBytes) + " bytes of x64 code.");
						appendLog("[Recompile] Cache: " + report_.cachePath);

						// Package a self-contained playable folder at <root>/Release.
						const std::string releaseDir = joinPath(findProjectRoot(), "Release");
						const std::string gameExe = joinPath(executableDirectory(), "retrogame.exe");
						settings_.save();
						std::string buildError;
						const bool packaged = writeReleaseBuild(gameExe, releaseDir, rom_.path, rom_.sha256, rom_.data, report_.cachePath, buildError);
						if (packaged) {
							const std::string releaseSettings = joinPath(releaseDir, "settings.ini");
							if (!std::filesystem::exists(toWide(releaseSettings))) {
								settings_.save(releaseSettings);
								appendLog("[Recompile] Created initial Release settings: " + releaseSettings);
							} else {
								appendLog("[Recompile] Preserved existing Release settings: " + releaseSettings);
							}
							appendLog("[Recompile] Release build: " + releaseExePath(rom_.path, releaseDir));
						} else {
							appendLog("[Recompile] Release build failed: " + buildError);
						}

						compiled_ = releaseBuildMatches(releaseDir, rom_.path, rom_.sha256);
						if (compiled_) {
							setStatus("Release build ready. Start Game is enabled.");
						} else {
							setStatus("Recompiled, but the Release build is not ready: " + buildError);
						}
						SendMessageW(progress_, PBM_SETPOS, 100, 0);
					} else {
						appendLog("[Recompile] FAILED: " + report_.error);
						setStatus("Recompilation failed: " + report_.error);
						SendMessageW(progress_, PBM_SETPOS, 0, 0);
					}
					updateButtons();
					finishQueueItem();
				}
				return 0;
			}
			case WM_APP_GAME_DONE: {
				auto* message = reinterpret_cast<std::string*>(lp);
				if (gameThread_) {
					CloseHandle(gameThread_);
					gameThread_ = nullptr;
				}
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
				if (gameRunning_ || working_ || loading_) {
					if (MessageBoxW(hwnd_, L"A background task is running. Close anyway?", L"Retro Recomp", MB_ICONQUESTION | MB_YESNO) != IDYES) {
						return 0;
					}
				}
				closing_.store(true);
				if (worker_.joinable()) {
					worker_.join();
				}
				if (loadWorker_.joinable()) {
					loadWorker_.join();
				}
				if (gameThread_) {
					WaitForSingleObject(gameThread_, 5000);
					CloseHandle(gameThread_);
					gameThread_ = nullptr;
				}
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

} // namespace RetroRecomp
