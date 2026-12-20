#pragma once
// PlayStation controller actions and remappable bindings.
//
// Separate from the Mega Drive and SNES action sets so PS1 button names and the
// 16-button digital pad layout never share conventions with other platforms.
// Bindings are stored in settings.ini under psx* keys and edited from the
// launcher Controls tab / in-game Extras dialog.
#include "common/sony_pad.h"
#include "common/types.h"
#include <array>
#include <ostream>
#include <string>
#include <windows.h>

namespace RetroRecomp::psx {

	enum PsxPadAction : int {
		PsxPA_Up = 0,
		PsxPA_Down,
		PsxPA_Left,
		PsxPA_Right,
		PsxPA_Triangle,
		PsxPA_Circle,
		PsxPA_Cross,
		PsxPA_Square,
		PsxPA_L1,
		PsxPA_L2,
		PsxPA_R1,
		PsxPA_R2,
		PsxPA_L3,
		PsxPA_R3,
		PsxPA_Start,
		PsxPA_Select,
		PsxPA_Count,
	};

	inline constexpr int kPsxActionCount = PsxPA_Count;

	// Maps a PsxPadAction index to Joypad::update_button's PS1 digital pad
	// button numbering (see docs/PSX.md).
	inline constexpr u8 kPsxActionButtonIndex[kPsxActionCount] = {
		4,  // Up
		6,  // Down
		7,  // Left
		5,  // Right
		12, // Triangle
		13, // Circle
		14, // Cross
		15, // Square
		10, // L1
		8,  // L2
		11, // R1
		9,  // R2
		1,  // L3
		2,  // R3
		3,  // Start
		0,  // Select
	};

	struct PsxInputBindings {
		std::array<int, kPsxActionCount> keyboardVk {};
		std::array<u16, kPsxActionCount> xinputMask {};
		std::array<u32, kPsxActionCount> sonyMask {};
		bool operator==(const PsxInputBindings &) const = default;
	};

	inline PsxInputBindings defaultPsxInputBindings() {
		PsxInputBindings b;
		// Player 1 keyboard: arrows, R/C/X/Z triangle/circle/cross/square,
		// Q/1/E/3 for L1/L2/R1/R2, V/B for L3/R3, Enter Start, Shift Select.
		b.keyboardVk = {
			VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT,
			'R', 'C', 'X', 'Z',
			'Q', '1', 'E', '3',
			'V', 'B', VK_RETURN, VK_SHIFT
		};
		// XInput: D-pad/stick, A=Cross, B=Circle, X=Square, Y=Triangle,
		// LB/RB = L1/R1, virtual LT/RT bits = L2/R2, LS/RS = L3/R3,
		// Back = Select, Start = Start.
		b.xinputMask = {
			0x0001, 0x0002, 0x0004, 0x0008,
			0x8000, 0x2000, 0x1000, 0x4000,
			0x0100, 0x0400, 0x0200, 0x0800,
			0x0040, 0x0080, 0x0010, 0x0020
		};
		b.sonyMask = {
			SonyDpadUp, SonyDpadDown, SonyDpadLeft, SonyDpadRight,
			SonyTriangle, SonyCircle, SonyCross, SonySquare,
			SonyL1, SonyL2, SonyR1, SonyR2,
			SonyL3, SonyR3, SonyOptions, SonyShare
		};
		return b;
	}

	inline PsxInputBindings defaultPsxPlayer2InputBindings() {
		PsxInputBindings b = defaultPsxInputBindings();
		b.keyboardVk = {
			'W', 'S', 'A', 'D',
			'I', 'L', 'K', 'J',
			'U', '7', 'O', '9',
			'N', 'M', VK_SPACE, 'B'
		};
		return b;
	}

	inline constexpr const char* kPsxActionNames[kPsxActionCount] = {
		"Up", "Down", "Left", "Right", "Triangle", "Circle", "Cross", "Square",
		"L1", "L2", "R1", "R2", "L3", "R3", "Start", "Select"
	};

	inline bool loadPsxBindingSetting(std::array<PsxInputBindings, 2> &bindings, const std::string &key, int value) {
		const bool p2 = key.rfind("psxP2", 0) == 0;
		if (!p2 && key.rfind("psx", 0) != 0) {
			return false;
		}
		for (int i = 0; i < kPsxActionCount; ++i) {
			const std::string name = kPsxActionNames[i];
			if (!p2) {
				if (key == "psxKey" + name) {
					bindings[0].keyboardVk[i] = value;
					return true;
				}
				if (key == "psxPadXbox" + name) {
					bindings[0].xinputMask[i] = static_cast<u16>(value);
					return true;
				}
				if (key == "psxPadSony" + name) {
					bindings[0].sonyMask[i] = static_cast<u32>(value);
					return true;
				}
			} else {
				if (key == "psxP2Key" + name) {
					bindings[1].keyboardVk[i] = value;
					return true;
				}
				if (key == "psxP2PadXbox" + name) {
					bindings[1].xinputMask[i] = static_cast<u16>(value);
					return true;
				}
				if (key == "psxP2PadSony" + name) {
					bindings[1].sonyMask[i] = static_cast<u32>(value);
					return true;
				}
			}
		}
		return key.rfind("psx", 0) == 0;
	}

	inline void savePsxBindings(std::ostream &f, const std::array<PsxInputBindings, 2> &bindings) {
		for (int i = 0; i < kPsxActionCount; ++i) {
			const char *name = kPsxActionNames[i];
			f << "psxKey" << name << "=" << bindings[0].keyboardVk[i] << "\n"
			  << "psxPadXbox" << name << "=" << bindings[0].xinputMask[i] << "\n"
			  << "psxPadSony" << name << "=" << bindings[0].sonyMask[i] << "\n"
			  << "psxP2Key" << name << "=" << bindings[1].keyboardVk[i] << "\n"
			  << "psxP2PadXbox" << name << "=" << bindings[1].xinputMask[i] << "\n"
			  << "psxP2PadSony" << name << "=" << bindings[1].sonyMask[i] << "\n";
		}
	}

} // namespace RetroRecomp::psx
