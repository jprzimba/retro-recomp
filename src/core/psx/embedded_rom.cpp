#include "core/psx/embedded_rom.h"
#include "common/paths.h"
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace RetroRecomp::psx {
	namespace {
		// Eight-byte magics: legacy "PSXCD100" and multi-track "PSXCD200".
		constexpr char kMagicLegacy[8] = { 'P', 'S', 'X', 'C', 'D', '1', '0', '0' };
		constexpr char kMagicMulti[8] = { 'P', 'S', 'X', 'C', 'D', '2', '0', '0' };
		constexpr char kTrackPayloadMagic[8] = { 'P', 'S', 'X', 'T', 'R', 'K', '0', '1' };
		constexpr u32 kTrackPayloadVersion = 1;
		constexpr std::streamoff kTrailerSize = static_cast<std::streamoff>(sizeof(u64) + 64 + 8);

		void writeU32(std::vector<u8> &out, u32 v) {
			out.push_back(static_cast<u8>(v));
			out.push_back(static_cast<u8>(v >> 8));
			out.push_back(static_cast<u8>(v >> 16));
			out.push_back(static_cast<u8>(v >> 24));
		}

		void writeU64(std::vector<u8> &out, u64 v) {
			for (int i = 0; i < 8; ++i) {
				out.push_back(static_cast<u8>(v >> (i * 8)));
			}
		}

		u32 readU32(const u8* p) {
			return static_cast<u32>(p[0]) | (static_cast<u32>(p[1]) << 8) | (static_cast<u32>(p[2]) << 16) | (static_cast<u32>(p[3]) << 24);
		}

		u64 readU64(const u8* p) {
			u64 v = 0;
			for (int i = 0; i < 8; ++i) {
				v |= static_cast<u64>(p[i]) << (i * 8);
			}
			return v;
		}

		std::string normalizedSha(const std::string &sha256) {
			std::string sha = sha256;
			if (sha.size() > 64) {
				sha.resize(64);
			}
			if (sha.size() < 64) {
				sha.append(64 - sha.size(), '0');
			}
			return sha;
		}

		struct TrailerInfo {
			bool valid = false;
			bool multiTrack = false;
			u64 size = 0;
			std::string sha;
			std::streamoff dataOffset = 0;
		};

		TrailerInfo readTrailer(std::ifstream &in, std::streamoff fileSize) {
			TrailerInfo t;
			if (fileSize < kTrailerSize) {
				return t;
			}
			in.seekg(fileSize - kTrailerSize);
			u64 size = 0;
			char sha[64] {};
			char magic[8] {};
			in.read(reinterpret_cast<char*>(&size), sizeof(size));
			in.read(sha, 64);
			in.read(magic, sizeof(magic));
			if (!in) {
				return t;
			}
			const bool legacy = std::memcmp(magic, kMagicLegacy, sizeof(magic)) == 0;
			const bool multi = std::memcmp(magic, kMagicMulti, sizeof(magic)) == 0;
			if (!legacy && !multi) {
				return t;
			}
			if (size == 0 || size > kPsxEmbeddedDiscLimit || static_cast<std::streamoff>(size) > fileSize - kTrailerSize) {
				return t;
			}
			t.valid = true;
			t.multiTrack = multi;
			t.size = size;
			t.sha.assign(sha, strnlen_s(sha, 64));
			t.dataOffset = fileSize - kTrailerSize - static_cast<std::streamoff>(size);
			return t;
		}

		void writeFooter(std::ofstream &out, u64 payloadSize, const std::string &sha256, const char magic[8]) {
			const std::string sha = normalizedSha(sha256);
			out.write(reinterpret_cast<const char*>(&payloadSize), sizeof(payloadSize));
			out.write(sha.data(), static_cast<std::streamsize>(sha.size()));
			out.write(magic, 8);
		}

		bool copyFileToStream(const std::string &path, std::ofstream &out, std::vector<char> &buffer, u64 &copied, u64 total, PsxProgressCallback progress, std::string &error) {
			std::ifstream in(std::filesystem::path(toWide(path)), std::ios::binary);
			if (!in) {
				error = "cannot open track image: " + path;
				return false;
			}
			while (in) {
				in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
				const std::streamsize got = in.gcount();
				if (got > 0) {
					out.write(buffer.data(), got);
					copied += static_cast<u64>(got);
					if (progress) {
						progress(copied, total);
					}
				}
			}
			if (in.bad()) {
				error = "failed while copying track image: " + path;
				return false;
			}
			return true;
		}
	} // namespace

	bool appendEmbeddedPsxDisc(const std::string &sourceExe, const std::string &destination, const std::string &discImagePath, const std::string &sha256, std::string &error, PsxProgressCallback progress) {
		std::error_code ec;
		const auto discPath = std::filesystem::path(toWide(discImagePath));
		const u64 discSize = std::filesystem::exists(discPath, ec) ? static_cast<u64>(std::filesystem::file_size(discPath, ec)) : 0;
		if (discSize == 0 || ec) {
			error = "disc image missing or empty";
			return false;
		}
		if (discSize > kPsxEmbeddedDiscLimit) {
			error = "disc image is too large to embed";
			return false;
		}
		if (std::filesystem::exists(toWide(destination), ec) && std::filesystem::equivalent(toWide(sourceExe), toWide(destination), ec)) {
			error = "source and destination executables are the same file";
			return false;
		}
		std::ifstream inDisc(discPath, std::ios::binary);
		if (!inDisc) {
			error = "cannot open disc image";
			return false;
		}
		std::ifstream inExe(toWide(sourceExe), std::ios::binary);
		if (!inExe) {
			error = "cannot open game executable";
			return false;
		}

		const std::string temp = destination + ".tmp";
		std::filesystem::remove(toWide(temp), ec);
		std::ofstream out(toWide(temp), std::ios::binary | std::ios::trunc);
		if (!out) {
			error = "cannot create release executable";
			return false;
		}

		std::vector<char> buffer(1 << 20);
		const u64 exeSize = static_cast<u64>(inExe.seekg(0, std::ios::end).tellg());
		inExe.seekg(0, std::ios::beg);
		const u64 totalBytes = exeSize + discSize;
		u64 copied = 0;
		if (progress) {
			progress(0, totalBytes);
		}
		while (inExe) {
			inExe.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
			const std::streamsize got = inExe.gcount();
			if (got > 0) {
				out.write(buffer.data(), got);
				copied += static_cast<u64>(got);
				if (progress) {
					progress(copied, totalBytes);
				}
			}
		}
		while (inDisc) {
			inDisc.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
			const std::streamsize got = inDisc.gcount();
			if (got > 0) {
				out.write(buffer.data(), got);
				copied += static_cast<u64>(got);
				if (progress) {
					progress(copied, totalBytes);
				}
			}
		}
		if (inExe.bad() || inDisc.bad() || !out) {
			out.close();
			std::filesystem::remove(toWide(temp), ec);
			error = "failed while copying the game executable or disc image";
			return false;
		}

		writeFooter(out, discSize, sha256, kMagicLegacy);
		out.flush();
		const bool writeOk = static_cast<bool>(out);
		out.close();
		if (!writeOk) {
			std::filesystem::remove(toWide(temp), ec);
			error = "failed while writing the embedded disc";
			return false;
		}
		if (!MoveFileExW(toWide(temp).c_str(), toWide(destination).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
			std::filesystem::remove(toWide(temp), ec);
			error = "cannot finalize the release executable (is the game running?)";
			return false;
		}
		return true;
	}

	bool appendEmbeddedPsxDiscTracks(const std::string &sourceExe, const std::string &destination, const std::vector<PsxEmbeddedTrackSource> &tracks, const std::string &sha256, std::string &error, PsxProgressCallback progress) {
		if (tracks.empty()) {
			error = "no tracks to embed";
			return false;
		}
		std::error_code ec;
		std::vector<u64> trackSizes;
		trackSizes.reserve(tracks.size());
		u64 totalTrackBytes = 0;
		for (const auto &track : tracks) {
			const auto p = std::filesystem::path(toWide(track.filePath));
			const u64 size = std::filesystem::exists(p, ec) ? static_cast<u64>(std::filesystem::file_size(p, ec)) : 0;
			if (size == 0 || ec) {
				error = "track image missing or empty: " + track.filePath;
				return false;
			}
			trackSizes.push_back(size);
			totalTrackBytes += size;
		}
		const u64 manifestSize = 24u + static_cast<u64>(tracks.size()) * 40u;
		const u64 payloadSize = manifestSize + totalTrackBytes;
		if (payloadSize > kPsxEmbeddedDiscLimit) {
			error = "disc archive is too large to embed";
			return false;
		}
		if (std::filesystem::exists(toWide(destination), ec) && std::filesystem::equivalent(toWide(sourceExe), toWide(destination), ec)) {
			error = "source and destination executables are the same file";
			return false;
		}
		std::ifstream inExe(toWide(sourceExe), std::ios::binary);
		if (!inExe) {
			error = "cannot open game executable";
			return false;
		}
		const u64 exeSize = static_cast<u64>(inExe.seekg(0, std::ios::end).tellg());
		inExe.seekg(0, std::ios::beg);

		std::vector<u8> manifest;
		manifest.reserve(static_cast<size_t>(manifestSize));
		for (char ch : kTrackPayloadMagic) {
			manifest.push_back(static_cast<u8>(ch));
		}
		writeU32(manifest, kTrackPayloadVersion);
		writeU32(manifest, static_cast<u32>(tracks.size()));
		writeU64(manifest, totalTrackBytes);
		u64 dataOffset = manifestSize;
		for (size_t i = 0; i < tracks.size(); ++i) {
			const auto &track = tracks[i];
			writeU32(manifest, track.number);
			writeU32(manifest, track.audio ? 1u : 0u);
			writeU32(manifest, track.sectorSize);
			writeU32(manifest, track.index01Frames);
			writeU32(manifest, track.pregapFrames);
			writeU32(manifest, track.frameCount);
			writeU64(manifest, dataOffset);
			writeU64(manifest, trackSizes[i]);
			dataOffset += trackSizes[i];
		}

		const std::string temp = destination + ".tmp";
		std::filesystem::remove(toWide(temp), ec);
		std::ofstream out(toWide(temp), std::ios::binary | std::ios::trunc);
		if (!out) {
			error = "cannot create release executable";
			return false;
		}
		const u64 totalBytes = exeSize + payloadSize;
		u64 copied = 0;
		if (progress) {
			progress(0, totalBytes);
		}
		std::vector<char> buffer(1 << 20);
		while (inExe) {
			inExe.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
			const std::streamsize got = inExe.gcount();
			if (got > 0) {
				out.write(buffer.data(), got);
				copied += static_cast<u64>(got);
				if (progress) {
					progress(copied, totalBytes);
				}
			}
		}
		if (inExe.bad()) {
			out.close();
			std::filesystem::remove(toWide(temp), ec);
			error = "failed while copying the game executable";
			return false;
		}
		out.write(reinterpret_cast<const char*>(manifest.data()), static_cast<std::streamsize>(manifest.size()));
		copied += manifest.size();
		if (progress) {
			progress(copied, totalBytes);
		}
		for (size_t i = 0; i < tracks.size(); ++i) {
			if (!copyFileToStream(tracks[i].filePath, out, buffer, copied, totalBytes, progress, error)) {
				out.close();
				std::filesystem::remove(toWide(temp), ec);
				return false;
			}
		}
		if (!out) {
			out.close();
			std::filesystem::remove(toWide(temp), ec);
			error = "failed while writing the embedded tracks";
			return false;
		}
		writeFooter(out, payloadSize, sha256, kMagicMulti);
		out.flush();
		const bool writeOk = static_cast<bool>(out);
		out.close();
		if (!writeOk) {
			std::filesystem::remove(toWide(temp), ec);
			error = "failed while writing the embedded disc";
			return false;
		}
		if (!MoveFileExW(toWide(temp).c_str(), toWide(destination).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
			std::filesystem::remove(toWide(temp), ec);
			error = "cannot finalize the release executable (is the game running?)";
			return false;
		}
		return true;
	}

	PsxEmbeddedDisc readEmbeddedPsxDisc(const std::string &exePath) {
		PsxEmbeddedDisc result;
		std::ifstream in(toWide(exePath), std::ios::binary);
		if (!in) {
			return result;
		}
		in.seekg(0, std::ios::end);
		const std::streamoff fileSize = in.tellg();
		const TrailerInfo t = readTrailer(in, fileSize);
		if (!t.valid) {
			return result;
		}
		in.seekg(t.dataOffset);
		result.data.resize(static_cast<size_t>(t.size));
		in.read(reinterpret_cast<char*>(result.data.data()), static_cast<std::streamsize>(t.size));
		if (!in) {
			result.data.clear();
			return result;
		}
		result.sha256 = t.sha;
		result.multiTrack = t.multiTrack;
		result.discSize = t.size;
		if (t.multiTrack) {
			if (result.data.size() < 24 || std::memcmp(result.data.data(), kTrackPayloadMagic, 8) != 0) {
				result.data.clear();
				return result;
			}
			const u8* header = result.data.data();
			const u32 version = readU32(header + 8);
			const u32 trackCount = readU32(header + 12);
			const u64 declaredDiscSize = readU64(header + 16);
			if (version != kTrackPayloadVersion || trackCount == 0 || trackCount > 99) {
				result.data.clear();
				return result;
			}
			const u64 manifestSize = 24u + static_cast<u64>(trackCount) * 40u;
			if (manifestSize > result.data.size()) {
				result.data.clear();
				return result;
			}
			result.tracks.reserve(trackCount);
			u64 sumSizes = 0;
			for (u32 i = 0; i < trackCount; ++i) {
				const u8* e = result.data.data() + 24 + static_cast<size_t>(i) * 40;
				PsxEmbeddedTrack track;
				track.number = readU32(e + 0);
				track.audio = readU32(e + 4) != 0;
				track.sectorSize = readU32(e + 8);
				track.index01Frames = readU32(e + 12);
				track.pregapFrames = readU32(e + 16);
				track.frameCount = readU32(e + 20);
				track.dataOffset = readU64(e + 24);
				track.dataSize = readU64(e + 32);
				if (track.sectorSize == 0 || track.dataOffset < manifestSize || track.dataSize == 0 || track.dataOffset > result.data.size() || track.dataSize > result.data.size() - track.dataOffset) {
					result.tracks.clear();
					result.data.clear();
					return result;
				}
				sumSizes += track.dataSize;
				result.tracks.push_back(track);
			}
			result.discSize = declaredDiscSize != 0 ? declaredDiscSize : sumSizes;
		}
		result.present = true;
		return result;
	}

	std::string readEmbeddedPsxDiscHash(const std::string &exePath) {
		std::ifstream in(toWide(exePath), std::ios::binary);
		if (!in) {
			return {};
		}
		in.seekg(0, std::ios::end);
		const TrailerInfo t = readTrailer(in, in.tellg());
		return t.valid ? t.sha : std::string {};
	}

} // namespace RetroRecomp::psx
