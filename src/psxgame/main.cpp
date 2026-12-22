// psxgame - standalone PlayStation game host (experimental).
//
// Reads the PSX disc image embedded in this executable's PSXCD100 trailer,
// loads the matching `.psxc` native cache from psx_cache/ next to the
// executable, boots the machine with a user-supplied 512 KiB BIOS image, and
// presents the GPU framebuffer through the shared GameRenderer (Classic D3D11
// or Enhanced/RTX D3D12). Settings and PlayStation controller bindings come
// from settings.ini. F2 (or Back+Start / Share+Options / L3+R3) opens Extras.
#include "common/game_settings.h"
#include "common/log.h"
#include "common/paths.h"
#include "common/resource_ids.h"
#include "launcher/settings_dialog.h"
#include "renderer/game_renderer.h"
#include "renderer/input_device.h"
#include "renderer/wasapi_audio.h"
#include "core/psx/embedded_rom.h"
#include "core/psx/input.h"
#include "core/psx/machine.h"
#include "core/psx/recompiler/jit.h"
#include "core/psx/settings.h"
#include <windows.h>
#include <commctrl.h>
#include <mmsystem.h>
#include <objbase.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::psx;

namespace {

	constexpr UINT kExtrasCommand = 0x9000;
	GameRenderer* g_renderer = nullptr;
	bool g_rendererReady = false;
	bool g_settingsRequested = false;
	bool g_windowModeToggle = false;
	int g_saveSlot = 1;
	int g_saveSlotDelta = 0;
	bool g_saveStateRequested = false;
	bool g_loadStateRequested = false;

	constexpr int kSaveStateSlotCount = 8;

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
		return out.empty() ? std::string("PlayStation") : out;
	}

	std::string saveStateSlotPath(const std::string &saveDir, const std::string &stem, int slot) {
		char suffix[32] {};
		std::snprintf(suffix, sizeof suffix, "_slot%d.state", slot);
		return joinPath(saveDir, stem + suffix);
	}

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
		MessageBoxW(nullptr, text.c_str(), L"Retro Recomp - PlayStation", MB_ICONERROR);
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

	WindowedPlacement fitWindowedPlacement(int clientWidth, int clientHeight, DWORD exStyle, const RECT &work) {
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

	void setWindowMode(HWND hwnd, GameRenderer &renderer, PresentationSettings &settings, WindowMode mode, WindowMode &currentMode) {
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

	// Finds a 512 KiB BIOS image: explicit biosPath, PSX_BIOS env var, then
	// bios/ directories next to the executable, project root and cwd.
	std::string findBiosImage(const PsxSettings &settings, const std::string &exeDir) {
		std::error_code ec;
		auto valid = [&](const std::string &path) {
			if (path.empty()) {
				return false;
			}
			return std::filesystem::exists(toWide(path), ec) && std::filesystem::is_regular_file(toWide(path), ec) && std::filesystem::file_size(toWide(path), ec) == 512u * 1024u;
		};
		if (valid(settings.biosPath)) {
			return settings.biosPath;
		}
		if (!settings.biosPath.empty()) {
			const std::string rel = joinPath(exeDir, settings.biosPath);
			if (valid(rel)) {
				return rel;
			}
		}
		if (const char* env = std::getenv("PSX_BIOS"); env && valid(env)) {
			return env;
		}
		static const char* kNames[] = { "SCPH1001.BIN", "scph1001.bin", "SCPH7502.BIN", "scph7502.bin", "SCPH5501.BIN", "OPENBIOS.BIN" };
		std::vector<std::string> dirs;
		dirs.push_back(joinPath(exeDir, "bios"));
		const std::string exeParent = toUtf8(std::filesystem::path(toWide(exeDir)).parent_path().wstring());
		if (!exeParent.empty()) {
			dirs.push_back(joinPath(exeParent, "bios"));
		}
		const std::string projectRoot = findProjectRoot();
		if (!projectRoot.empty()) {
			dirs.push_back(joinPath(projectRoot, "bios"));
		}
		dirs.push_back("bios");
		for (const std::string &dir : dirs) {
			for (const char* name : kNames) {
				const std::string candidate = joinPath(dir, name);
				if (valid(candidate)) {
					return candidate;
				}
			}
		}
		return {};
	}

	void applyAudioOptions(PsxMachine &machine, const PsxSettings &settings) {
		machine.setSoundVolumes(settings.musicVolume, settings.sfxVolume);
		machine.setHighQualityAudio(settings.highQualityAudio);
		machine.setBassBoost(settings.bassBoost);
		machine.audioMixer().setVolume(settings.volume);
	}

	void openExtras(HINSTANCE instance, HWND hwnd, GameRenderer &renderer, PsxMachine &machine, WasapiAudio &audio, PsxSettings &settings, WindowMode &currentMode, const std::string &settingsPath) {
		const PresentationSettings before = settings;
		if (settings.audioEnabled) {
			audio.stop();
		}
		PsxSettings edited = settings;
		static_assert(kPsxActionCount == kControllerActionCapacity);
		EditableControllerBindings controls;
		controls.platform = ControllerPlatform::Psx;
		for (int p = 0; p < kControllerPlayerCount; ++p) {
			for (int a = 0; a < kPsxActionCount; ++a) {
				controls.keyboardVk[p][a] = edited.playerBindings[p].keyboardVk[a];
				controls.xinputMask[p][a] = edited.playerBindings[p].xinputMask[a];
				controls.sonyMask[p][a] = edited.playerBindings[p].sonyMask[a];
			}
		}
		const bool accepted = showSettings(instance, hwnd, edited, L"Extras", &controls, false);
		if (accepted) {
			for (int p = 0; p < kControllerPlayerCount; ++p) {
				for (int a = 0; a < kPsxActionCount; ++a) {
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
	PsxSettings settings;
	settings.load(settingsPath);
	Log::instance().setFile(joinPath(exeDir, "game.log"));
	Log::instance().setDebugEnabled(settings.debugLogging);
	Log::instance().write(LogLevel::Info, "PlayStation game starting");

	const std::string ownPath = ownExecutablePath();
	const PsxEmbeddedDisc embedded = readEmbeddedPsxDisc(ownPath);
	if (!embedded.present || embedded.data.empty()) {
		CoUninitialize();
		return showError(L"No embedded PlayStation disc (PSXCD100/PSXCD200 trailer) found in this executable.");
	}
	Log::instance().write(LogLevel::Info, "Using embedded PSX disc image (" + std::to_string(embedded.discSize) + " bytes, " + std::to_string(embedded.tracks.size()) + " track(s))");

	const std::string biosPath = findBiosImage(settings, exeDir);
	if (biosPath.empty()) {
		Log::instance().write(LogLevel::Error, "No 512 KiB PlayStation BIOS image found (place bios/SCPH1001.BIN beside the executable or set biosPath in settings.ini)");
		CoUninitialize();
		return showError(L"No PlayStation BIOS image (512 KiB) found.\n\nPlace a legal SCPH1001.BIN / SCPH7502.BIN in a bios folder next to this executable, or set biosPath in settings.ini / the PSX_BIOS environment variable.");
	}
	Log::instance().write(LogLevel::Info, "BIOS: " + biosPath);

	PsxMachine machine;
	std::string initError;
	if (!machine.initWithEmbeddedDisc(biosPath, embedded, &initError)) {
		Log::instance().write(LogLevel::Error, "Machine init failed: " + initError);
		CoUninitialize();
		return showError(toWide(initError));
	}

	const std::string cacheDir = joinPath(exeDir, kPsxCacheDirName);
	const std::string cachePath = joinPath(cacheDir, psxCacheKey(embedded.sha256) + kPsxCacheExtension);
	{
		// Provide the disc hash/size to the cache loader; the runtime disc bytes
		// were embedded directly and already hashed when the release was built.
		PsxDisc cacheIdentity;
		cacheIdentity.sha256 = embedded.sha256;
		cacheIdentity.info.fileSize = embedded.discSize;
		const PsxCacheResult cache = loadPsxCache(machine.jit(), cacheIdentity, cachePath);
		if (cache.ok) {
			Log::instance().write(LogLevel::Info, "Native cache loaded: " + std::to_string(cache.entries) + " blocks");
		} else {
			Log::instance().write(LogLevel::Info, "No usable native cache (" + cache.error + "); compiling on demand");
		}
	}

	// Memory cards live as raw 128 KiB images next to the game executable (not
	// in the shared saves/ folder), so moving/renaming folders keeps the cards
	// with the game. Create preformatted blank cards on first launch; existing
	// images are loaded as-is.
	const std::string baseDir = exeDir;
	const char* const cardFileNames[2] = { io::MemoryCard::kCard1FileName, io::MemoryCard::kCard2FileName };
	std::string cardPaths[2];
	for (int slot = 0; slot < 2; ++slot) {
		cardPaths[slot] = joinPath(baseDir, cardFileNames[slot]);
		std::error_code ec;
		if (std::filesystem::exists(toWide(cardPaths[slot]), ec)) {
			std::string cardError;
			if (machine.memoryCard(slot).loadFile(cardPaths[slot], cardError)) {
				Log::instance().write(LogLevel::Info, "Memory card " + std::to_string(slot + 1) + " loaded: " + cardPaths[slot]);
			} else {
				Log::instance().write(LogLevel::Warn, "Memory card " + std::to_string(slot + 1) + " could not be loaded (" + cardError + "); using a blank card");
				machine.memoryCard(slot).format();
			}
		} else {
			machine.memoryCard(slot).format();
			std::string cardError;
			if (machine.memoryCard(slot).saveFile(cardPaths[slot], cardError)) {
				machine.memoryCard(slot).clearDirty();
				Log::instance().write(LogLevel::Info, "Memory card " + std::to_string(slot + 1) + " created: " + cardPaths[slot]);
			} else {
				Log::instance().write(LogLevel::Warn, "Could not create memory card " + std::to_string(slot + 1) + ": " + cardError);
			}
		}
	}
	auto saveMemoryCards = [&](bool force) {
		for (int slot = 0; slot < 2; ++slot) {
			io::MemoryCard &card = machine.memoryCard(slot);
			if (!force && !card.dirty()) {
				continue;
			}
			std::string cardError;
			if (card.saveFile(cardPaths[slot], cardError)) {
				card.clearDirty();
			} else {
				Log::instance().write(LogLevel::Warn, "Could not save memory card " + std::to_string(slot + 1) + ": " + cardError);
			}
		}
	};
	const std::string saveStem = sanitizeSaveStem(toUtf8(std::filesystem::path(toWide(ownPath)).stem().wstring()));
	const std::string saveDir = joinPath(baseDir, "saves");

	if (const int headlessFrames = headlessFramesFromCommandLine(); headlessFrames > 0) {
		applyAudioOptions(machine, settings);
		std::vector<u32> rgba;
		int lastW = 0, lastH = 0;
		for (int frame = 0; frame < headlessFrames; ++frame) {
			machine.runFrame();
			machine.renderFrame(rgba, lastW, lastH);
		}
		saveMemoryCards(false);
		u32 nonBlack = 0;
		for (u32 px : rgba) {
			if ((px & 0x00FFFFFF) != 0) {
				++nonBlack;
			}
		}
		Log::instance().write(LogLevel::Info, "Headless run: frames=" + std::to_string(headlessFrames) + " nonblack=" + std::to_string(nonBlack) + " jit_failures=" + std::to_string(machine.jitStats().compileFailures) + " audio_frames=" + std::to_string(machine.audioFramesGenerated()) + " size=" + std::to_string(lastW) + "x" + std::to_string(lastH));
		CoUninitialize();
		return (nonBlack > 0 && machine.jitStats().compileFailures == 0) ? 0 : 1;
	}

	WNDCLASSEXW wc {};
	wc.cbSize = sizeof wc;
	wc.style = CS_HREDRAW | CS_VREDRAW;
	wc.lpfnWndProc = wndProc;
	wc.hInstance = instance;
	wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	wc.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
	wc.lpszClassName = L"RetroRecompPsxGame";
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
	std::wstring baseTitle = L"PlayStation - Retro Recomp (PSX)";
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

	// Active 320x224 presentation stage shared by Classic and D3D12 paths.
	// The PS1 output is normally 240 or 480 lines with overscan rows; crop the
	// overscan (8 top/bottom at 240, 16 top/bottom at 480 + every second row)
	// so games fill the window without black borders.
	constexpr int kStageWidth = 320;
	constexpr int kStageHeight = 224;
	std::vector<u32> stage(static_cast<size_t>(kStageWidth) * kStageHeight, 0xFF050508u);
	std::vector<u32> rgba;
	SceneMetadata scene;
	WasapiAudio audio;
	applyAudioOptions(machine, settings);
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
	const double frameSeconds = 1.0 / 60.0;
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

		const PsxInputResult input = pollPsxInput(GetForegroundWindow() == hwnd, settings.playerBindings);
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
		if (g_saveSlotDelta != 0) {
			const int delta = g_saveSlotDelta;
			g_saveSlotDelta = 0;
			g_saveSlot = ((g_saveSlot - 1 + delta + kSaveStateSlotCount) % kSaveStateSlotCount) + 1;
			Log::instance().write(LogLevel::Info, "Save state slot selected: " + std::to_string(g_saveSlot));
		}
		if (g_saveStateRequested) {
			g_saveStateRequested = false;
			saveMemoryCards(false);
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
				// A restored card image must be written even when the snapshot's
				// dirty flag was clear.
				saveMemoryCards(true);
				Log::instance().write(LogLevel::Info, "Save state slot " + std::to_string(g_saveSlot) + " loaded: " + statePath);
			} else {
				Log::instance().write(LogLevel::Warn, "Could not load state slot " + std::to_string(g_saveSlot) + ": " + stateError);
			}
		}
		if (input.reset) {
			saveMemoryCards(false);
			machine.reset();
		}
		for (int a = 0; a < kPsxActionCount; ++a) {
			const bool pressed = (input.actionMasks[0] & (1u << a)) != 0;
			machine.setButton(kPsxActionButtonIndex[a], pressed);
		}

		machine.runFrame();
		if ((frames % 120u) == 0u) {
			saveMemoryCards(false);
		}
		int width = 0, height = 0;
		machine.renderFrame(rgba, width, height);
		// Scale horizontal resolution (256/320/512/640) to 320 and crop the
		// vertical overscan to the active 224 lines.
		const bool interlaced = height >= 480;
		const bool standard = height >= 240;
		const int srcTop = standard ? (interlaced ? (height - 448) / 2 : (height - 224) / 2) : 0;
		const int srcStep = interlaced ? 2 : 1;
		for (int y = 0; y < kStageHeight; ++y) {
			const int sy = standard ? std::clamp(srcTop + y * srcStep, 0, height - 1)
									: std::clamp((y * height) / kStageHeight, 0, height - 1);
			for (int x = 0; x < kStageWidth; ++x) {
				const int sx = std::clamp((x * width) / kStageWidth, 0, width - 1);
				stage[static_cast<size_t>(y) * kStageWidth + x] = rgba[static_cast<size_t>(sy) * width + sx];
			}
		}
		scene.reset(kStageWidth, kStageHeight);
		for (int y = 0; y < kStageHeight; ++y) {
			for (int x = 0; x < kStageWidth; ++x) {
				ScenePixel &p = scene.at(x, y);
				p.layer = static_cast<u8>(SceneLayer::Layer0);
				p.depth = 128;
				p.layers = sceneLayerBit(SceneLayer::Layer0);
				p.flags = SceneFlags::Opaque;
			}
		}
		renderer.upload(stage.data(), kStageWidth, kStageHeight, &scene, 0, 0);
		RECT client {};
		GetClientRect(hwnd, &client);
		const int clientW = client.right - client.left;
		const int clientH = client.bottom - client.top;
		renderer.present(settings.vsync, settings.integerScale, settings.wideScreen, settings.fillWindow, clientW, clientH, static_cast<int>(settings.antiAliasing), false, false, false, kStageWidth, 0, kStageHeight);
		++frames;

		QueryPerformanceCounter(&now);
		const double elapsed = static_cast<double>(now.QuadPart - start.QuadPart) / static_cast<double>(freq.QuadPart);
		++titleFrames;
		if (elapsed - lastTitleTime >= 1.0) {
			const double fps = titleFrames / (elapsed - lastTitleTime);
			titleFrames = 0;
			lastTitleTime = elapsed;
			wchar_t titleBuf[384] {};
			const std::wstring resLabel = renderer.resolutionLabel(kStageWidth, kStageHeight);
			if (settings.showFps) {
				std::swprintf(titleBuf, sizeof(titleBuf) / sizeof(titleBuf[0]), L"%ls | %.1f FPS | %ls | frame %llu | slot %d | F2 Extras", baseTitle.c_str(), fps, resLabel.c_str(), static_cast<unsigned long long>(frames), g_saveSlot);
			} else {
				std::swprintf(titleBuf, sizeof(titleBuf) / sizeof(titleBuf[0]), L"%ls | %ls | slot %d | F2 Extras", baseTitle.c_str(), resLabel.c_str(), g_saveSlot);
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
	saveMemoryCards(false);
	audio.stop();
	g_rendererReady = false;
	g_renderer = nullptr;

	ensureDirectory(cacheDir);
	std::string cacheError;
	PsxDisc cacheIdentity;
	cacheIdentity.sha256 = embedded.sha256;
	cacheIdentity.info.fileSize = embedded.discSize;
	const bool saved = savePsxCache(machine.jit(), cacheIdentity, cachePath, cacheError);
	Log::instance().write(LogLevel::Info, std::string("Game stats: frames=") + std::to_string(frames) + " jit_blocks=" + std::to_string(machine.jit().blocks().size()) + " cache_saved=" + (saved ? "1" : "0") + (saved ? "" : (" (" + cacheError + ")")) + " audio_underruns=" + std::to_string(audio.underrunFrames()));
	renderer.shutdown();
	CoUninitialize();
	return 0;
}
