#pragma once
// Platform-aware controller binding editor model shared by the in-game Extras
// dialog. The guest action labels depend on the emulated platform (Mega Drive,
// Super Nintendo or PlayStation), while the host input devices (keyboard, Xbox
// controller and PlayStation controller) are the same for all and are always
// shown.
#include "common/types.h"
#include <array>

namespace RetroRecomp {

	enum class ControllerPlatform : int {
		MegaDrive = 0,
		Snes = 1,
		Psx = 2,
		MasterSystem = 3,
	};

	enum class ControllerDevice : int {
		Keyboard = 0,
		Xbox = 1,
		PlayStation = 2,
	};

	inline constexpr int kControllerPlayerCount = 2;
	inline constexpr int kControllerDeviceCount = 3;
	inline constexpr int kControllerActionCapacity = 16;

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
		L"B", L"C", L"A", L"Start", L"Z", L"Y", L"X", L"Mode",
		L"", L"", L"", L""
	};

	inline constexpr const wchar_t* kSnesActionLabels[kControllerActionCapacity] = {
		L"D-Pad Up", L"D-Pad Down", L"D-Pad Left", L"D-Pad Right",
		L"A", L"B", L"X", L"Y", L"L", L"R", L"Start", L"Select",
		L"", L"", L"", L""
	};

	inline constexpr const wchar_t* kPsxActionLabels[kControllerActionCapacity] = {
		L"D-Pad Up", L"D-Pad Down", L"D-Pad Left", L"D-Pad Right",
		L"Triangle", L"Circle", L"Cross", L"Square",
		L"L1", L"L2", L"R1", L"R2",
		L"L3", L"R3", L"Start", L"Select"
	};

	inline constexpr const wchar_t* kMasterSystemActionLabels[kControllerActionCapacity] = {
		L"D-Pad Up", L"D-Pad Down", L"D-Pad Left", L"D-Pad Right",
		L"Button 1", L"Button 2", L"Pause",
		L"", L"", L"", L"", L"", L"", L"", L"", L""
	};

	inline constexpr const wchar_t* const* controllerActionLabels(ControllerPlatform platform) {
		switch (platform) {
			case ControllerPlatform::Snes:
				return kSnesActionLabels;
			case ControllerPlatform::Psx:
				return kPsxActionLabels;
			case ControllerPlatform::MasterSystem:
				return kMasterSystemActionLabels;
			case ControllerPlatform::MegaDrive:
			default:
				return kMegaDriveActionLabels;
		}
	}

	// Number of guest actions for a platform. The binding storage reserves the
	// maximum (16, PlayStation) for every platform; Mega Drive and SNES keep
	// their existing 12-row layout.
	inline constexpr int controllerActionCount(ControllerPlatform platform) {
		if (platform == ControllerPlatform::Psx) {
			return 16;
		}
		if (platform == ControllerPlatform::MasterSystem) {
			return 7;
		}
		return 12;
	}

	// Keyboard, Xbox and PlayStation bindings are always listed for every
	// platform; only the guest action names change between platforms.
	inline constexpr bool controllerDeviceShown(ControllerDevice) {
		return true;
	}

	// The Mega Drive six-button protocol switch is platform-specific and must not
	// appear in the SNES/PlayStation menus (and vice versa).
	inline constexpr bool controllerPlatformShowsSixButton(ControllerPlatform platform) {
		return platform == ControllerPlatform::MegaDrive;
	}

} // namespace RetroRecomp
