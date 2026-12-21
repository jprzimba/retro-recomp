#pragma once
// PlayStation CD image container: detects raw MODE2/2352 `.bin` and 2048-byte
// ISO images, parses CUE sheets, reads the ISO9660 volume descriptor, locates
// SYSTEM.CNF and the boot PS-X EXE header, and computes the disc SHA-256.
// The disc image is the PSX platform's ROM: it is never modified.
#include "core/psx/psx_types.h"
#include <string>
#include <vector>

namespace RetroRecomp::psx {

	enum class PsxDiscLayout {
		Unknown,
		Iso9660_2048, // plain 2048-byte user-data sectors
		Raw2352Mode2, // raw CD MODE2/2352 (user data at +24)
		Raw2352Mode1, // raw CD MODE1/2352 (user data at +16)
	};

	// Parsed CUE sheet track. Multi-bin PlayStation dumps (data track plus
	// CD-DA audio tracks) are kept as one disc with an ordered track list.
	struct PsxCueTrack {
		u32 number = 0; // 1-based CUE TRACK number
		bool audio = false;
		std::string mode; // e.g. MODE2/2352, MODE1/2352, AUDIO
		std::string file; // file name as written in the CUE
		std::string filePath; // resolved path relative to the CUE directory
		u32 sectorSize = 2352;
		bool hasIndex00 = false;
		u32 index00Frames = 0;
		u32 index01Frames = 0;
		u32 totalFileFrames = 0;
		u32 pregapFrames = 0;
		u32 frameCount = 0; // frames from INDEX01 to end of file
		u32 startLba = 0; // physical disc LBA of INDEX01
		u64 fileSizeBytes = 0;
	};

	struct PsxDiscInfo {
		bool valid = false;
		std::string validationMessage;
		PsxDiscLayout layout = PsxDiscLayout::Unknown;
		u32 sectorSize = 0;
		u32 userOffset = 0;
		u64 fileSize = 0;
		u32 sectorCount = 0;
		std::string systemId;
		std::string volumeId;
		std::string region; // from license string prefix or SYSTEM.CNF
		std::string bootFile; // e.g. SCUS_949.00;1
		std::string bootPathRaw; // cdrom:\SCUS_949.00;1
		u32 bootLba = 0;
		u32 bootSize = 0;
		bool psxExe = false;
		u32 entryPc = 0;
		u32 gp = 0;
		u32 loadAddr = 0;
		u32 textSize = 0;
		u32 stackBase = 0;
		u32 stackOffset = 0;
		std::string cueFile;
		u32 trackCount = 1;
	};

	struct PsxDisc {
		std::string path; // path supplied by the caller (cue or bin/iso)
		std::string fileName;
		std::string imagePath; // data track BIN/ISO file whose bytes are read
		std::string sha256;
		PsxDiscInfo info;
		std::vector<PsxCueTrack> cueTracks; // ordered tracks when loaded from a CUE

		bool load(const std::string &discPath, PsxProgressCallback progress = {});
		// Loads already-read bytes (tests / embedded images). The bytes are kept
		// in `embeddedData` and read through the same layout path.
		bool loadFromMemory(std::vector<u8> bytes, const std::string &sourceName);

		// Reads `size` bytes of user data starting at sector `lba` (which must
		// cover user data only, without sync/header bytes).
		bool readUserData(u32 lba, u8* out, u32 size) const;
		// Reads one full logical 2048-byte sector.
		bool readSector2048(u32 lba, u8 out[2048]) const;

		const std::vector<u8> &bytes() const {
			return memoryImage_;
		}
		bool streaming() const {
			return memoryImage_.empty();
		}

	private:
		std::vector<u8> memoryImage_;
		u64 dataTrackSize_ = 0;
		bool parseIso9660();
		bool parseSystemCnf(u32 lba, u32 size);
		bool findIsoFile(const std::string &path, u32 &lba, u32 &size) const;
		bool parsePsxExeHeader(u32 lba, u32 size);
	};

	// Pure content probe used by platform identification before any extension
	// fallback. Looks for an ISO9660 primary volume descriptor whose system id
	// declares PLAYSTATION at the standard 2048/2352 sector positions, or a
	// PS-X EXE header.
	bool probePsxImage(const u8* data, size_t size, std::string* detail = nullptr);

	// Cheap file probe for large discs (reads only the probe window).
	bool probePsxImageFile(const std::string &path, std::string* detail = nullptr);

	// Parses all FILE/TRACK/INDEX entries in a CUE sheet, resolves each BIN
	// path relative to the CUE directory and computes physical track starts.
	bool parsePsxCue(const std::string &cuePath, std::vector<PsxCueTrack> &tracks, std::string* error = nullptr);

	// If `path` is a track BIN referenced by a sibling CUE sheet, returns that
	// CUE path so multi-track selections are handled as one disc.
	bool resolvePsxCuePathForFile(const std::string &path, std::string &cuePath, std::string* error = nullptr);

	// Canonical SHA-256 string for a disc path. A CUE hashes its data track
	// (and any audio tracks, in order) so multi-track discs get one identity.
	// `progress` receives streaming byte counts when supplied.
	std::string psxDiscSha256ForPath(const std::string &path, PsxProgressCallback progress = {});

} // namespace RetroRecomp::psx
