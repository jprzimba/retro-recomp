#pragma once
// Master System controller actions and remappable bindings.
//
// Separate from the Mega Drive/SNES/PlayStation action sets so PS1 button names
// and layouts never share conventions with the SMS 2-button pad. Bindings are
// stored in settings.ini under sms* keys and edited from the launcher Controls
// tab / in-game Extras dialog.
#include "common/sony_pad.h"
#include "common/types.h"
#include <array>
#include <ostream>
#include <string>
#include <windows.h>

namespace RetroRecomp::mastersystem {

	enum SmsPadAction : int {
		SmsPA_Up = 0,
		SmsPA_Down,
		SmsPA_Left,
		SmsPA_Right,
		SmsPA_Button1,
		SmsPA_Button2,
		SmsPA_Pause,
		SmsPA_Count,
	};

	inline constexpr int kSmsActionCount = SmsPA_Count;

	struct SmsInputBindings {
		std::array<int, kSmsActionCount> keyboardVk {};
		std::array<u16, kSmsActionCount> xinputMask {};
		std::array<u32, kSmsActionCount> sonyMask {};
		bool operator==(const SmsInputBindings &) const = default;
	};

	inline SmsInputBindings defaultSmsInputBindings() {
		SmsInputBindings b;
		// Keyboard: arrows, X = button 1, Z = button 2, Enter = pause.
		b.keyboardVk = { VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, 'X', 'Z', VK_RETURN };
		// Xbox: D-pad, A = 1, B = 2, Start = pause.
		b.xinputMask = { 0x0001, 0x0002, 0x0004, 0x0008, 0x1000, 0x2000, 0x0010 };
		// PlayStation: D-pad, Cross = 1, Circle = 2, Options = pause.
		b.sonyMask = { SonyDpadUp, SonyDpadDown, SonyDpadLeft, SonyDpadRight, SonyCross, SonyCircle, SonyOptions };
		return b;
	}

	inline SmsInputBindings defaultSmsPlayer2InputBindings() {
		SmsInputBindings b = defaultSmsInputBindings();
		b.keyboardVk = { 'W', 'S', 'A', 'D', 'K', 'J', VK_SPACE };
		return b;
	}

	inline constexpr const char* kSmsActionNames[kSmsActionCount] = {
		"Up", "Down", "Left", "Right", "Button1", "Button2", "Pause"
	};

	inline bool loadSmsBindingSetting(std::array<SmsInputBindings, 2> &bindings, const std::string &key, int value) {
		const bool p2 = key.rfind("smsP2", 0) == 0;
		if (!p2 && key.rfind("sms", 0) != 0) {
			return false;
		}
		for (int i = 0; i < kSmsActionCount; ++i) {
			const std::string name = kSmsActionNames[i];
			if (!p2) {
				if (key == "smsKey" + name) {
					bindings[0].keyboardVk[i] = value;
					return true;
				}
				if (key == "smsPadXbox" + name) {
					bindings[0].xinputMask[i] = static_cast<u16>(value);
					return true;
				}
				if (key == "smsPadSony" + name) {
					bindings[0].sonyMask[i] = static_cast<u32>(value);
					return true;
				}
			} else {
				if (key == "smsP2Key" + name) {
					bindings[1].keyboardVk[i] = value;
					return true;
				}
				if (key == "smsP2PadXbox" + name) {
					bindings[1].xinputMask[i] = static_cast<u16>(value);
					return true;
				}
				if (key == "smsP2PadSony" + name) {
					bindings[1].sonyMask[i] = static_cast<u32>(value);
					return true;
				}
			}
		}
		return key.rfind("sms", 0) == 0;
	}

	inline void saveSmsBindings(std::ostream &f, const std::array<SmsInputBindings, 2> &bindings) {
		for (int i = 0; i < kSmsActionCount; ++i) {
			const char* name = kSmsActionNames[i];
			f << "smsKey" << name << "=" << bindings[0].keyboardVk[i] << "\n"
			  << "smsPadXbox" << name << "=" << bindings[0].xinputMask[i] << "\n"
			  << "smsPadSony" << name << "=" << bindings[0].sonyMask[i] << "\n"
			  << "smsP2Key" << name << "=" << bindings[1].keyboardVk[i] << "\n"
			  << "smsP2PadXbox" << name << "=" << bindings[1].xinputMask[i] << "\n"
			  << "smsP2PadSony" << name << "=" << bindings[1].sonyMask[i] << "\n";
		}
	}

} // namespace RetroRecomp::mastersystem
