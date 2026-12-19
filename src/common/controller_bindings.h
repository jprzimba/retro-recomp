#pragma once
// Platform-aware controller binding editor model shared by the in-game Extras
// dialog. The guest action labels depend on the emulated platform (Mega Drive
// vs Super Nintendo), while the host input devices (keyboard, Xbox controller
// and PlayStation controller) are the same for both and are always shown.
#include "common/types.h"
#include <array>

namespace RetroRecomp {

	enum class ControllerPlatform : int {
		MegaDrive = 0,
		Snes = 1,
	};

	enum class ControllerDevice : int {
		Keyboard = 0,
		Xbox = 1,
		PlayStation = 2,
	};

	inline constexpr int kControllerPlayerCount = 2;
	inline constexpr int kControllerDeviceCount = 3;
	inline constexpr int kControllerActionCapacity = 12;

	// Remappable host bindings for both players, independent of the platform's
	// persisted settings struct. The Extras dialog edits a copy and the host
	// copies it back only when the user accepts the dialog.
	struct EditableControllerBindings {
		ControllerPlatform platform = ControllerPlatform::MegaDrive;
		std::array<int, kControllerActionCapacity> keyboardVk[kControllerPlayerCount] {};
		std::array<u16, kControllerActionCapacity> xinputMask[kControllerPlayerCount] {};
		std::array<u32, kControllerActionCapacity> sonyMask[kControllerPlayerCount] {};
	};

	inline constexpr const wchar_t* kMegaDriveActionLabels[kControllerActionCapacity] = {
		L"D-Pad Up", L"D-Pad Down", L"D-Pad Left", L"D-Pad Right",
		L"B", L"C", L"A", L"Start", L"Z", L"Y", L"X", L"Mode"
	};

	inline constexpr const wchar_t* kSnesActionLabels[kControllerActionCapacity] = {
		L"D-Pad Up", L"D-Pad Down", L"D-Pad Left", L"D-Pad Right",
		L"A", L"B", L"X", L"Y", L"L", L"R", L"Start", L"Select"
	};

	inline constexpr const wchar_t* const* controllerActionLabels(ControllerPlatform platform) {
		return platform == ControllerPlatform::Snes ? kSnesActionLabels : kMegaDriveActionLabels;
	}

	inline constexpr int controllerActionCount() {
		return kControllerActionCapacity;
	}

	// Keyboard, Xbox and PlayStation bindings are always listed for every
	// platform; only the guest action names change between Mega Drive and SNES.
	inline constexpr bool controllerDeviceShown(ControllerDevice) {
		return true;
	}

	// The Mega Drive six-button protocol switch is platform-specific and must not
	// appear in the SNES in-game menu (and vice versa SNES-only actions do not
	// appear for Mega Drive games).
	inline constexpr bool controllerPlatformShowsSixButton(ControllerPlatform platform) {
		return platform == ControllerPlatform::MegaDrive;
	}

} // namespace RetroRecomp
