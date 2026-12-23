#pragma once
// Master System release executable trailer: the raw `.sms` image followed by
// a u64 little-endian payload size, a 64-byte SHA-256 hex digest and the
// 8-byte "SMSROM01" magic. Other platforms' trailers (MDROM1, SNESROM1,
// PSXCD100/PSXCD200) can never be mistaken for a Master System ROM.
#include "common/types.h"
#include <functional>
#include <string>
#include <vector>

namespace RetroRecomp::mastersystem {

	inline constexpr u64 kSmsEmbeddedRomLimit = 4ull * 1024ull * 1024ull;
	using SmsProgressCallback = std::function<void(u64 done, u64 total)>;

	struct SmsEmbeddedRom {
		bool present = false;
		std::vector<u8> data;
		std::string sha256;
	};

	// Appends the ROM image to `sourceExe` and writes the self-contained
	// release executable to `destination` (atomically, via a .tmp file).
	bool appendEmbeddedSmsRom(const std::string &sourceExe, const std::string &destination, const std::string &romPath, const std::string &sha256, std::string &error, SmsProgressCallback progress = {});

	SmsEmbeddedRom readEmbeddedSmsRom(const std::string &exePath);
	std::string readEmbeddedSmsRomHash(const std::string &exePath);

} // namespace RetroRecomp::mastersystem
