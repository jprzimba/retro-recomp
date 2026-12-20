#pragma once
#include "core/megadrive/rom.h"
#include "core/megadrive/recompiler/jit.h"
#include <string>

namespace RetroRecomp {

	struct CacheLoadResult {
		bool ok = false;
		std::string error;
		u32 entries = 0;
	};

	// Persistent native-code cache. The cache is keyed by the ROM SHA-256 and every
	// entry carries its own CRC-32. Corrupt entries are rejected, never executed.
	CacheLoadResult loadNativeCache(Jit &jit, const Rom &rom, const std::string &path);
	bool saveNativeCache(const Jit &jit, const Rom &rom, const std::string &path, std::string &error);
	std::string defaultCachePath(const Rom &rom, const std::string &cacheDirectory);

} // namespace RetroRecomp
