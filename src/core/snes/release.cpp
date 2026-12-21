#include "core/snes/release.h"
#include "core/snes/embedded_rom.h"
#include "common/paths.h"
#include "core/snes/cache.h"
#include <filesystem>
#include <fstream>
#include <system_error>

namespace RetroRecomp::snes {
	namespace {

		std::string parentDirectory(const std::string &path) {
			const auto parent = std::filesystem::path(toWide(path)).parent_path();
			return toUtf8(parent.wstring());
		}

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

		bool copyFile(const std::string &source, const std::string &destination, std::string &error) {
			std::error_code ec;
			if (!std::filesystem::exists(toWide(source), ec)) {
				error = "missing source file: " + source;
				return false;
			}
			ensureDirectory(parentDirectory(destination));
			std::filesystem::copy_file(toWide(source), toWide(destination), std::filesystem::copy_options::overwrite_existing, ec);
			if (ec) {
				error = "cannot copy " + source + " to " + destination + ": " + ec.message();
				return false;
			}
			return true;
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
				std::filesystem::path(toWide(snesReleaseExePath(romPath, releaseDirectory)))
					.filename()
					.wstring()
			);
			std::ofstream f(toWide(joinPath(releaseDirectory, "README.txt")), std::ios::trunc);
			if (!f) {
				return;
			}
			f << "Retro Recomp SNES release build\n\n"
			  << "Run \"" << exe << "\" to play directly, without the launcher.\n\n"
			  << "Files:\n"
			  << "  " << exe << "          self-contained game executable (ROM embedded)\n"
			  << "  snes_cache\\          persistent native x86-64 code cache (.snc)\n"
			  << "  saves\\               native cartridge saves (<game>.srm) and\n"
			  << "                       save-state slots (<game>_slot1..8.state)\n"
			  << "  settings.ini          presentation, audio and controller settings\n"
			  << "  nvngx_dlss.dll        NVIDIA DLSS runtime for Enhanced/RTX profiles (optional)\n"
			  << "  README.txt            this file\n\n"
			  << "Press F2 (or Back+Start / Share+Options / L3+R3, or use the window menu's\n"
			  << "Extras entry) while playing to open the in-game settings panel. It has a\n"
			  << "Video & Audio page (including Enable audio, volumes, High quality audio and\n"
			  << "Bass boost) and a Controls page for Keyboard/Xbox/PlayStation remapping.\n\n"
			  << "In-game keys: F8 save state, F9 load state, F6/F7 previous/next slot\n"
			  << "(8 slots, shown in the title bar), F5 reset, F2 Extras, F11 window mode.\n\n"
			  << "The SNES ROM is embedded inside the executable with the SNESROM1\n"
			  << "trailer, so the original ROM file is not required to play. Do not\n"
			  << "redistribute this executable: it contains copyrighted ROM data supplied\n"
			  << "by the user.\n";
		}

	} // namespace

	std::string snesReleaseExePath(const std::string &romPath, const std::string &releaseDirectory) {
		const std::string name = sanitizedStem(romPath) + ".exe";
		std::filesystem::path dir;
		if (releaseDirectory.empty()) {
			dir = std::filesystem::path(toWide(romPath)).parent_path();
		} else {
			dir = std::filesystem::path(toWide(releaseDirectory));
		}
		return toUtf8((dir / toWide(name)).wstring());
	}

	bool writeSnesReleaseBuild(const std::string &sourceGameExe, const std::string &releaseDirectory, const std::string &romPath, const std::string &sha256, const std::vector<u8> &romData, const std::string &cacheSource, std::string &error) {
		if (!ensureDirectory(releaseDirectory)) {
			error = "cannot create release directory: " + releaseDirectory;
			return false;
		}
		// The SNES cache lives in its own subdirectory so a Mega Drive cache copy
		// can never be served to the SNES pipeline (and vice versa).
		const std::string cacheDir = joinPath(releaseDirectory, snes::kSnesCacheDirName);
		if (!ensureDirectory(cacheDir)) {
			error = "cannot create release cache directory";
			return false;
		}

		const std::string gameExe = snesReleaseExePath(romPath, releaseDirectory);
		if (!appendEmbeddedSnesRom(sourceGameExe, gameExe, romData, sha256, error)) {
			return false;
		}
		if (!copyFile(cacheSource, joinPath(cacheDir, fileName(cacheSource)), error)) {
			return false;
		}

		// Older experiments wrote snes_game.ini; the new build carries the ROM
		// directly and does not need any metadata file.
		std::error_code iniEc;
		std::filesystem::remove(toWide(joinPath(releaseDirectory, "snes_game.ini")), iniEc);

		copyOptionalDlssRuntime(sourceGameExe, releaseDirectory);
		writeReadme(releaseDirectory, romPath);
		return true;
	}

	bool snesReleaseBuildMatches(const std::string &releaseDirectory, const std::string &romPath, const std::string &sha256) {
		if (sha256.empty()) {
			return false;
		}
		const std::string exe = snesReleaseExePath(romPath, releaseDirectory);
		if (readEmbeddedSnesRomHash(exe) != sha256) {
			return false;
		}
		std::error_code ec;
		// Any SNES cache file carrying the ROM hash counts (the key embeds the
		// platform/guest/backend, so the filename check is a cheap existence test).
		const std::string cacheDir = joinPath(releaseDirectory, snes::kSnesCacheDirName);
		if (!std::filesystem::exists(toWide(cacheDir), ec)) {
			return false;
		}
		for (const auto &entry : std::filesystem::directory_iterator(toWide(cacheDir), ec)) {
			if (!entry.is_regular_file()) {
				continue;
			}
			const std::string name = toUtf8(entry.path().filename().wstring());
			if (name.find(sha256) != std::string::npos) {
				return true;
			}
		}
		return false;
	}
} // namespace RetroRecomp::snes
