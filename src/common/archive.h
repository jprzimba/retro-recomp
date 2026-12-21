#pragma once
// Archive extraction for compressed ROM containers (.zip, .rar, .7z).
//
// The launcher extracts archives into a content-keyed cache directory and then
// treats every ROM image found inside as a normal queue item. Extraction uses
// the Windows built-in tar.exe (bsdtar/libarchive) for .zip and .rar, and the
// small 7zr.exe console tool fetched by compile.bat for .7z archives (7-Zip's
// LZMA/LZMA2 codecs are not available in Windows' bundled bsdtar).
#include <string>
#include <vector>

namespace RetroRecomp {

	// True for .zip, .rar and .7z paths (case-insensitive extension).
	[[nodiscard]] bool isArchivePath(const std::string &path);

	// True for the ROM/disc image extensions accepted inside an archive:
	// .bin, .md, .gen, .smd, .smc, .sfc, .swc, .fig, .cue, .iso.
	[[nodiscard]] bool isRomImageExtension(const std::string &path);

	struct ArchiveExtraction {
		bool ok = false;
		std::string error;
		// Extracted regular file paths (absolute or relative to the caller's
		// working directory, sorted lexicographically for deterministic queue
		// order). Archive metadata such as the cache marker is excluded.
		std::vector<std::string> files;
	};

	// Extracts archivePath into destinationDirectory (created recursively if
	// needed). The destination is not cleaned by this low-level helper.
	[[nodiscard]] ArchiveExtraction extractArchive(const std::string &archivePath, const std::string &destinationDirectory);

	// Extracts archivePath into cacheRoot/<archive-sha256>/ and returns the
	// extracted files. A completed extraction is reused on subsequent calls.
	// On failure, `error` explains what went wrong and any partial directory is
	// removed.
	[[nodiscard]] bool extractArchiveCached(const std::string &archivePath, const std::string &cacheRoot,
	                                        std::vector<std::string> &files, std::string &directory, std::string &error);

} // namespace RetroRecomp
