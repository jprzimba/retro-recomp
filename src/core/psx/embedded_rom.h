#pragma once
// PSX release executable trailer. Same on-disk layout as the Mega Drive and
// SNES trailers (ROM/CD bytes + u64 size + 64-byte SHA-256 hex + 8-byte magic),
// but with its own PSXCD100 magic so other platforms' releases can never be
// mistaken for a PlayStation disc.
#include "core/psx/psx_types.h"
#include <string>
#include <vector>

namespace RetroRecomp::psx {

	inline constexpr u64 kPsxEmbeddedDiscLimit = 3ull * 1024ull * 1024ull * 1024ull;

	struct PsxEmbeddedDisc {
		bool present = false;
		std::vector<u8> data;
		std::string sha256;
	};

	// Appends the raw disc image file to a copy of `sourceExe` with the PSX
	// trailer. The disc file is streamed so large CD images do not need to be
	// buffered in memory.
	bool appendEmbeddedPsxDisc(const std::string &sourceExe, const std::string &destination, const std::string &discImagePath, const std::string &sha256, std::string &error, PsxProgressCallback progress = {});

	PsxEmbeddedDisc readEmbeddedPsxDisc(const std::string &exePath);
	std::string readEmbeddedPsxDiscHash(const std::string &exePath);

} // namespace RetroRecomp::psx
