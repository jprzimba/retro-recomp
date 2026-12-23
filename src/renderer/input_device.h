#pragma once
#include "core/megadrive/runtime/input.h"
#include "core/snes/input.h"
#include "core/psx/input.h"
#include "core/mastersystem/input.h"
#include <array>
#include <windows.h>

namespace RetroRecomp {

	struct GameInputResult {
		InputState state;
		bool screenshot = false;
		bool reset = false;
		bool settings = false;
	};

	struct SnesInputResult {
		u16 pad1 = 0;
		u16 pad2 = 0;
		bool screenshot = false;
		bool reset = false;
		bool settings = false;
	};

	struct PsxInputResult {
		std::array<u16, 2> actionMasks { 0, 0 };
		bool screenshot = false;
		bool reset = false;
		bool settings = false;
	};

	struct SmsInputResult {
		std::array<u16, 2> actionMasks { 0, 0 };
		bool screenshot = false;
		bool reset = false;
		bool settings = false;
	};

	// Polls keyboard and gamepads through the user's remappable Mega Drive
	// bindings for both players (index 0 = Player 1, index 1 = Player 2).
	// Keyboard is always active. Gamepads are assigned by connection order: the
	// first connected XInput/Sony pad drives Player 1, the second drives Player 2.
	GameInputResult pollGameInput(bool windowActive, const std::array<InputBindings, 2> &bindings);

	// Same polling path for the SNES host, using the separate SNES action set and
	// SNES auto-joypad bit layout. Returns auto-joypad masks for both players.
	SnesInputResult pollSnesInput(bool windowActive, const std::array<snes::SnesInputBindings, 2> &bindings);

	// Same polling path for the PSX host, using the PlayStation action set and
	// 16-button digital pad layout.
	PsxInputResult pollPsxInput(bool windowActive, const std::array<psx::PsxInputBindings, 2> &bindings);

	// Same polling path for the Master System host (2-button pad + Pause).
	SmsInputResult pollSmsInput(bool windowActive, const std::array<mastersystem::SmsInputBindings, 2> &bindings);

	// PlayStation (DualShock 4 / DualSense) support over Raw Input: register
	// the game window for HID gamepad reports, and feed it WM_INPUT messages.
	// Reports are parsed by parseSonyReport (common/sony_pad) and merged into
	// pollGameInput/pollSnesInput; Share+Options together open the Extras panel,
	// like Xbox Back+Start.
	void registerSonyRawInput(HWND hwnd);
	void handleSonyRawInput(LPARAM lParam);

	// Latest abstract Sony button mask (SonyButton bits) for the given
	// player slot (0 = first Sony pad seen, 1 = second), for the launcher's
	// button-capture remapping. Zero when that pad has not reported yet.
	[[nodiscard]] u32 pollSonyAbstract(int player = 0);

} // namespace RetroRecomp
