#pragma once
// PSX release layout, kept separate from Release/ (Mega Drive) and
// ReleaseSNES/ (SNES):
//   <projectRoot>/ReleasePSX/<disc stem>.exe  (psxgame host + embedded PSXCD100/PSXCD200 disc)
//   <projectRoot>/ReleasePSX/psx_cache/<key>.psxc
// A PSX build requires a user-supplied 512 KiB BIOS image (bios/SCPH1001.BIN or
// the configured BIOS path); copyrighted BIOS files are never embedded.
#include "core/psx/disc.h"
#include <string>

namespace RetroRecomp::psx {

	std::string psxReleaseExePath(const std::string &discPath, const std::string &releaseDirectory);

	bool writePsxReleaseBuild(const std::string &sourceGameExe, const std::string &releaseDirectory, const std::string &discPath, const PsxDisc &disc, const std::string &cacheSource, std::string &error, PsxProgressCallback progress = {});
	bool psxReleaseBuildMatches(const std::string &releaseDirectory, const std::string &discPath, const std::string &sha256);

	// Validates the disc and writes an initial empty native cache entry for the
	// disc hash (the JIT compiles blocks on demand and persists them on exit).
	bool writeInitialPsxCache(const PsxDisc &disc, const std::string &cacheDir, std::string &cachePath, std::string &error);

} // namespace RetroRecomp::psx
