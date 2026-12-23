#include "core/mastersystem/embedded_rom.h"

#include "common/paths.h"

#include <windows.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace RetroRecomp::mastersystem {
	namespace {
		constexpr char kMagic[8] = { 'S', 'M', 'S', 'R', 'O', 'M', '0', '1' };
		constexpr std::streamoff kTrailerSize = static_cast<std::streamoff>(sizeof(u64) + 64 + 8);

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
			if (std::memcmp(magic, kMagic, sizeof(magic)) != 0) {
				return t;
			}
			if (size == 0 || size > kSmsEmbeddedRomLimit || static_cast<std::streamoff>(size) > fileSize - kTrailerSize) {
				return t;
			}
			t.valid = true;
			t.size = size;
			t.sha.assign(sha, strnlen_s(sha, 64));
			t.dataOffset = fileSize - kTrailerSize - static_cast<std::streamoff>(size);
			return t;
		}
	} // namespace

	bool appendEmbeddedSmsRom(const std::string &sourceExe, const std::string &destination, const std::string &romPath, const std::string &sha256, std::string &error, SmsProgressCallback progress) {
		std::error_code ec;
		const auto path = std::filesystem::path(toWide(romPath));
		const u64 romSize = std::filesystem::exists(path, ec) ? static_cast<u64>(std::filesystem::file_size(path, ec)) : 0;
		if (romSize == 0 || ec) {
			error = "ROM image missing or empty";
			return false;
		}
		if (romSize > kSmsEmbeddedRomLimit) {
			error = "ROM image is too large to embed";
			return false;
		}
		if (std::filesystem::exists(toWide(destination), ec) && std::filesystem::equivalent(toWide(sourceExe), toWide(destination), ec)) {
			error = "source and destination executables are the same file";
			return false;
		}
		std::ifstream inRom(path, std::ios::binary);
		if (!inRom) {
			error = "cannot open ROM image";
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

		const u64 exeSize = static_cast<u64>(inExe.seekg(0, std::ios::end).tellg());
		inExe.seekg(0, std::ios::beg);
		const u64 totalBytes = exeSize + romSize;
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
		while (inRom) {
			inRom.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
			const std::streamsize got = inRom.gcount();
			if (got > 0) {
				out.write(buffer.data(), got);
				copied += static_cast<u64>(got);
				if (progress) {
					progress(copied, totalBytes);
				}
			}
		}
		if (inExe.bad() || inRom.bad() || !out) {
			out.close();
			std::filesystem::remove(toWide(temp), ec);
			error = "failed while copying the game executable or ROM image";
			return false;
		}

		const std::string sha = normalizedSha(sha256);
		out.write(reinterpret_cast<const char*>(&romSize), sizeof(romSize));
		out.write(sha.data(), static_cast<std::streamsize>(sha.size()));
		out.write(kMagic, sizeof(kMagic));
		out.flush();
		const bool writeOk = static_cast<bool>(out);
		out.close();
		if (!writeOk) {
			std::filesystem::remove(toWide(temp), ec);
			error = "failed while writing the embedded ROM";
			return false;
		}
		if (!MoveFileExW(toWide(temp).c_str(), toWide(destination).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
			std::filesystem::remove(toWide(temp), ec);
			error = "cannot finalize the release executable (is the game running?)";
			return false;
		}
		return true;
	}

	SmsEmbeddedRom readEmbeddedSmsRom(const std::string &exePath) {
		SmsEmbeddedRom result;
		std::ifstream in(toWide(exePath), std::ios::binary);
		if (!in) {
			return result;
		}
		in.seekg(0, std::ios::end);
		const TrailerInfo t = readTrailer(in, in.tellg());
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
		result.present = true;
		return result;
	}

	std::string readEmbeddedSmsRomHash(const std::string &exePath) {
		std::ifstream in(toWide(exePath), std::ios::binary);
		if (!in) {
			return {};
		}
		in.seekg(0, std::ios::end);
		const TrailerInfo t = readTrailer(in, in.tellg());
		return t.valid ? t.sha : std::string {};
	}

} // namespace RetroRecomp::mastersystem
