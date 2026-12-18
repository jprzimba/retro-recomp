#include "snes/game_id.h"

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
    {SnesGameId::SuperMarioWorld, "Super Mario World",
     "0838e531fe22c077528febe14cb3ff7c492f1f5fa8de354192bdff7137c27f5b"},
};

} // namespace

SnesGameId identifySnesGame(const std::string& sha256) {
    if (sha256.size() != 64) return SnesGameId::Unknown;
    for (const KnownSnesGame& game : kKnownSnesGames) {
        if (sha256 == game.sha256) return game.id;
    }
    return SnesGameId::Unknown;
}

const char* snesGameIdName(SnesGameId id) {
    for (const KnownSnesGame& game : kKnownSnesGames) {
        if (game.id == id) return game.name;
    }
    return "Unknown";
}

} // namespace RetroRecomp::snes
