#pragma once
// PSX release executable trailer. Single-track discs keep the original
// PSXCD100 layout (raw disc bytes + u64 size + 64-byte SHA-256 hex + 8-byte
// magic). Multi-track discs (data track plus CD-DA audio tracks) use the
// PSXCD200 layout: a track manifest followed by all track files in one payload,
// with the same footer magic/size/SHA framing. Other platforms' releases can
// never be mistaken for a PlayStation disc.
#include "core/psx/psx_types.h"
#include <string>
#include <vector>

namespace RetroRecomp::psx {

	inline constexpr u64 kPsxEmbeddedDiscLimit = 3ull * 1024ull * 1024ull * 1024ull;

	struct PsxEmbeddedTrack {
		u32 number = 0;
		bool audio = false;
		u32 sectorSize = 2352;
		u32 index01Frames = 0;
		u32 pregapFrames = 0;
		u32 frameCount = 0;
		u64 dataOffset = 0; // byte offset within the embedded payload
		u64 dataSize = 0;
	};

	struct PsxEmbeddedTrackSource {
		std::string filePath;
		u32 number = 0;
		bool audio = false;
		u32 sectorSize = 2352;
		u32 index01Frames = 0;
		u32 pregapFrames = 0;
		u32 frameCount = 0;
	};

	struct PsxEmbeddedDisc {
		bool present = false;
		std::vector<u8> data; // raw disc image (PSXCD100) or archive payload (PSXCD200)
		std::string sha256;
		bool multiTrack = false;
		std::vector<PsxEmbeddedTrack> tracks;
		u64 discSize = 0; // original disc data size used by the cache identity
	};

	// Appends a raw single-track disc image with the legacy PSXCD100 trailer.
	bool appendEmbeddedPsxDisc(const std::string &sourceExe, const std::string &destination, const std::string &discImagePath, const std::string &sha256, std::string &error, PsxProgressCallback progress = {});

	// Appends a multi-track disc archive with the PSXCD200 trailer.
	bool appendEmbeddedPsxDiscTracks(const std::string &sourceExe, const std::string &destination, const std::vector<PsxEmbeddedTrackSource> &tracks, const std::string &sha256, std::string &error, PsxProgressCallback progress = {});

	PsxEmbeddedDisc readEmbeddedPsxDisc(const std::string &exePath);
	std::string readEmbeddedPsxDiscHash(const std::string &exePath);

} // namespace RetroRecomp::psx
