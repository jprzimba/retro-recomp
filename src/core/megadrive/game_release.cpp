#include "core/megadrive/game_release.h"
#include "core/megadrive/embedded_rom.h"
#include "common/paths.h"
#include "common/types.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace RetroRecomp {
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

		void copyD3DCompiler(const std::string &releaseDirectory) {
			wchar_t systemDir[MAX_PATH] {};
			if (!GetSystemDirectoryW(systemDir, MAX_PATH)) {
				return;
			}
			const std::filesystem::path source = std::filesystem::path(systemDir) / L"d3dcompiler_47.dll";
			const std::filesystem::path destination = std::filesystem::path(toWide(releaseDirectory)) / L"d3dcompiler_47.dll";
			std::error_code ec;
			if (!std::filesystem::exists(source, ec) || std::filesystem::exists(destination, ec)) {
				return;
			}
			CopyFileW(source.c_str(), destination.c_str(), FALSE);
		}

		// Optional NVIDIA DLSS runtime fetched by compile.bat: copy it beside
		// the packaged game so the standalone release can enable DLSS for the
		// Enhanced / RTX Remastered profiles without any external setup.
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
				std::filesystem::path(toWide(releaseExePath(romPath, releaseDirectory)))
					.filename()
					.wstring()
			);
			std::ofstream f(toWide(joinPath(releaseDirectory, "README.txt")), std::ios::trunc);
			if (!f) {
				return;
			}
			f << "Retro Recomp release build\n\n"
			  << "Run \"" << exe << "\" to play directly, without the launcher.\n\n"
			  << "Files:\n"
			  << "  " << exe << "          self-contained game executable (ROM embedded)\n"
			  << "  settings.ini           graphics/audio settings (optional)\n"
			  << "  cache\\                 persistent native x86-64 code cache\n"
			  << "  saves\\                 native cartridge saves (<game>.srm) and\n"
			  << "                         save-state slots (<game>_slot1..8.state)\n"
			  << "  input_movie.bin        last session's controller input (auto-recorded)\n"
			  << "  game.log               run log; contains a \"Possible hang\" warning\n"
			  << "                         with the guest PC if the game ever freezes\n"
			  << "  d3dcompiler_47.dll     optional local copy when available\n"
			  << "  nvngx_dlss.dll         NVIDIA DLSS runtime for Enhanced/RTX profiles (optional)\n\n"
			  << "In-game keys: F8 save state, F9 load state, F6/F7 previous/next slot\n"
			  << "(8 slots, shown in the title bar), F5 reset, F2 Extras, F11 window mode.\n\n"
			  << "The ROM is embedded inside the executable, so the original ROM file is\n"
			  << "not required to play. Do not redistribute this executable: it contains\n"
			  << "copyrighted ROM data supplied by the user.\n"
			  << "D3D11, DXGI, WASAPI and XInput are Windows system components; the MSVC\n"
			  << "runtime is linked statically, so no Visual C++ redistributable is needed.\n"
			  << "To rebuild or update the native cache, run Recompile ROM in the launcher.\n";
		}

	} // namespace

	std::string releaseExePath(const std::string &romPath, const std::string &releaseDirectory) {
		const std::string name = sanitizedStem(romPath) + ".exe";
		std::filesystem::path dir;
		if (releaseDirectory.empty()) {
			dir = std::filesystem::path(toWide(romPath)).parent_path();
		} else {
			dir = std::filesystem::path(toWide(releaseDirectory));
		}
		return toUtf8((dir / toWide(name)).wstring());
	}

	std::string readIniValue(const std::string &path, const std::string &key) {
		std::ifstream f(toWide(path));
		if (!f) {
			return {};
		}
		std::string line;
		while (std::getline(f, line)) {
			const auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			if (line.substr(0, eq) != key) {
				continue;
			}
			std::string value = line.substr(eq + 1);
			while (!value.empty() && (value.back() == '\r' || value.back() == '\n')) {
				value.pop_back();
			}
			return value;
		}
		return {};
	}

	bool writeReleaseBuild(const std::string &sourceGameExe, const std::string &releaseDirectory, const std::string &romPath, const std::string &sha256, const std::vector<u8> &romData, const std::string &cacheSource, std::string &error) {
		if (!ensureDirectory(releaseDirectory)) {
			error = "cannot create release directory: " + releaseDirectory;
			return false;
		}
		const std::string cacheDir = joinPath(releaseDirectory, "cache");
		if (!ensureDirectory(cacheDir)) {
			error = "cannot create release cache directory";
			return false;
		}

		const std::string gameExe = releaseExePath(romPath, releaseDirectory);
		if (!appendEmbeddedRom(sourceGameExe, gameExe, romData, sha256, error)) {
			return false;
		}
		if (!copyFile(cacheSource, joinPath(cacheDir, fileName(cacheSource)), error)) {
			return false;
		}

		// Older builds wrote game.ini; new builds carry the ROM directly and do not
		// need any metadata file.
		std::error_code iniEc;
		std::filesystem::remove(toWide(joinPath(releaseDirectory, "game.ini")), iniEc);

		copyD3DCompiler(releaseDirectory);
		copyOptionalDlssRuntime(sourceGameExe, releaseDirectory);
		writeReadme(releaseDirectory, romPath);
		return true;
	}

	bool releaseBuildMatches(const std::string &releaseDirectory, const std::string &romPath, const std::string &sha256) {
		if (sha256.empty()) {
			return false;
		}
		const std::string ini = joinPath(releaseDirectory, "game.ini");
		const std::string iniExe = readIniValue(ini, "exe");
		const std::string derivedExe = fileName(releaseExePath(romPath, releaseDirectory));

		auto hasEmbeddedHash = [&](const std::string &path) {
			return std::filesystem::exists(toWide(path)) && readEmbeddedRomHash(path) == sha256;
		};

		bool found = false;
		if (!iniExe.empty()) {
			found = hasEmbeddedHash(joinPath(releaseDirectory, iniExe));
		}
		if (!found) {
			found = hasEmbeddedHash(joinPath(releaseDirectory, derivedExe));
		}
		if (!found) {
			// game.ini may have been deleted or edited; scan the release folder for
			// an executable carrying the matching embedded ROM hash.
			std::error_code ec;
			for (const auto &entry : std::filesystem::directory_iterator(toWide(releaseDirectory), ec)) {
				if (!entry.is_regular_file()) {
					continue;
				}
				if (entry.path().extension() != L".exe") {
					continue;
				}
				if (readEmbeddedRomHash(toUtf8(entry.path().wstring())) == sha256) {
					found = true;
					break;
				}
			}
		}
		if (!found) {
			// Legacy build without an embedded ROM: accept game.ini metadata.
			const std::string legacy = joinPath(releaseDirectory, iniExe.empty() ? derivedExe : iniExe);
			if (!std::filesystem::exists(toWide(legacy)) || readIniValue(ini, "sha256") != sha256) {
				return false;
			}
		}

		std::error_code ec;
		return std::filesystem::exists(
			toWide(joinPath(joinPath(releaseDirectory, "cache"), sha256 + ".mdc")), ec
		);
	}

} // namespace RetroRecomp
