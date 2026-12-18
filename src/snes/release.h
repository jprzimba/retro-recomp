#pragma once
// SNES release layout, kept separate from the Mega Drive Release folder so a
// SNES build and a Mega Drive build can never share an executable, cache or
// README:
//   <projectRoot>/ReleaseSNES/<ROM stem>.exe  (game host + embedded SNES ROM)
//   <projectRoot>/ReleaseSNES/snes_cache/<key>.snc
// The executable trailer is the SNES one (SNESROM1); see
// snes/embedded_rom.h.
#include "common/types.h"
#include <string>
#include <vector>

namespace RetroRecomp::snes {

std::string snesReleaseExePath(const std::string& romPath, const std::string& releaseDirectory);

// Copies the SNES game host with the ROM embedded in its SNES trailer, copies
// the native cache and writes the release README. Existing files are replaced
// and legacy snes_game.ini metadata is removed.
bool writeSnesReleaseBuild(const std::string& sourceGameExe, const std::string& releaseDirectory,
                           const std::string& romPath, const std::string& sha256,
                           const std::vector<u8>& romData, const std::string& cacheSource,
                           std::string& error);

// True when a release executable carries the matching embedded SNES ROM hash
// and the cached native code is present. No metadata file is required.
bool snesReleaseBuildMatches(const std::string& releaseDirectory, const std::string& romPath,
                             const std::string& sha256);

} // namespace RetroRecomp::snes
