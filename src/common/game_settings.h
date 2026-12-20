#pragma once
// Platform-neutral presentation/audio options shared by the launcher,
// Mega Drive host and SNES host, plus the settings.ini key parser/serializer
// for those fields. Platform-specific input bindings live in
// megadrive/runtime/input.h and snes/input.h and are loaded/saved separately.
#include "common/types.h"
#include <algorithm>
#include <cstdlib>
#include <ostream>
#include <string>

namespace RetroRecomp {

	// Smallest supported game resolution (client area of the game window).
	inline constexpr int kMinWindowWidth = 960;
	inline constexpr int kMinWindowHeight = 540;

	// Presentation filtering for the game image scaled to the window. Off
	// (the default) is pixel-sharp nearest upscaling; Fxaa softens edges at
	// window resolution; SmoothSharp upscales with a Catmull-Rom bicubic
	// filter and compensates with CAS sharpening (settings.ini value 2).
	enum class AntiAliasing : int {
		Off = 0,
		Fxaa = 1,
		SmoothSharp = 2
	};

	enum class WindowMode : int {
		Window = 0,
		Borderless = 1,
		Fullscreen = 2
	};

	// Graphics presentation profile. Classic preserves the raw pixel-art
	// pipeline. Enhanced uses the D3D12 scene-relighting path; RTX Remastered
	// enables the DXR ray-traced pipeline. Both use the shared SceneMetadata
	// G-buffer and can optionally run DLSS Super Resolution / DLAA.
	enum class GraphicsProfile : int {
		Classic = 0,
		Enhanced = 1,
		RtxRemastered = 2
	};

	// NVIDIA DLSS mode for the Enhanced / RTX Remastered D3D12 renderer.
	// Auto enables DLSS Quality when supported; Classic ignores this setting.
	enum class DlssMode : int {
		Off = 0,
		Auto = 1,
		Quality = 2,
		Balanced = 3,
		Performance = 4,
		UltraPerformance = 5,
		Dlaa = 6
	};

	inline const char *dlssModeName(DlssMode mode) {
		switch (mode) {
			case DlssMode::Off:
				return "Off";
			case DlssMode::Auto:
				return "Auto";
			case DlssMode::Quality:
				return "Quality";
			case DlssMode::Balanced:
				return "Balanced";
			case DlssMode::Performance:
				return "Performance";
			case DlssMode::UltraPerformance:
				return "Ultra Performance";
			case DlssMode::Dlaa:
				return "DLAA";
		}
		return "Auto";
	}

	inline const char *graphicsProfileName(GraphicsProfile profile) {
		switch (profile) {
			case GraphicsProfile::Classic:
				return "Classic";
			case GraphicsProfile::Enhanced:
				return "Enhanced";
			case GraphicsProfile::RtxRemastered:
				return "RTX Remastered";
		}
		return "Classic";
	}

	struct PresentationSettings {
		int windowWidth = 1280;
		int windowHeight = 720;
		WindowMode windowMode = WindowMode::Window;
		bool vsync = true;
		bool integerScale = true;
		bool wideScreen = false;
		bool fillWindow = false;
		bool showFps = true;
		bool audioEnabled = true;
		AntiAliasing antiAliasing = AntiAliasing::Off;
		GraphicsProfile graphicsProfile = GraphicsProfile::Classic;
		DlssMode dlssMode = DlssMode::Auto;
		float volume = 0.8f;
		int musicVolume = 100;
		int sfxVolume = 100;
		bool debugLogging = false;
		bool sixButton = true;
		// Optional SNES game patches (exact Street Fighter Alpha 2 USA dump only):
		// shortens the pre-fight SPC700 sample upload and restores Sodom's name.
		// Shared so settings.ini round-trips through the launcher and snesgame.
		bool applySfa2Patches = false;
		// Audio quality options (Mega Drive EXTRAS page): 2x oversampled FM
		// rendering and a low-shelf bass boost on the final mix. Retained in
		// the shared settings so existing settings.ini files round-trip.
		bool highQualityAudio = false;
		bool bassBoost = false;
	};

	// Parses one presentation key/value pair. Returns true when the key belongs
	// to PresentationSettings (the caller then also handles platform bindings).
	inline bool loadPresentationSetting(PresentationSettings &s, const std::string &k, const std::string &v) {
		const auto num = [&]() { return std::atoi(v.c_str()); };
		if (k == "windowWidth") {
			s.windowWidth = num();
		} else if (k == "windowHeight") {
			s.windowHeight = num();
		} else if (k == "windowMode") {
			int mode = num();
			if (mode < 0) {
				mode = 0;
			}
			if (mode > static_cast<int>(WindowMode::Fullscreen)) {
				mode = static_cast<int>(WindowMode::Fullscreen);
			}
			s.windowMode = static_cast<WindowMode>(mode);
		} else if (k == "fullscreen") {
			// Legacy key from before the Window/Borderless/Fullscreen combo.
			s.windowMode = num() != 0 ? WindowMode::Fullscreen : WindowMode::Window;
		} else if (k == "vsync") {
			s.vsync = num() != 0;
		} else if (k == "integerScale") {
			s.integerScale = num() != 0;
		} else if (k == "wideScreen") {
			s.wideScreen = num() != 0;
		} else if (k == "fillWindow") {
			s.fillWindow = num() != 0;
		} else if (k == "showFps") {
			s.showFps = num() != 0;
		} else if (k == "audioEnabled") {
			s.audioEnabled = num() != 0;
		} else if (k == "antiAliasing") {
			int aa = num();
			if (aa < 0) {
				aa = 0;
			}
			if (aa > static_cast<int>(AntiAliasing::SmoothSharp)) {
				aa = static_cast<int>(AntiAliasing::SmoothSharp);
			}
			s.antiAliasing = static_cast<AntiAliasing>(aa);
		} else if (k == "graphicsProfile") {
			int profile = num();
			if (profile < 0) {
				profile = 0;
			}
			if (profile > static_cast<int>(GraphicsProfile::RtxRemastered)) {
				profile = static_cast<int>(GraphicsProfile::RtxRemastered);
			}
			s.graphicsProfile = static_cast<GraphicsProfile>(profile);
		} else if (k == "dlssMode") {
			int mode = num();
			if (mode < 0) {
				mode = 0;
			}
			if (mode > static_cast<int>(DlssMode::Dlaa)) {
				mode = static_cast<int>(DlssMode::Dlaa);
			}
			s.dlssMode = static_cast<DlssMode>(mode);
		} else if (k == "volume") {
			s.volume = static_cast<float>(std::atof(v.c_str()));
		} else if (k == "musicVolume") {
			s.musicVolume = num();
		} else if (k == "sfxVolume") {
			s.sfxVolume = num();
		} else if (k == "debugLogging") {
			s.debugLogging = num() != 0;
		} else if (k == "sixButton") {
			s.sixButton = num() != 0;
		} else if (k == "applySfa2Patches" || k == "fixSfa2FightDelay") {
			s.applySfa2Patches = num() != 0;
		} else if (k == "highQualityAudio") {
			s.highQualityAudio = num() != 0;
		} else if (k == "bassBoost") {
			s.bassBoost = num() != 0;
		} else {
			return false;
		}
		return true;
	}

	struct WindowClientSize {
		int width = 0;
		int height = 0;
	};

	// Fits a requested resizable-window client size inside a monitor work area.
	// The frame (borders + caption) is included, and the aspect ratio is kept
	// when clamping. Without this, selecting 1920x1080 on a 1080p monitor makes
	// "Window" mode create an oversized window whose caption sits off-screen,
	// indistinguishable from fullscreen. `frameWidth`/`frameHeight` are the
	// non-client dimensions (outer size minus client size).
	inline WindowClientSize clampWindowedClientSize(int clientWidth, int clientHeight, int frameWidth, int frameHeight, int workWidth, int workHeight) {
		clientWidth = std::max(1, clientWidth);
		clientHeight = std::max(1, clientHeight);
		const int maxWidth = std::max(1, workWidth - std::max(0, frameWidth));
		const int maxHeight = std::max(1, workHeight - std::max(0, frameHeight));
		if (clientWidth <= maxWidth && clientHeight <= maxHeight) {
			return { clientWidth, clientHeight };
		}
		const double scale = std::min(static_cast<double>(maxWidth) / static_cast<double>(clientWidth), static_cast<double>(maxHeight) / static_cast<double>(clientHeight));
		return { std::max(1, static_cast<int>(clientWidth * scale)),
			     std::max(1, static_cast<int>(clientHeight * scale)) };
	}

	// Clamps values after loading; the settings dialog only offers 960x540 and
	// above, but an older or hand-edited settings.ini must not produce an
	// undersized game window.
	inline void finalizePresentationSettings(PresentationSettings &s) {
		if (s.windowWidth < kMinWindowWidth) {
			s.windowWidth = kMinWindowWidth;
		}
		if (s.windowHeight < kMinWindowHeight) {
			s.windowHeight = kMinWindowHeight;
		}
		s.antiAliasing = static_cast<AntiAliasing>(
			std::clamp(static_cast<int>(s.antiAliasing), 0, 2)
		);
		s.windowMode = static_cast<WindowMode>(
			std::clamp(static_cast<int>(s.windowMode), 0, 2)
		);
		s.graphicsProfile = static_cast<GraphicsProfile>(
			std::clamp(static_cast<int>(s.graphicsProfile), 0, 2)
		);
		s.dlssMode = static_cast<DlssMode>(
			std::clamp(static_cast<int>(s.dlssMode), 0, static_cast<int>(DlssMode::Dlaa))
		);
	}

	inline void savePresentationSettings(std::ostream &f, const PresentationSettings &s) {
		f << "windowWidth=" << s.windowWidth << "\n"
		  << "windowHeight=" << s.windowHeight << "\n"
		  << "windowMode=" << static_cast<int>(s.windowMode) << "\n"
		  << "vsync=" << (s.vsync ? 1 : 0) << "\n"
		  << "integerScale=" << (s.integerScale ? 1 : 0) << "\n"
		  << "wideScreen=" << (s.wideScreen ? 1 : 0) << "\n"
		  << "fillWindow=" << (s.fillWindow ? 1 : 0) << "\n"
		  << "showFps=" << (s.showFps ? 1 : 0) << "\n"
		  << "audioEnabled=" << (s.audioEnabled ? 1 : 0) << "\n"
		  << "antiAliasing=" << static_cast<int>(s.antiAliasing) << "\n"
		  << "graphicsProfile=" << static_cast<int>(s.graphicsProfile) << "\n"
		  << "dlssMode=" << static_cast<int>(s.dlssMode) << "\n"
		  << "volume=" << s.volume << "\n"
		  << "musicVolume=" << s.musicVolume << "\n"
		  << "sfxVolume=" << s.sfxVolume << "\n"
		  << "debugLogging=" << (s.debugLogging ? 1 : 0) << "\n"
		  << "sixButton=" << (s.sixButton ? 1 : 0) << "\n"
		  << "applySfa2Patches=" << (s.applySfa2Patches ? 1 : 0) << "\n"
		  << "highQualityAudio=" << (s.highQualityAudio ? 1 : 0) << "\n"
		  << "bassBoost=" << (s.bassBoost ? 1 : 0) << "\n";
	}

} // namespace RetroRecomp
