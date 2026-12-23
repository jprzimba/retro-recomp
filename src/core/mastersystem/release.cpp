#include "core/mastersystem/release.h"

#include "common/paths.h"
#include "core/mastersystem/embedded_rom.h"

#include <filesystem>
#include <fstream>
#include <system_error>

namespace RetroRecomp::mastersystem {
	namespace {

		std::string sanitizedStem(const std::string &romPath) {
			std::wstring stem = std::filesystem::path(toWide(romPath)).stem().wstring();
			if (stem.empty()) {
				stem = L"Game";
			}
			for (wchar_t &ch : stem) {
				if (ch < 32 || ch == L'<' || ch == L'>' || ch == L':' || ch == L'"' || ch == L'/' || ch == L'\\' || ch == L'|' || ch == L'?' || ch == L'*') {
					ch = L'_';
				}
			}
			while (!stem.empty() && (stem.back() == L' ' || stem.back() == L'.')) {
				stem.pop_back();
			}
			if (stem.empty()) {
				stem = L"Game";
			}
			return toUtf8(stem);
		}

		void copyOptionalDlssRuntime(const std::string &sourceGameExe, const std::string &releaseDirectory) {
			std::error_code ec;
			const std::filesystem::path source = std::filesystem::path(toWide(sourceGameExe)).parent_path() / L"nvngx_dlss.dll";
			const std::filesystem::path destination = std::filesystem::path(toWide(releaseDirectory)) / L"nvngx_dlss.dll";
			if (!std::filesystem::exists(source, ec)) {
				return;
			}
			std::filesystem::copy_file(source, destination, std::filesystem::copy_options::overwrite_existing, ec);
		}

		void writeReadme(const std::string &releaseDirectory, const std::string &romPath) {
			const std::string exe = toUtf8(
				std::filesystem::path(toWide(smsReleaseExePath(romPath, releaseDirectory)))
					.filename()
					.wstring()
			);
			std::ofstream f(toWide(joinPath(releaseDirectory, "README.txt")), std::ios::trunc);
			if (!f) {
				return;
			}
			f << "Retro Recomp Master System release build (experimental)\n\n"
			  << "Run \"" << exe << "\" to play directly, without the launcher.\n\n"
			  << "Files:\n"
			  << "  " << exe << "          self-contained game executable (SMS ROM embedded, SMSROM01 trailer)\n"
			  << "  settings.ini          presentation, audio and controller settings\n"
			  << "  nvngx_dlss.dll        NVIDIA DLSS runtime for Enhanced/RTX profiles (optional)\n"
			  << "  README.txt            this file\n\n"
			  << "Press F2 (or Back+Start / Share+Options / L3+R3) while playing to open\n"
			  << "the in-game Extras settings panel (Video & Audio and Controls pages).\n"
			  << "F5 resets the console, F11 cycles the window mode, Esc quits.\n\n"
			  << "Do not redistribute this executable: it contains copyrighted game data\n"
			  << "supplied by the user.\n";
		}

	} // namespace

	std::string smsReleaseExePath(const std::string &romPath, const std::string &releaseDirectory) {
		const std::string name = sanitizedStem(romPath) + ".exe";
		std::filesystem::path dir;
		if (releaseDirectory.empty()) {
			dir = std::filesystem::path(toWide(romPath)).parent_path();
		} else {
			dir = std::filesystem::path(toWide(releaseDirectory));
		}
		return toUtf8((dir / toWide(name)).wstring());
	}

	bool writeSmsReleaseBuild(const std::string &sourceGameExe, const std::string &releaseDirectory, const std::string &romPath, const std::string &sha256, std::string &error, SmsProgressCallback progress) {
		if (!ensureDirectory(releaseDirectory)) {
			error = "cannot create release directory: " + releaseDirectory;
			return false;
		}
		const std::string gameExe = smsReleaseExePath(romPath, releaseDirectory);
		if (!appendEmbeddedSmsRom(sourceGameExe, gameExe, romPath, sha256, error, progress)) {
			return false;
		}
		copyOptionalDlssRuntime(sourceGameExe, releaseDirectory);
		writeReadme(releaseDirectory, romPath);
		return true;
	}

	bool smsReleaseBuildMatches(const std::string &releaseDirectory, const std::string &romPath, const std::string &sha256) {
		if (sha256.empty()) {
			return false;
		}
		return readEmbeddedSmsRomHash(smsReleaseExePath(romPath, releaseDirectory)) == sha256;
	}

} // namespace RetroRecomp::mastersystem
