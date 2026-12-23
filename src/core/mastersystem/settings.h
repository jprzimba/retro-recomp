#pragma once
// Master System host settings: shared presentation/audio options plus SMS
// controller bindings. Kept separate from the Mega Drive/SNES/PlayStation
// binding sets and persisted under sms* keys in settings.ini.
#include "common/game_settings.h"
#include "common/paths.h"
#include "core/mastersystem/input.h"
#include <array>
#include <fstream>
#include <string>

namespace RetroRecomp::mastersystem {

	struct SmsSettings : PresentationSettings {
		std::array<SmsInputBindings, 2> playerBindings {
			defaultSmsInputBindings(), defaultSmsPlayer2InputBindings()
		};

		void resetBindings() {
			playerBindings = { defaultSmsInputBindings(), defaultSmsPlayer2InputBindings() };
		}

		bool load(const std::string &path) {
			std::ifstream f(toWide(path));
			if (!f) {
				return false;
			}
			std::string line;
			while (std::getline(f, line)) {
				const auto eq = line.find('=');
				if (eq == std::string::npos) {
					continue;
				}
				std::string key = line.substr(0, eq);
				std::string value = line.substr(eq + 1);
				auto trim = [](std::string &text) {
					while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ' || text.back() == '\t')) {
						text.pop_back();
					}
					while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
						text.erase(text.begin());
					}
				};
				trim(key);
				trim(value);
				if (loadPresentationSetting(*this, key, value)) {
					continue;
				}
				loadSmsBindingSetting(playerBindings, key, std::atoi(value.c_str()));
			}
			finalizePresentationSettings(*this);
			return true;
		}

		bool save(const std::string &path) const {
			const auto slash = path.find_last_of("\\/");
			ensureDirectory(slash == std::string::npos ? std::string(".") : path.substr(0, slash));
			std::ofstream f(toWide(path), std::ios::trunc);
			if (!f) {
				return false;
			}
			savePresentationSettings(f, *this);
			saveSmsBindings(f, playerBindings);
			return true;
		}
	};

} // namespace RetroRecomp::mastersystem
