#pragma once
// SNES host settings: shared presentation/audio options plus the SNES
// controller bindings. Separate from the Mega Drive Settings so
// settings.ini can hold both platforms' bindings without sharing game IDs
// or input conventions.
#include "common/game_settings.h"
#include "common/paths.h"
#include "snes/input.h"
#include <array>
#include <fstream>
#include <string>

namespace RetroRecomp::snes {

struct SnesSettings : PresentationSettings {
    std::array<SnesInputBindings, 2> playerBindings{
        defaultSnesInputBindings(), defaultSnesPlayer2InputBindings()};

    void resetBindings() {
        playerBindings = {defaultSnesInputBindings(), defaultSnesPlayer2InputBindings()};
    }

    bool load(const std::string& path) {
        std::ifstream f(toWide(path));
        if (!f) return false;
        std::string line;
        while (std::getline(f, line)) {
            const auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string key = line.substr(0, eq);
            std::string value = line.substr(eq + 1);
            auto trim = [](std::string& text) {
                while (!text.empty() && (text.back() == '\r' || text.back() == '\n' ||
                                         text.back() == ' ' || text.back() == '\t'))
                    text.pop_back();
            };
            trim(key);
            trim(value);
            if (loadPresentationSetting(*this, key, value)) continue;
            loadSnesBindingSetting(playerBindings, key, std::atoi(value.c_str()));
        }
        for (auto& binding : playerBindings) migrateLegacySnesPadBindings(binding);
        finalizePresentationSettings(*this);
        return true;
    }

    bool save(const std::string& path) const {
        const auto slash = path.find_last_of("\\/");
        ensureDirectory(slash == std::string::npos ? std::string(".") : path.substr(0, slash));
        std::ofstream f(toWide(path), std::ios::trunc);
        if (!f) return false;
        savePresentationSettings(f, *this);
        saveSnesBindings(f, playerBindings);
        return true;
    }
};

} // namespace RetroRecomp::snes
