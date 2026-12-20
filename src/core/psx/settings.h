#pragma once
// PSX host settings: shared presentation/audio options plus PlayStation
// controller bindings. Kept separate from Mega Drive/SNES bindings so
// settings.ini can hold all platforms without sharing game IDs or input
// conventions.
#include "common/game_settings.h"
#include "common/paths.h"
#include "core/psx/input.h"
#include <array>
#include <fstream>
#include <string>

namespace RetroRecomp::psx {

	// Small runtime toggles consumed by the CPU/hardware model.
	struct Settings {
		bool log_trace_cpu = false;
	};

	struct PsxSettings : PresentationSettings {
		std::array<PsxInputBindings, 2> playerBindings {
			defaultPsxInputBindings(), defaultPsxPlayer2InputBindings()
		};
		// Optional explicit 512 KiB BIOS image path; empty uses discovery
		// (bios/SCPH1001.BIN, bios/scph7502.bin, PSX_BIOS environment variable).
		std::string biosPath;

		void resetBindings() {
			playerBindings = { defaultPsxInputBindings(), defaultPsxPlayer2InputBindings() };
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
				if (key == "biosPath") {
					biosPath = value;
					continue;
				}
				loadPsxBindingSetting(playerBindings, key, std::atoi(value.c_str()));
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
			if (!biosPath.empty()) {
				f << "biosPath=" << biosPath << "\n";
			}
			savePsxBindings(f, playerBindings);
			return true;
		}
	};

} // namespace RetroRecomp::psx
