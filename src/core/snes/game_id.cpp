#include "core/snes/game_id.h"

namespace RetroRecomp::snes {

	namespace {

		struct KnownSnesGame {
			SnesGameId id;
			const char* name;
			const char* sha256;
		};

		// Verified raw-image SHA-256 hashes only (512-byte SMC copier headers are
		// stripped before hashing). Keep this table SNES-only; do not merge it into
		// megadrive/game_id.cpp.
		constexpr KnownSnesGame kKnownSnesGames[] = {
			{ SnesGameId::SuperMarioWorld, "Super Mario World",
			  "0838e531fe22c077528febe14cb3ff7c492f1f5fa8de354192bdff7137c27f5b" },
			{ SnesGameId::ChronoTrigger, "Chrono Trigger",
			  "06d1c2b06b716052c5596aaa0c2e5632a027fee1a9a28439e509f813c30829a9" },
			{ SnesGameId::ContraIII, "Contra III: The Alien Wars",
			  "a93ea87fc835c530b5135c5294433d15eef6dbf656144b387e89ac19cf864996" },
			{ SnesGameId::SuperCastlevaniaIV, "Super Castlevania IV",
			  "0ef6f4cce5a2273fa49fe1ce724e0048a8e39c91da6b00dbb693fe1ba909177d" },
			{ SnesGameId::SuperMetroid, "Super Metroid",
			  "640acb63dae038ad6f0ae65e103416f5a1f84d4a37ddaeeab5046122def774d5" },
		};

	} // namespace

	SnesGameId identifySnesGame(const std::string &sha256) {
		if (sha256.size() != 64) {
			return SnesGameId::Unknown;
		}
		for (const KnownSnesGame &game : kKnownSnesGames) {
			if (sha256 == game.sha256) {
				return game.id;
			}
		}
		return SnesGameId::Unknown;
	}

	const char* snesGameIdName(SnesGameId id) {
		for (const KnownSnesGame &game : kKnownSnesGames) {
			if (game.id == id) {
				return game.name;
			}
		}
		return "Unknown";
	}

} // namespace RetroRecomp::snes
