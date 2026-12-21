#include "core/psx/release.h"
#include "common/paths.h"
#include "core/psx/embedded_rom.h"
#include "core/psx/recompiler/jit.h"
#include <filesystem>
#include <fstream>
#include <system_error>

namespace RetroRecomp::psx {
	namespace {

		std::string parentDirectory(const std::string &path) {
			const auto parent = std::filesystem::path(toWide(path)).parent_path();
			return toUtf8(parent.wstring());
		}

		std::string sanitizedStem(const std::string &discPath) {
			std::wstring stem = std::filesystem::path(toWide(discPath)).stem().wstring();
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

		void writeReadme(const std::string &releaseDirectory, const std::string &discPath) {
			const std::string exe = toUtf8(
				std::filesystem::path(toWide(psxReleaseExePath(discPath, releaseDirectory)))
					.filename()
					.wstring()
			);
			std::ofstream f(toWide(joinPath(releaseDirectory, "README.txt")), std::ios::trunc);
			if (!f) {
				return;
			}
			f << "Retro Recomp PlayStation release build (experimental)\n\n"
			  << "Run \"" << exe << "\" to play directly, without the launcher.\n\n"
			  << "Files:\n"
			  << "  " << exe << "          self-contained game executable (disc/tracks embedded, PSXCD100/PSXCD200 trailer)\n"
			  << "  psx_cache\\          persistent native x86-64 code cache (.psxc)\n"
			  << "  settings.ini          presentation, audio and controller settings\n"
			  << "  nvngx_dlss.dll        NVIDIA DLSS runtime for Enhanced/RTX profiles (optional)\n"
			  << "  README.txt            this file\n\n"
			  << "A Sony PlayStation BIOS image (512 KiB) is required and is not included.\n"
			  << "Place bios/SCPH1001.BIN next to the executable or set biosPath in\n"
			  << "settings.ini; alternatively place it in the project's bios/ folder\n"
			  << "when using the launcher. The BIOS never leaves your machine.\n\n"
			  << "Press F2 (or Back+Start / Share+Options / L3+R3) while playing to open\n"
			  << "the in-game Extras settings panel (Video & Audio and Controls pages).\n\n"
			  << "The PlayStation disc image and any CUE audio tracks are embedded inside the\n"
			  << "executable with the PSXCD100/PSXCD200 trailer, so the original disc\n"
			  << "image and track files are not required to play.\n"
			  << "Do not redistribute this executable: it contains copyrighted game data\n"
			  << "supplied by the user.\n";
		}

	} // namespace

	std::string psxReleaseExePath(const std::string &discPath, const std::string &releaseDirectory) {
		const std::string name = sanitizedStem(discPath) + ".exe";
		std::filesystem::path dir;
		if (releaseDirectory.empty()) {
			dir = std::filesystem::path(toWide(discPath)).parent_path();
		} else {
			dir = std::filesystem::path(toWide(releaseDirectory));
		}
		return toUtf8((dir / toWide(name)).wstring());
	}

	bool writeInitialPsxCache(const PsxDisc &disc, const std::string &cacheDir, std::string &cachePath, std::string &error) {
		if (!disc.info.valid || disc.sha256.empty()) {
			error = "disc is not valid";
			return false;
		}
		if (!ensureDirectory(cacheDir)) {
			error = "cannot create PSX cache directory";
			return false;
		}
		cachePath = joinPath(cacheDir, psxCacheKey(disc.sha256) + kPsxCacheExtension);
		PsxJit emptyJit;
		return savePsxCache(emptyJit, disc, cachePath, error);
	}

	bool writePsxReleaseBuild(const std::string &sourceGameExe, const std::string &releaseDirectory, const std::string &discPath, const PsxDisc &disc, const std::string &cacheSource, std::string &error, PsxProgressCallback progress) {
		if (!disc.info.valid) {
			error = "disc image is not a valid PlayStation disc";
			return false;
		}
		if (!ensureDirectory(releaseDirectory)) {
			error = "cannot create release directory: " + releaseDirectory;
			return false;
		}
		const std::string cacheDir = joinPath(releaseDirectory, kPsxCacheDirName);
		if (!ensureDirectory(cacheDir)) {
			error = "cannot create PSX release cache directory";
			return false;
		}
		const std::string gameExe = psxReleaseExePath(discPath, releaseDirectory);
		// Embed all tracks for multi-track CUE discs; single-track discs keep the
		// original raw PSXCD100 payload (and never embed the CUE text).
		bool embedded = false;
		if (disc.cueTracks.size() > 1) {
			std::vector<PsxEmbeddedTrackSource> sources;
			sources.reserve(disc.cueTracks.size());
			for (const auto &track : disc.cueTracks) {
				PsxEmbeddedTrackSource source;
				source.filePath = track.filePath;
				source.number = track.number;
				source.audio = track.audio;
				source.sectorSize = track.sectorSize;
				source.index01Frames = track.index01Frames;
				source.pregapFrames = track.pregapFrames;
				source.frameCount = track.frameCount;
				sources.push_back(std::move(source));
			}
			embedded = appendEmbeddedPsxDiscTracks(sourceGameExe, gameExe, sources, disc.sha256, error, progress);
		} else {
			const std::string imagePath = disc.imagePath.empty() ? discPath : disc.imagePath;
			embedded = appendEmbeddedPsxDisc(sourceGameExe, gameExe, imagePath, disc.sha256, error, progress);
		}
		if (!embedded) {
			return false;
		}
		if (!copyFile(cacheSource, joinPath(cacheDir, fileName(cacheSource)), error)) {
			return false;
		}
		std::error_code iniEc;
		std::filesystem::remove(toWide(joinPath(releaseDirectory, "psx_game.ini")), iniEc);
		copyOptionalDlssRuntime(sourceGameExe, releaseDirectory);
		writeReadme(releaseDirectory, discPath);
		return true;
	}

	bool psxReleaseBuildMatches(const std::string &releaseDirectory, const std::string &discPath, const std::string &sha256) {
		if (sha256.empty()) {
			return false;
		}
		const std::string exe = psxReleaseExePath(discPath, releaseDirectory);
		if (readEmbeddedPsxDiscHash(exe) != sha256) {
			return false;
		}
		std::error_code ec;
		const std::string cacheDir = joinPath(releaseDirectory, kPsxCacheDirName);
		if (!std::filesystem::exists(toWide(cacheDir), ec)) {
			return false;
		}
		for (const auto &entry : std::filesystem::directory_iterator(toWide(cacheDir), ec)) {
			if (!entry.is_regular_file()) {
				continue;
			}
			if (entry.path().filename().wstring().find(toWide(sha256)) != std::wstring::npos) {
				return true;
			}
		}
		return false;
	}

} // namespace RetroRecomp::psx
