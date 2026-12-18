#pragma once
#include "common/types.h"
#include <string>
#include <vector>

namespace RetroRecomp {

// Direct-play release layout:
//   <projectRoot>/Release/<ROM stem>.exe   (game host with embedded ROM)
//   <projectRoot>/Release/settings.ini
//   <projectRoot>/Release/cache/<sha256>.mdc
// The exe runs without the external ROM and without any metadata file. The
// launcher identifies it by the SHA-256 embedded in its trailer.

std::string releaseExePath(const std::string& romPath, const std::string& releaseDirectory);

// Reads a key=value entry from a small .ini file. Returns an empty string when
// the file or key is missing. Kept for legacy builds that used game.ini.
std::string readIniValue(const std::string& path, const std::string& key);

// Copies the game executable with the ROM embedded in its trailer, copies the
// cache and, when available, the D3DCompiler runtime DLL. Existing files are
// replaced and legacy game.ini metadata is removed.
bool writeReleaseBuild(const std::string& sourceGameExe,
                       const std::string& releaseDirectory,
                       const std::string& romPath,
                       const std::string& sha256,
                       const std::vector<u8>& romData,
                       const std::string& cacheSource,
                       std::string& error);

// True when a release executable carries the matching embedded ROM hash and
// the cached native code is present. No metadata file is required.
bool releaseBuildMatches(const std::string& releaseDirectory,
                         const std::string& romPath,
                         const std::string& sha256);

} // namespace RetroRecomp
