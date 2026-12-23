#pragma once
#include "common/game_settings.h"
#include "common/paths.h"
#include "core/megadrive/runtime/input.h"
#include "core/snes/input.h"
#include "core/psx/input.h"
#include "core/mastersystem/input.h"
#include <array>
#include <fstream>
#include <string>

namespace RetroRecomp {

	// Settings persisted in settings.ini: platform-neutral presentation/audio
	// fields (PresentationSettings) plus separate Mega Drive and SNES controller
	// bindings. The SNES bindings use their own snes* keys and SnesPadAction
	// names so remapping one platform never alters the other.
	struct Settings : PresentationSettings {
		// Remappable pad bindings per player (keyboard / XInput /
		// PlayStation): index 0 is Player 1, index 1 is Player 2.
		std::array<InputBindings, 2> playerBindings { defaultInputBindings(),
			                                          defaultPlayer2InputBindings() };
		std::array<snes::SnesInputBindings, 2> snesPlayerBindings {
			snes::defaultSnesInputBindings(), snes::defaultSnesPlayer2InputBindings()
		};
		std::array<psx::PsxInputBindings, 2> psxPlayerBindings {
			psx::defaultPsxInputBindings(), psx::defaultPsxPlayer2InputBindings()
		};
		std::array<mastersystem::SmsInputBindings, 2> smsPlayerBindings {
			mastersystem::defaultSmsInputBindings(), mastersystem::defaultSmsPlayer2InputBindings()
		};

		void resetBindings() {
			playerBindings = { defaultInputBindings(), defaultPlayer2InputBindings() };
		}

		void resetSnesBindings() {
			snesPlayerBindings = { snes::defaultSnesInputBindings(),
				                   snes::defaultSnesPlayer2InputBindings() };
		}

		void resetPsxBindings() {
			psxPlayerBindings = { psx::defaultPsxInputBindings(),
				                  psx::defaultPsxPlayer2InputBindings() };
		}

		void resetSmsBindings() {
			smsPlayerBindings = { mastersystem::defaultSmsInputBindings(),
				                   mastersystem::defaultSmsPlayer2InputBindings() };
		}

		static std::string defaultPath() {
			std::string root = findProjectRoot();
			return joinPath(root.empty() ? currentDirectory() : root, "settings.ini");
		}

		bool load(const std::string &path = defaultPath()) {
			std::ifstream f(toWide(path));
			if (!f) {
				return false;
			}
			std::string line;
			while (std::getline(f, line)) {
				auto eq = line.find('=');
				if (eq == std::string::npos) {
					continue;
				}
				std::string k = line.substr(0, eq), v = line.substr(eq + 1);
				if (loadPresentationSetting(*this, k, v)) {
					continue;
				}
				const int value = std::atoi(v.c_str());
				if (snes::loadSnesBindingSetting(snesPlayerBindings, k, value)) {
					continue;
				}
				if (psx::loadPsxBindingSetting(psxPlayerBindings, k, value)) {
					continue;
				}
				if (mastersystem::loadSmsBindingSetting(smsPlayerBindings, k, value)) {
					continue;
				}
				// Mega Drive remappable bindings: Player 1 uses the legacy keys
				// key<Name>, padXbox<Name>, padSony<Name>; Player 2 uses
				// p2Key<Name>, p2PadXbox<Name>, p2PadSony<Name>, where <Name> is
				// a PadAction name. Settings files written before Player 2 existed
				// still load, with factory defaults for Player 2.
				static constexpr const char* kActionNames[PA_Count] = {
					"Up", "Down", "Left", "Right", "B", "C", "A", "Start", "Z", "Y", "X", "Mode"
				};
				for (int i = 0; i < PA_Count; ++i) {
					const std::string name = kActionNames[i];
					if (k == "key" + name) {
						playerBindings[0].keyboardVk[i] = value;
					} else if (k == "p2Key" + name) {
						playerBindings[1].keyboardVk[i] = value;
					} else if (k == "padXbox" + name) {
						playerBindings[0].xinputMask[i] = static_cast<u16>(value);
					} else if (k == "p2PadXbox" + name) {
						playerBindings[1].xinputMask[i] = static_cast<u16>(value);
					} else if (k == "padSony" + name) {
						playerBindings[0].sonyMask[i] = static_cast<u32>(value);
					} else if (k == "p2PadSony" + name) {
						playerBindings[1].sonyMask[i] = static_cast<u32>(value);
					}
				}
			}
			for (auto &binding : snesPlayerBindings) {
				snes::migrateLegacySnesPadBindings(binding);
			}
			finalizePresentationSettings(*this);
			return true;
		}

		bool save(const std::string &path = defaultPath()) const {
			ensureDirectory(parentDirectory(path));
			std::ofstream f(toWide(path), std::ios::trunc);
			if (!f) {
				return false;
			}
			savePresentationSettings(f, *this);
			static constexpr const char* kActionNames[PA_Count] = {
				"Up", "Down", "Left", "Right", "B", "C", "A", "Start", "Z", "Y", "X", "Mode"
			};
			for (int i = 0; i < PA_Count; ++i) {
				f << "key" << kActionNames[i] << "=" << playerBindings[0].keyboardVk[i] << "\n"
				  << "padXbox" << kActionNames[i] << "=" << playerBindings[0].xinputMask[i] << "\n"
				  << "padSony" << kActionNames[i] << "=" << playerBindings[0].sonyMask[i] << "\n"
				  << "p2Key" << kActionNames[i] << "=" << playerBindings[1].keyboardVk[i] << "\n"
				  << "p2PadXbox" << kActionNames[i] << "=" << playerBindings[1].xinputMask[i] << "\n"
				  << "p2PadSony" << kActionNames[i] << "=" << playerBindings[1].sonyMask[i] << "\n";
			}
			snes::saveSnesBindings(f, snesPlayerBindings);
			mastersystem::saveSmsBindings(f, smsPlayerBindings);
			psx::savePsxBindings(f, psxPlayerBindings);
			return true;
		}

	private:
		static std::string parentDirectory(const std::string &p) {
			size_t s = p.find_last_of("\\/");
			return s == std::string::npos ? std::string(".") : p.substr(0, s);
		}
	};

} // namespace RetroRecomp
