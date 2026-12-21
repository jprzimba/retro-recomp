#pragma once
#include "common/types.h"
#include <string>
#include <vector>

namespace RetroRecomp {

	// Which console an image belongs to. This is identification only: it never
	// claims a platform is supported, it only tells the launcher (and tools)
	// which pipeline a file should go to.
	enum class RomPlatform { Unknown,
		                     MegaDrive,
		                     Snes,
		                     Psx };

	struct RomPlatformInfo {
		RomPlatform platform = RomPlatform::Unknown;
		std::string consoleName; // "Sega Mega Drive", "Super Nintendo (SNES)", "Unknown console"
		std::string detail; // how the identification was made (header vs extension)
	};

	// Identify the console from the raw file image and its file name.
	//
	// Order of evidence:
	//   1. SNES internal-header probe (LoROM/HiROM/ExHiROM map byte + checksum/complement
	//      pair + aligned in-range reset vector), checked first because a .bin can
	//      hold a SNES image and a copier .smc header shifts the offsets. The
	//      probe mirrors the full parse in RetroRecomp::snes::SnesRom (src/core/snes/rom.cpp);
	//      the full parse stays the single source of truth for header semantics.
	//   2. Mega Drive "SEGA" console-name signature at $100.
	//   3. File extension as a hint for headerless dumps (.smc/.sfc/.swc/.fig ->
	//      SNES, .bin/.md/.gen/.smd -> Mega Drive).
	//   4. Unknown.
	[[nodiscard]] RomPlatformInfo identifyRomPlatform(const std::vector<u8> &data, const std::string &fileName);

	// True when the image carries a plausible SNES internal header
	// (LoROM/HiROM/ExHiROM), accounting for a 512-byte copier header. The file
	// extension is NOT
	// considered, so callers can use it as pure content evidence - e.g. the
	// Mega Drive loader uses it to avoid treating an SNES copier image (whose
	// header can start with the SMD $AABB marker) as an interleaved dump.
	[[nodiscard]] bool hasSnesInternalHeader(const std::vector<u8> &data);

} // namespace RetroRecomp
