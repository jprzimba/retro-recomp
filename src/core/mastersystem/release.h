#pragma once
// Master System release layout, kept separate from Release/ (Mega Drive),
// ReleaseSNES/ and ReleasePSX/:
//   <projectRoot>/ReleaseSMS/<ROM stem>.exe  (smsgame host + embedded SMSROM01 ROM)
// There is no native SMS code cache yet, so the release carries only the host
// executable and the embedded ROM.
#include "core/mastersystem/embedded_rom.h"
#include <string>

namespace RetroRecomp::mastersystem {

	std::string smsReleaseExePath(const std::string &romPath, const std::string &releaseDirectory);

	bool writeSmsReleaseBuild(const std::string &sourceGameExe, const std::string &releaseDirectory, const std::string &romPath, const std::string &sha256, std::string &error, SmsProgressCallback progress = {});
	bool smsReleaseBuildMatches(const std::string &releaseDirectory, const std::string &romPath, const std::string &sha256);

} // namespace RetroRecomp::mastersystem
