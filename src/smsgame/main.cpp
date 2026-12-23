// smsgame - standalone Sega Master System host (experimental).
//
// usage: smsgame <rom.sms>
//
// Runs the experimental SMS core (Z80 main CPU, Mode 4 VDP, SN76489 PSG,
// Sega mapper), presents the 256x192/224/240 picture through the shared
// GameRenderer and outputs PSG audio through WASAPI. F2 (or Back+Start /
// Share+Options / L3+R3) opens the Extras panel; the Master System Pause
// button is a remappable action that raises the Z80 NMI.
#include "common/game_settings.h"
#include "common/log.h"
#include "common/paths.h"
#include "common/resource_ids.h"
#include "core/mastersystem/embedded_rom.h"
#include "core/mastersystem/input.h"
#include "core/mastersystem/settings.h"
#include "core/mastersystem/machine.h"
#include "launcher/settings_dialog.h"
#include "renderer/game_renderer.h"
#include "renderer/input_device.h"
#include "renderer/wasapi_audio.h"
#include <windows.h>
#include <commctrl.h>
#include <mmsystem.h>
#include <objbase.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::mastersystem;

namespace {

	constexpr UINT kExtrasCommand = 0x9000;
	constexpr double kSmsFrameRate = 59.92;
	GameRenderer* g_renderer = nullptr;
	bool g_rendererReady = false;
	bool g_settingsRequested = false;
	bool g_windowModeToggle = false;

	std::string ownExecutablePath() {
		wchar_t buf[32768] {};
		const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(32768));
		return n ? toUtf8(buf) : std::string {};
	}

	std::string romPathFromCommandLine() {
		int argc = 0;
		LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
		std::string result;
		if (argv) {
			for (int i = 1; i < argc; ++i) {
				const std::wstring arg = argv[i];
				if (!arg.empty() && arg[0] != L'-') {
					result = toUtf8(arg);
					break;
				}
			}
			LocalFree(argv);
		}
		return result;
	}

	int showError(const std::wstring& text) {
		MessageBoxW(nullptr, text.c_str(), L"Retro Recomp - Master System", MB_ICONERROR);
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

	WindowedPlacement fitWindowedPlacement(int clientWidth, int clientHeight, DWORD exStyle, const RECT& work) {
		RECT probe { 0, 0, clientWidth, clientHeight };
		AdjustWindowRectEx(&probe, WS_OVERLAPPEDWINDOW, FALSE, exStyle);
		const int frameWidth = (probe.right - probe.left) - clientWidth;
		const int frameHeight = (probe.bottom - probe.top) - clientHeight;
		const WindowClientSize fit = clampWindowedClientSize(clientWidth, clientHeight, frameWidth, frameHeight, work.right - work.left, work.bottom - work.top);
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

	void setWindowMode(HWND hwnd, GameRenderer& renderer, PresentationSettings& settings, WindowMode mode, WindowMode& currentMode) {
		if (currentMode == mode) {
			return;
		}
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

	void applyAudioOptions(SmsMachine& machine, const SmsSettings& settings) {
		machine.setSoundVolume((settings.musicVolume + settings.sfxVolume) / 2);
		machine.audioMixer().setVolume(settings.volume);
	}

	void openExtras(HINSTANCE instance, HWND hwnd, GameRenderer& renderer, SmsMachine& machine, WasapiAudio& audio, SmsSettings& settings, WindowMode& currentMode, const std::string& settingsPath) {
		const PresentationSettings before = settings;
		if (settings.audioEnabled) {
			audio.stop();
		}
		SmsSettings edited = settings;
		EditableControllerBindings controls;
		controls.platform = ControllerPlatform::MasterSystem;
		for (int p = 0; p < kControllerPlayerCount; ++p) {
			for (int a = 0; a < kSmsActionCount; ++a) {
				controls.keyboardVk[p][a] = edited.playerBindings[p].keyboardVk[a];
				controls.xinputMask[p][a] = edited.playerBindings[p].xinputMask[a];
				controls.sonyMask[p][a] = edited.playerBindings[p].sonyMask[a];
			}
		}
		const bool accepted = showSettings(instance, hwnd, edited, L"Extras", &controls, false);
		if (accepted) {
			for (int p = 0; p < kControllerPlayerCount; ++p) {
				for (int a = 0; a < kSmsActionCount; ++a) {
					edited.playerBindings[p].keyboardVk[a] = controls.keyboardVk[p][a];
					edited.playerBindings[p].xinputMask[a] = controls.xinputMask[p][a];
					edited.playerBindings[p].sonyMask[a] = controls.sonyMask[p][a];
				}
			}
			if (before.windowMode == WindowMode::Window && edited.windowMode == WindowMode::Window && (edited.windowWidth != before.windowWidth || edited.windowHeight != before.windowHeight)) {
				const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
				const RECT work = monitorWorkArea(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST));
				const WindowedPlacement p = fitWindowedPlacement(edited.windowWidth, edited.windowHeight, exStyle, work);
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
	// Prefer a settings.ini beside the executable, but fall back to the
	// project-root file the launcher edits when the host runs from the build
	// tree (no per-ROM release folder exists for SMS yet).
	std::string settingsPath = joinPath(exeDir, "settings.ini");
	{
		std::error_code settingsEc;
		if (!std::filesystem::exists(toWide(settingsPath), settingsEc)) {
			const std::string root = findProjectRoot();
			const std::string rootSettings = root.empty() ? std::string() : joinPath(root, "settings.ini");
			if (!rootSettings.empty() && std::filesystem::exists(toWide(rootSettings), settingsEc)) {
				settingsPath = rootSettings;
			}
		}
	}
	SmsSettings settings;
	settings.load(settingsPath);
	Log::instance().setFile(joinPath(exeDir, "game.log"));
	Log::instance().setDebugEnabled(settings.debugLogging);
	Log::instance().write(LogLevel::Info, "Master System game starting");

	// A self-contained ReleaseSMS executable carries its ROM in an SMSROM01
	// trailer; otherwise the ROM path comes from the command line.
	const SmsEmbeddedRom embedded = readEmbeddedSmsRom(ownExecutablePath());
	std::string romPath = romPathFromCommandLine();
	if (!embedded.present && romPath.empty()) {
		CoUninitialize();
		return showError(L"No Master System ROM supplied.\n\nUsage: smsgame <rom.sms>");
	}
	SmsMachine machine;
	std::string error;
	if (embedded.present) {
		SmsRom rom;
		if (!rom.loadFromMemory(embedded.data, "embedded.sms") || !machine.loadRom(std::move(rom), &error)) {
			Log::instance().write(LogLevel::Error, "Embedded ROM load failed: " + error);
			CoUninitialize();
			return showError(toWide(error.empty() ? std::string("embedded Master System ROM is invalid") : error));
		}
	} else {
		std::error_code ec;
		if (!std::filesystem::exists(toWide(romPath), ec)) {
			// Also look next to the executable / in the project root.
			const std::string name = fileName(romPath);
			for (const std::string& dir : { exeDir, findProjectRoot() }) {
				if (dir.empty()) {
					continue;
				}
				const std::string candidate = joinPath(dir, name);
				if (std::filesystem::exists(toWide(candidate), ec)) {
					romPath = candidate;
					break;
				}
			}
		}
		if (!machine.loadRom(romPath, &error)) {
			Log::instance().write(LogLevel::Error, "ROM load failed: " + error);
			CoUninitialize();
			return showError(toWide(error));
		}
	}
	Log::instance().write(LogLevel::Info, "ROM: " + machine.rom().info().fileName + " (" + std::to_string(machine.rom().info().romSize) + " bytes, " + machine.rom().info().regionName + ")");
	applyAudioOptions(machine, settings);

	WNDCLASSEXW wc {};
	wc.cbSize = sizeof wc;
	wc.style = CS_HREDRAW | CS_VREDRAW;
	wc.lpfnWndProc = wndProc;
	wc.hInstance = instance;
	wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	wc.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
	wc.lpszClassName = L"RetroRecompSmsGame";
	wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(RETRO_ICON_GAME));
	if (!wc.hIcon) {
		wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
	}
	wc.hIconSm = reinterpret_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(RETRO_ICON_GAME), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
	if (!wc.hIconSm) {
		wc.hIconSm = wc.hIcon;
	}
	RegisterClassExW(&wc);

	const HMONITOR primaryMonitor = MonitorFromPoint(POINT { 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
	const WindowedPlacement initialPlacement = fitWindowedPlacement(settings.windowWidth, settings.windowHeight, 0, monitorWorkArea(primaryMonitor));
	const std::wstring baseTitle = L"Master System - Retro Recomp (SMS)";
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

	std::vector<u32> rgba;
	SceneMetadata scene;
	WasapiAudio audio;
	if (settings.audioEnabled) {
		if (audio.start(&machine.audioMixer(), true)) {
			Log::instance().write(LogLevel::Info, "Audio: WASAPI output started at " + std::to_string(kAudioSampleRate) + " Hz");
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
	const double frameSeconds = 1.0 / kSmsFrameRate;
	double nextFrame = 0.0;
	double lastTitleTime = 0.0;
	u32 titleFrames = 0;
	u64 frames = 0;
	bool quit = false;
	bool pauseHeld = false;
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

		const SmsInputResult input = pollSmsInput(GetForegroundWindow() == hwnd, settings.playerBindings);
		if (input.settings || g_settingsRequested) {
			g_settingsRequested = false;
			openExtras(instance, hwnd, renderer, machine, audio, settings, currentMode, settingsPath);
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
		if (input.reset) {
			machine.reset();
		}
		// Map actions: directions + two buttons to both players; Pause is a
		// console button (NMI) shared by the pad.
		for (int p = 0; p < 2; ++p) {
			const u16 mask = input.actionMasks[p];
			machine.setButton(p, SmsBus::ButtonUp, (mask & (1u << SmsPA_Up)) != 0);
			machine.setButton(p, SmsBus::ButtonDown, (mask & (1u << SmsPA_Down)) != 0);
			machine.setButton(p, SmsBus::ButtonLeft, (mask & (1u << SmsPA_Left)) != 0);
			machine.setButton(p, SmsBus::ButtonRight, (mask & (1u << SmsPA_Right)) != 0);
			machine.setButton(p, SmsBus::Button1, (mask & (1u << SmsPA_Button1)) != 0);
			machine.setButton(p, SmsBus::Button2, (mask & (1u << SmsPA_Button2)) != 0);
			const bool pause = ((input.actionMasks[0] | input.actionMasks[1]) & (1u << SmsPA_Pause)) != 0;
			if (pause != pauseHeld) {
				machine.setPause(pause);
				pauseHeld = pause;
			}
		}

		machine.runFrame();
		int width = 0, height = 0;
		machine.renderFrame(rgba, width, height);
		scene.reset(width, height);
		for (int y = 0; y < height; ++y) {
			for (int x = 0; x < width; ++x) {
				ScenePixel& p = scene.at(x, y);
				p.layer = static_cast<u8>(SceneLayer::Layer0);
				p.depth = 128;
				p.layers = sceneLayerBit(SceneLayer::Layer0);
				p.flags = SceneFlags::Opaque;
			}
		}
		renderer.upload(rgba.data(), width, height, &scene, 0, 0);
		RECT client {};
		GetClientRect(hwnd, &client);
		renderer.present(settings.vsync, settings.integerScale, settings.wideScreen, settings.fillWindow, client.right - client.left, client.bottom - client.top, static_cast<int>(settings.antiAliasing), false, false, false, width, 0, height);
		++frames;

		QueryPerformanceCounter(&now);
		const double elapsed = static_cast<double>(now.QuadPart - start.QuadPart) / static_cast<double>(freq.QuadPart);
		++titleFrames;
		if (elapsed - lastTitleTime >= 1.0) {
			const double fps = titleFrames / (elapsed - lastTitleTime);
			titleFrames = 0;
			lastTitleTime = elapsed;
			wchar_t titleBuf[384] {};
			const std::wstring resLabel = renderer.resolutionLabel(width, height);
			if (settings.showFps) {
				std::swprintf(titleBuf, sizeof(titleBuf) / sizeof(titleBuf[0]), L"%ls | %.1f FPS | %ls | frame %llu | F2 Extras", baseTitle.c_str(), fps, resLabel.c_str(), static_cast<unsigned long long>(frames));
			} else {
				std::swprintf(titleBuf, sizeof(titleBuf) / sizeof(titleBuf[0]), L"%ls | %ls | F2 Extras", baseTitle.c_str(), resLabel.c_str());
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
	g_rendererReady = false;
	g_renderer = nullptr;
	Log::instance().write(LogLevel::Info, "Game stats: frames=" + std::to_string(frames) + " audio_underruns=" + std::to_string(audio.underrunFrames()));
	renderer.shutdown();
	CoUninitialize();
	return 0;
}
