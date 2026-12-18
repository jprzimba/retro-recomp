#pragma once
// Known-game identification for the SNES platform, keyed by the raw
// (copier-header-stripped) ROM SHA-256. Deliberately separate from the
// Mega Drive GameId/game_id.cpp so SNES titles never share identity enums,
// per-game behavior or hash tables with Mega Drive titles.
#include <string>

namespace RetroRecomp::snes {

enum class SnesGameId {
    Unknown,
    SuperMarioWorld,
    ChronoTrigger,
    ContraIII,
    SuperCastlevaniaIV,
    SuperMetroid,
};

// Returns the known SNES game matching `sha256` (64 lowercase hex chars), or
// SnesGameId::Unknown.
[[nodiscard]] SnesGameId identifySnesGame(const std::string& sha256);

// Human-readable name, "Unknown" for unrecognised ROMs.
[[nodiscard]] const char* snesGameIdName(SnesGameId id);

} // namespace RetroRecomp::snes
