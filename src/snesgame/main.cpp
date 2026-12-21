// snesgame - standalone SNES game host.
//
// Reads the SNES ROM embedded in this executable's SNESROM1 trailer, loads the
// matching `.snc` native cache from snes_cache/ next to the executable, runs
// the SNES machine (native JIT 65C816 + PPU + APU mailbox), and presents the
// 256x224 framebuffer through D3D11. No launcher UI and no external ROM file
// are required. Presentation options and SNES controller bindings come from
// settings.ini next to the executable (the same file the launcher writes for
// ReleaseSNES builds). F2 (or Xbox Back+Start / PlayStation Share+Options)
// opens the in-game Extras settings panel, matching the Mega Drive host.
#include "common/game_settings.h"
#include "common/log.h"
#include "common/paths.h"
#include "common/resource_ids.h"
#include "launcher/settings_dialog.h"
#include "renderer/game_renderer.h"
#include "renderer/input_device.h"
#include "renderer/wasapi_audio.h"
#include "core/snes/cache.h"
#include "core/snes/embedded_rom.h"
#include "core/snes/game_id.h"
#include "core/snes/input.h"
#include "core/snes/machine.h"
#include "core/snes/patches.h"
#include "core/snes/recompiler/jit.h"
#include "core/snes/rom.h"
#include "core/snes/settings.h"
#include <windows.h>
#include <commctrl.h>
#include <mmsystem.h>
#include <objbase.h>
#include <shellapi.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;

namespace {

	constexpr int kSourceWidth = 256;
	constexpr int kSourceHeight = 224;
	// D3D11Renderer uploads 320x224 (Mega Drive H32 layout). Centre the 256-wide
	// SNES picture inside that texture with side borders matching the renderer's
	// clear colour; present() then crops the borders when filling the window and
	// scales 256x224 correctly.
	constexpr int kStageWidth = 320;
	constexpr UINT kExtrasCommand = 0x9000;

	GameRenderer* g_renderer = nullptr;
	bool g_rendererReady = false;
	bool g_settingsRequested = false;
	bool g_windowModeToggle = false;
	constexpr int kSaveStateSlotCount = 8;
	int g_saveSlot = 1;
	int g_saveSlotDelta = 0;
	bool g_saveStateRequested = false;
	bool g_loadStateRequested = false;
	std::string ownExecutablePath();

	std::string sanitizeSaveStem(const std::string &raw) {
		std::string out = raw;
		for (char &c : out) {
			const unsigned char u = static_cast<unsigned char>(c);
			if (u < 32 || c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' || c == '?' || c == '*') {
				c = '_';
			}
		}
		while (!out.empty() && (out.back() == ' ' || out.back() == '.')) {
			out.pop_back();
		}
		return out;
	}

	std::string gameSaveStem(const SnesRom &rom) {
		const std::string own = ownExecutablePath();
		std::string stem = own.empty() ? std::string {} : toUtf8(std::filesystem::path(toWide(own)).stem().wstring());
		if (stem.empty()) {
			stem = rom.info.title.empty() ? rom.fileName : rom.info.title;
		}
		if (stem.empty()) {
			stem = "SuperNintendo";
		}
		return sanitizeSaveStem(stem);
	}

	std::string saveStateSlotPath(const std::string &saveDir, const std::string &stem, int slot) {
		char suffix[32] {};
		std::snprintf(suffix, sizeof suffix, "_slot%d.state", slot);
		return joinPath(saveDir, stem + suffix);
	}

	// Optional headless smoke-test mode: `snesgame.exe --headless <frames>` runs
	// the embedded ROM/cache without creating a window or audio device. Used to
	// verify packaged ReleaseSNES builds on machines where a desktop window must
	// not be opened.
	int headlessFramesFromCommandLine() {
		int argc = 0;
		LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
		if (!argv) {
			return 0;
		}
		int frames = 0;
		for (int i = 1; i + 1 < argc; ++i) {
			if (wcscmp(argv[i], L"--headless") == 0) {
				const long parsed = wcstol(argv[i + 1], nullptr, 10);
				if (parsed > 0) {
					frames = static_cast<int>(parsed);
				}
			}
		}
		LocalFree(argv);
		return frames;
	}

	std::string ownExecutablePath() {
		wchar_t buf[32768] {};
		const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(32768));
		return n ? toUtf8(buf) : std::string {};
	}

	int showError(const std::wstring &text) {
		MessageBoxW(nullptr, text.c_str(), L"Retro Recomp - SNES", MB_ICONERROR);
		return 1;
	}

	struct WindowedPlacement {
		int x = 0;
		int y = 0;
		int width = 0;
		int height = 0;
		int clientWidth = 0;
		int clientHeight = 0;
	};

	RECT monitorWorkArea(HMONITOR monitor) {
		MONITORINFO info {};
		info.cbSize = sizeof(info);
		if (monitor && GetMonitorInfoW(monitor, &info)) {
			return info.rcWork;
		}
		return RECT { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
	}

	// Computes an outer window rectangle for `Window` mode that fits the monitor
	// work area (including caption/borders) and keeps the requested aspect ratio.
	WindowedPlacement fitWindowedPlacement(int clientWidth, int clientHeight, DWORD exStyle, const RECT &work) {
		RECT probe { 0, 0, clientWidth, clientHeight };
		AdjustWindowRectEx(&probe, WS_OVERLAPPEDWINDOW, FALSE, exStyle);
		const int frameWidth = (probe.right - probe.left) - clientWidth;
		const int frameHeight = (probe.bottom - probe.top) - clientHeight;
		const WindowClientSize fit = clampWindowedClientSize(
			clientWidth, clientHeight, frameWidth, frameHeight,
			work.right - work.left, work.bottom - work.top
		);
		RECT outer { 0, 0, fit.width, fit.height };
		AdjustWindowRectEx(&outer, WS_OVERLAPPEDWINDOW, FALSE, exStyle);
		WindowedPlacement p;
		p.clientWidth = fit.width;
		p.clientHeight = fit.height;
		p.width = outer.right - outer.left;
		p.height = outer.bottom - outer.top;
		p.x = work.left + (work.right - work.left - p.width) / 2;
		p.y = work.top + (work.bottom - work.top - p.height) / 2;
		return p;
	}

	void setWindowMode(HWND hwnd, GameRenderer &renderer, PresentationSettings &settings, WindowMode mode, WindowMode &currentMode) {
		if (currentMode == mode) {
			return;
		}
		// Exclusive fullscreen must be released before changing styles/sizes.
		if (currentMode == WindowMode::Fullscreen) {
			renderer.fullscreen(false);
		}
		switch (mode) {
			case WindowMode::Fullscreen:
				SetWindowLongPtrW(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
				renderer.fullscreen(true);
				break;
			case WindowMode::Borderless: {
				SetWindowLongPtrW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
				const HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
				MONITORINFO info {};
				info.cbSize = sizeof(info);
				if (GetMonitorInfoW(monitor, &info)) {
					SetWindowPos(hwnd, HWND_TOP, info.rcMonitor.left, info.rcMonitor.top, info.rcMonitor.right - info.rcMonitor.left, info.rcMonitor.bottom - info.rcMonitor.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
				}
				break;
			}
			case WindowMode::Window: {
				SetWindowLongPtrW(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
				const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
				const RECT work = monitorWorkArea(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST));
				const WindowedPlacement p = fitWindowedPlacement(settings.windowWidth, settings.windowHeight, exStyle, work);
				SetWindowPos(hwnd, nullptr, p.x, p.y, p.width, p.height, SWP_NOZORDER | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
				break;
			}
		}
		currentMode = mode;
		settings.windowMode = mode;
	}

	void applyAudioOptions(SnesMachine &machine, const SnesSettings &settings) {
		machine.setSoundVolumes(settings.musicVolume, settings.sfxVolume);
		machine.setHighQualityAudio(settings.highQualityAudio);
		machine.setBassBoost(settings.bassBoost);
		machine.audioMixer().setVolume(settings.volume);
	}

	void openExtras(HINSTANCE instance, HWND hwnd, GameRenderer &renderer, SnesMachine &machine, WasapiAudio &audio, SnesSettings &settings, WindowMode &currentMode, const std::string &settingsPath, const SnesRom &rom, const std::string &cachePath) {
		const PresentationSettings before = settings;
		if (settings.audioEnabled) {
			audio.stop();
		}
		SnesSettings edited = settings;
		static_assert(kSnesActionCount <= kControllerActionCapacity);
		EditableControllerBindings controls;
		controls.platform = ControllerPlatform::Snes;
		for (int p = 0; p < kControllerPlayerCount; ++p) {
			for (int a = 0; a < kSnesActionCount; ++a) {
				controls.keyboardVk[p][a] = edited.playerBindings[p].keyboardVk[a];
				controls.xinputMask[p][a] = edited.playerBindings[p].xinputMask[a];
				controls.sonyMask[p][a] = edited.playerBindings[p].sonyMask[a];
			}
		}
		const bool accepted = showSettings(instance, hwnd, edited, L"Extras", &controls, rom.sha256 == kSfa2UsaSha256);
		if (accepted) {
			for (int p = 0; p < kControllerPlayerCount; ++p) {
				for (int a = 0; a < kSnesActionCount; ++a) {
					edited.playerBindings[p].keyboardVk[a] = controls.keyboardVk[p][a];
					edited.playerBindings[p].xinputMask[a] = controls.xinputMask[p][a];
					edited.playerBindings[p].sonyMask[a] = controls.sonyMask[p][a];
				}
			}
			if (before.windowMode == WindowMode::Window && edited.windowMode == WindowMode::Window && (edited.windowWidth != before.windowWidth || edited.windowHeight != before.windowHeight)) {
				const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
				const RECT work = monitorWorkArea(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST));
				const WindowedPlacement p = fitWindowedPlacement(
					edited.windowWidth, edited.windowHeight, exStyle, work
				);
				SetWindowPos(hwnd, nullptr, p.x, p.y, p.width, p.height, SWP_NOZORDER | SWP_NOACTIVATE);
			}
			settings = edited;
			if (settings.windowMode != currentMode) {
				setWindowMode(hwnd, renderer, settings, settings.windowMode, currentMode);
			}
			if (!renderer.setProfile(settings.graphicsProfile, settings.dlssMode)) {
				Log::instance().write(LogLevel::Error, "Could not apply graphics profile");
			} else if (currentMode == WindowMode::Fullscreen) {
				renderer.fullscreen(true);
			}
			Log::instance().write(LogLevel::Info, "Renderer: " + renderer.statusText());
			if (before.applySfa2Patches != settings.applySfa2Patches) {
				machine.setApplySfa2Patches(settings.applySfa2Patches);
				if (!machine.loadRom(rom)) {
					Log::instance().write(LogLevel::Warn, "Could not reload the SNES ROM after changing the SFA2 patches");
				} else {
					const SnesCacheResult cache = loadSnesCache(machine.jit(), rom, cachePath);
					Log::instance().write(LogLevel::Info, std::string("SFA2 patches: ") + (machine.sfa2PatchesActive() ? "applied" : "off/unavailable") + " (game reset; native cache " + (cache.ok ? "reloaded " + std::to_string(cache.entries) + " blocks" : "not reloaded") + ")");
				}
			}
			applyAudioOptions(machine, settings);
			Log::instance().setDebugEnabled(settings.debugLogging);
			if (!settings.save(settingsPath)) {
				Log::instance().write(LogLevel::Warn, "Could not save in-game settings to " + settingsPath);
			}
			Log::instance().write(LogLevel::Info, "Extras: settings applied");
		}
		if (settings.audioEnabled) {
			if (audio.start(&machine.audioMixer(), true)) {
				machine.audioMixer().setVolume(settings.volume);
			} else {
				Log::instance().write(LogLevel::Warn, "Audio restart failed: " + audio.error());
			}
		} else {
			audio.stop();
		}
		applyAudioOptions(machine, settings);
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
					if (w > 0 && h > 0) {
						g_renderer->resize(w, h);
					}
				}
				return 0;
			case WM_GETMINMAXINFO: {
				auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
				RECT r { 0, 0, kMinWindowWidth, kMinWindowHeight };
				AdjustWindowRectEx(&r, static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE)), FALSE, static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE)));
				mmi->ptMinTrackSize.x = r.right - r.left;
				mmi->ptMinTrackSize.y = r.bottom - r.top;
				return 0;
			}
			case WM_INPUT:
				handleSonyRawInput(lp);
				return DefWindowProcW(hwnd, msg, wp, lp);
			case WM_SYSCOMMAND:
				if ((wp & 0xFFF0) == kExtrasCommand) {
					g_settingsRequested = true;
					return 0;
				}
				return DefWindowProcW(hwnd, msg, wp, lp);
			case WM_SYSKEYDOWN:
			case WM_KEYDOWN:
				if (wp == VK_F2) {
					g_settingsRequested = true;
				}
				if (wp == VK_F11 && (lp & (1 << 30)) == 0) {
					g_windowModeToggle = true;
				}
				if (wp == VK_F6 && (lp & (1 << 30)) == 0) {
					g_saveSlotDelta = -1;
					return 0;
				}
				if (wp == VK_F7 && (lp & (1 << 30)) == 0) {
					g_saveSlotDelta = 1;
					return 0;
				}
				if (wp == VK_F8 && (lp & (1 << 30)) == 0) {
					g_saveStateRequested = true;
					return 0;
				}
				if (wp == VK_F9 && (lp & (1 << 30)) == 0) {
					g_loadStateRequested = true;
					return 0;
				}
				if (wp == VK_ESCAPE && (lp & (1 << 30)) == 0) {
					DestroyWindow(hwnd);
					return 0;
				}
				return 0;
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
	if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
		SetProcessDPIAware();
	}
	INITCOMMONCONTROLSEX icc {};
	icc.dwSize = sizeof(icc);
	icc.dwICC = ICC_STANDARD_CLASSES | ICC_BAR_CLASSES;
	InitCommonControlsEx(&icc);
	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

	const std::string exeDir = executableDirectory();
	const std::string settingsPath = joinPath(exeDir, "settings.ini");
	SnesSettings settings;
	settings.load(settingsPath);
	Log::instance().setFile(joinPath(exeDir, "game.log"));
	Log::instance().setDebugEnabled(settings.debugLogging);
	Log::instance().write(LogLevel::Info, "SNES game starting");
	Log::instance().write(LogLevel::Info, "Settings: window=" + std::to_string(settings.windowWidth) + "x" + std::to_string(settings.windowHeight) + " mode=" + std::to_string(static_cast<int>(settings.windowMode)) + " vsync=" + (settings.vsync ? "1" : "0") + " integerScale=" + (settings.integerScale ? "1" : "0") + " wideScreen=" + (settings.wideScreen ? "1" : "0") + " fillWindow=" + (settings.fillWindow ? "1" : "0") + " antiAliasing=" + std::to_string(static_cast<int>(settings.antiAliasing)) + " graphicsProfile=" + std::to_string(static_cast<int>(settings.graphicsProfile)) + " dlssMode=" + std::to_string(static_cast<int>(settings.dlssMode)) + " applySfa2Patches=" + (settings.applySfa2Patches ? "1" : "0"));

	const std::string ownPath = ownExecutablePath();
	const SnesEmbeddedRom embedded = readEmbeddedSnesRom(ownPath);
	if (!embedded.present || embedded.data.empty()) {
		CoUninitialize();
		return showError(L"No embedded SNES ROM (SNESROM1 trailer) found in this executable.");
	}
	Log::instance().write(LogLevel::Info, "Using embedded SNES ROM (" + std::to_string(embedded.data.size()) + " bytes)");

	SnesRom rom;
	if (!rom.loadFromMemory(embedded.data, "embedded.sfc")) {
		CoUninitialize();
		return showError(L"The embedded SNES ROM is not a valid SNES image.");
	}
	Log::instance().write(LogLevel::Info, "ROM: " + rom.info.title + " (" + snesMapModeName(rom.info.mapMode) + ", " + std::to_string(rom.size()) + " bytes)");
	// SNES game identity is intentionally separate from Mega Drive GameId.
	const SnesGameId gameId = identifySnesGame(rom.sha256);
	Log::instance().write(LogLevel::Info, std::string("SNES game id: ") + snesGameIdName(gameId));

	SnesMachine machine;
	machine.setApplySfa2Patches(settings.applySfa2Patches);
	if (!machine.loadRom(rom)) {
		CoUninitialize();
		return showError(L"Could not map the embedded SNES ROM.");
	}
	if (settings.applySfa2Patches) {
		Log::instance().write(LogLevel::Info, std::string("SFA2 patches: ") + (machine.sfa2PatchesActive() ? "applied" : "not applicable to this ROM"));
	}

	// Persistent native cache next to the executable: snes_cache/<key>.snc.
	const std::string cacheDir = joinPath(exeDir, kSnesCacheDirName);
	const std::string cachePath = joinPath(cacheDir, snesCacheKey(rom.sha256, "cpu65c816-v1", "x64") + kSnesCacheExtension);
	{
		const SnesCacheResult cache = loadSnesCache(machine.jit(), rom, cachePath);
		if (cache.ok) {
			Log::instance().write(LogLevel::Info, "Native cache loaded: " + std::to_string(cache.entries) + " blocks");
		} else {
			Log::instance().write(LogLevel::Info, "No usable native cache (" + cache.error + "); compiling on demand");
		}
	}

	// Persistent cartridge saves live in <exeDir>/saves/<game>.srm; legacy
	// <exeDir>/<game>.srm is still read. Save states use
	// <exeDir>/saves/<game>_slot1..8.state (F8 save, F9 load, F6/F7 slot).
	const std::string saveStem = gameSaveStem(rom);
	const std::string saveDir = joinPath(exeDir, "saves");
	const std::string sramPath = machine.bus().sram().empty() ? std::string {} : joinPath(saveDir, saveStem + ".srm");
	if (!sramPath.empty()) {
		bool loaded = machine.bus().loadSramFile(sramPath);
		if (!loaded) {
			const std::string legacy = joinPath(exeDir, saveStem + ".srm");
			loaded = machine.bus().loadSramFile(legacy);
			if (loaded) {
				Log::instance().write(LogLevel::Info, "SRAM loaded from legacy path: " + legacy);
			}
		} else {
			Log::instance().write(LogLevel::Info, "SRAM loaded: " + sramPath);
		}
	}

	if (const int headlessFrames = headlessFramesFromCommandLine(); headlessFrames > 0) {
		applyAudioOptions(machine, settings);
		for (int frame = 0; frame < headlessFrames; ++frame) {
			machine.runFrame(0);
		}
		if (!sramPath.empty() && machine.bus().sramDirty()) {
			machine.bus().saveSramFile(sramPath);
		}
		u32 nonBlack = 0;
		for (u32 px : machine.framebuffer().pixels) {
			if ((px & 0x00FFFFFF) != 0) {
				++nonBlack;
			}
		}
		Log::instance().write(
			LogLevel::Info,
			"Headless run: frames=" + std::to_string(headlessFrames) + " nonblack=" + std::to_string(nonBlack) + " jit_failures=" + std::to_string(machine.jitStats().compileFailures) + " audio_frames=" + std::to_string(machine.apu().audioFrames())
		);
		CoUninitialize();
		return nonBlack > 0 ? 0 : 1;
	}

	WNDCLASSEXW wc {};
	wc.cbSize = sizeof wc;
	wc.style = CS_HREDRAW | CS_VREDRAW;
	wc.lpfnWndProc = wndProc;
	wc.hInstance = instance;
	wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	wc.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
	wc.lpszClassName = L"RetroRecompSnesGame";
	// The generic game icon (id 2) compiled from resources/snesgame.rc.
	wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(RETRO_ICON_GAME));
	if (!wc.hIcon) {
		wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
	}
	wc.hIconSm = reinterpret_cast<HICON>(
		LoadImageW(instance, MAKEINTRESOURCEW(RETRO_ICON_GAME), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR)
	);
	if (!wc.hIconSm) {
		wc.hIconSm = wc.hIcon;
	}
	RegisterClassExW(&wc);

	// Create the standard window first, centred on the primary work area.
	const HMONITOR primaryMonitor = MonitorFromPoint(POINT { 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
	const WindowedPlacement initialPlacement = fitWindowedPlacement(
		settings.windowWidth, settings.windowHeight, 0, monitorWorkArea(primaryMonitor)
	);
	std::wstring baseTitle = toWide(rom.info.title.empty() ? "SNES" : rom.info.title) + L" - Retro Recomp (SNES)";
	HWND hwnd = CreateWindowExW(0, wc.lpszClassName, (baseTitle + L" | F2 Extras").c_str(), WS_OVERLAPPEDWINDOW | WS_VISIBLE, initialPlacement.x, initialPlacement.y, initialPlacement.width, initialPlacement.height, nullptr, nullptr, instance, nullptr);
	if (!hwnd) {
		CoUninitialize();
		return showError(L"Failed to create the game window.");
	}
	registerSonyRawInput(hwnd);
	if (HMENU sysMenu = GetSystemMenu(hwnd, FALSE)) {
		AppendMenuW(sysMenu, MF_SEPARATOR, 0, nullptr);
		AppendMenuW(sysMenu, MF_STRING, kExtrasCommand, L"Extras...\tF2");
	}

	GameRenderer renderer;
	if (!renderer.init(hwnd, initialPlacement.clientWidth, initialPlacement.clientHeight, settings.vsync, settings.graphicsProfile, settings.dlssMode)) {
		DestroyWindow(hwnd);
		CoUninitialize();
		return showError(L"Graphics renderer initialization failed (Direct3D 11/12).");
	}
	Log::instance().write(LogLevel::Info, "Renderer: " + renderer.statusText());
	g_renderer = &renderer;
	g_rendererReady = true;
	WindowMode currentMode = WindowMode::Window;
	if (settings.windowMode != WindowMode::Window) {
		setWindowMode(hwnd, renderer, settings, settings.windowMode, currentMode);
	}

	// 320x224 presentation staging texture: SNES 256x224 centred with side
	// borders matching the renderer's clear colour so letterboxed margins blend
	// with the background; present() crops the borders when filling the window.
	std::vector<u32> stage(static_cast<size_t>(kStageWidth) * kSourceHeight, 0xFF050508u);

	WasapiAudio audio;
	applyAudioOptions(machine, settings);
	if (settings.audioEnabled) {
		if (audio.start(&machine.audioMixer(), true)) {
			Log::instance().write(LogLevel::Info, "Audio: WASAPI output started at " + std::to_string(kAudioSampleRate) + " Hz (music " + std::to_string(settings.musicVolume) + "%, effects " + std::to_string(settings.sfxVolume) + "%)");
		} else {
			Log::instance().write(LogLevel::Warn, "Audio initialization failed: " + audio.error());
		}
		machine.audioMixer().setVolume(settings.volume);
	} else {
		Log::instance().write(LogLevel::Info, "Audio: disabled in settings");
	}

	timeBeginPeriod(1);
	LARGE_INTEGER freq, start, now;
	QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&start);
	// Native frame interval: 59.92 Hz NTSC or 50 Hz PAL depending on the
	// cartridge region header reported by the machine.
	const double frameSeconds = 1.0 / machine.frameRate();
	double nextFrame = 0.0;
	double lastTitleTime = 0.0;
	u32 titleFrames = 0;
	u64 frames = 0;
	bool quit = false;
	while (!quit) {
		MSG msg;
		while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
			if (msg.message == WM_QUIT) {
				quit = true;
				break;
			}
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
		if (quit) {
			break;
		}

		const SnesInputResult input = pollSnesInput(GetForegroundWindow() == hwnd, settings.playerBindings);
		if (input.settings || g_settingsRequested) {
			g_settingsRequested = false;
			openExtras(instance, hwnd, renderer, machine, audio, settings, currentMode, settingsPath, rom, cachePath);
			QueryPerformanceCounter(&now);
			continue;
		}
		if (g_windowModeToggle) {
			g_windowModeToggle = false;
			const WindowMode next = currentMode == WindowMode::Window ? WindowMode::Borderless : currentMode == WindowMode::Borderless ? WindowMode::Fullscreen
																																	   : WindowMode::Window;
			setWindowMode(hwnd, renderer, settings, next, currentMode);
			settings.save(settingsPath);
		}
		if (g_saveSlotDelta != 0) {
			const int delta = g_saveSlotDelta;
			g_saveSlotDelta = 0;
			g_saveSlot = ((g_saveSlot - 1 + delta + kSaveStateSlotCount) % kSaveStateSlotCount) + 1;
			Log::instance().write(LogLevel::Info, "Save state slot selected: " + std::to_string(g_saveSlot));
		}
		if (g_saveStateRequested) {
			g_saveStateRequested = false;
			if (!sramPath.empty() && machine.bus().sramDirty()) {
				machine.bus().saveSramFile(sramPath);
			}
			std::string stateError;
			const std::string statePath = saveStateSlotPath(saveDir, saveStem, g_saveSlot);
			if (machine.saveStateToFile(statePath, stateError)) {
				Log::instance().write(LogLevel::Info, "Save state slot " + std::to_string(g_saveSlot) + " saved: " + statePath);
			} else {
				Log::instance().write(LogLevel::Warn, "Could not save state slot " + std::to_string(g_saveSlot) + ": " + stateError);
			}
		}
		if (g_loadStateRequested) {
			g_loadStateRequested = false;
			std::string stateError;
			const std::string statePath = saveStateSlotPath(saveDir, saveStem, g_saveSlot);
			if (machine.loadStateFromFile(statePath, stateError)) {
				applyAudioOptions(machine, settings);
				Log::instance().write(LogLevel::Info, "Save state slot " + std::to_string(g_saveSlot) + " loaded: " + statePath);
			} else {
				Log::instance().write(LogLevel::Warn, "Could not load state slot " + std::to_string(g_saveSlot) + ": " + stateError);
			}
		}
		if (input.reset) {
			if (!sramPath.empty() && machine.bus().sramDirty()) {
				machine.bus().saveSramFile(sramPath);
			}
			machine.reset();
		}

		machine.runFrame(input.pad1, input.pad2);
		if (!sramPath.empty() && machine.bus().sramDirty() && (frames % 120u) == 0u) {
			if (!machine.bus().saveSramFile(sramPath)) {
				Log::instance().write(LogLevel::Warn, "Could not save SRAM: " + sramPath);
			}
		}
		const SnesFramebuffer &fb = machine.framebuffer();
		for (int y = 0; y < kSourceHeight; ++y) {
			std::memcpy(stage.data() + static_cast<size_t>(y) * kStageWidth + 32, fb.data() + static_cast<size_t>(y) * fb.width(), static_cast<size_t>(kSourceWidth) * sizeof(u32));
		}
		renderer.upload(stage.data(), kStageWidth, kSourceHeight, &fb.scene, 32, 0);
		RECT client {};
		GetClientRect(hwnd, &client);
		const int clientW = client.right - client.left;
		const int clientH = client.bottom - client.top;
		// Present only the rows the PPU actually displayed this frame. SF2 and
		// SFA2 force blank on the top/bottom overscan rows; passing the active
		// band lets the renderer crop those black bars (and lets Fill Window
		// stretch the visible picture to the window without bars).
		renderer.present(settings.vsync, settings.integerScale, settings.wideScreen, settings.fillWindow, clientW, clientH, static_cast<int>(settings.antiAliasing), false, false, false, kSourceWidth, fb.activeTop, fb.activeHeight());
		++frames;

		QueryPerformanceCounter(&now);
		const double elapsed = static_cast<double>(now.QuadPart - start.QuadPart) / static_cast<double>(freq.QuadPart);
		++titleFrames;
		if (elapsed - lastTitleTime >= 1.0) {
			const double fps = titleFrames / (elapsed - lastTitleTime);
			titleFrames = 0;
			lastTitleTime = elapsed;
			wchar_t titleBuf[384] {};
			const std::wstring resLabel = renderer.resolutionLabel(kSourceWidth, kSourceHeight);
			if (settings.showFps) {
				std::swprintf(titleBuf, sizeof(titleBuf) / sizeof(titleBuf[0]), L"%ls | %.1f FPS | %ls | frame %llu | State %d | F2 Extras", baseTitle.c_str(), fps, resLabel.c_str(), static_cast<unsigned long long>(frames), g_saveSlot);
			} else {
				std::swprintf(titleBuf, sizeof(titleBuf) / sizeof(titleBuf[0]), L"%ls | %ls | State %d | F2 Extras", baseTitle.c_str(), resLabel.c_str(), g_saveSlot);
			}
			SetWindowTextW(hwnd, titleBuf);
		}
		nextFrame += frameSeconds;
		if (elapsed - nextFrame > 0.25) {
			nextFrame = elapsed;
		}
		const double sleepMs = (nextFrame - elapsed) * 1000.0;
		if (sleepMs > 0.25) {
			Sleep(static_cast<DWORD>(sleepMs > 2.0 ? sleepMs - 1.0 : 1.0));
		}
	}
	timeEndPeriod(1);
	audio.stop();
	if (!sramPath.empty() && machine.bus().sramDirty()) {
		if (!machine.bus().saveSramFile(sramPath)) {
			Log::instance().write(LogLevel::Warn, "Could not save SRAM on exit: " + sramPath);
		}
	}
	g_rendererReady = false;
	g_renderer = nullptr;

	// Persist runtime-discovered blocks back into the cache.
	ensureDirectory(cacheDir);
	std::string cacheError;
	const bool saved = saveSnesCache(machine.jit(), machine.bus(), rom, cachePath, cacheError);
	Log::instance().write(LogLevel::Info, std::string("Game stats: frames=") + std::to_string(frames) + " jit_blocks=" + std::to_string(machine.jit().blocks().size()) + " cache_saved=" + (saved ? "1" : "0") + (saved ? "" : (" (" + cacheError + ")")) + " audio_underruns=" + std::to_string(audio.underrunFrames()));
	renderer.shutdown();
	CoUninitialize();
	return 0;
}
