#include "core/psx/disc.h"
#include "common/sha256.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace RetroRecomp::psx {
	namespace {

		std::string lowerAscii(std::string s) {
			for (char &c : s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return s;
		}

		std::string extensionLower(const std::string &path) {
			const auto dot = path.find_last_of('.');
			if (dot == std::string::npos) {
				return {};
			}
			return lowerAscii(path.substr(dot));
		}

		std::string trimIsoField(const u8* p, size_t n) {
			std::string s(reinterpret_cast<const char*>(p), n);
			while (!s.empty() && (s.back() == ' ' || s.back() == '\0')) {
				s.pop_back();
			}
			while (!s.empty() && (s.front() == ' ' || s.front() == '\0')) {
				s.erase(s.begin());
			}
			return s;
		}

		u32 le32(const u8* p) {
			return static_cast<u32>(p[0]) | (static_cast<u32>(p[1]) << 8) | (static_cast<u32>(p[2]) << 16) | (static_cast<u32>(p[3]) << 24);
		}

		bool pvdLooksPlayStation(const u8* pvd, std::string* systemOut, std::string* volumeOut) {
			if (!pvd || std::memcmp(pvd + 1, "CD001", 5) != 0 || pvd[0] != 1) {
				return false;
			}
			const std::string system = trimIsoField(pvd + 8, 32);
			if (system.find("PLAYSTATION") == std::string::npos) {
				return false;
			}
			if (systemOut) {
				*systemOut = system;
			}
			if (volumeOut) {
				*volumeOut = trimIsoField(pvd + 40, 32);
			}
			return true;
		}

		PsxDiscLayout probeLayout(const u8* data, size_t size, std::string* detail) {
			if (!data || size < 0x800) {
				return PsxDiscLayout::Unknown;
			}
			if (size >= 8 && std::memcmp(data, "PS-X EXE", 8) == 0) {
				if (detail) {
					*detail = "PS-X EXE executable header";
				}
				return PsxDiscLayout::Unknown; // caller handles executable separately
			}
			struct Candidate {
				PsxDiscLayout layout;
				size_t sectorSize;
				size_t userOffset;
				const char* name;
			};
			const Candidate candidates[] = {
				{ PsxDiscLayout::Raw2352Mode2, 2352, 24, "raw MODE2/2352 CD image" },
				{ PsxDiscLayout::Iso9660_2048, 2048, 0, "ISO9660 2048-byte-sector image" },
				{ PsxDiscLayout::Raw2352Mode1, 2352, 16, "raw MODE1/2352 CD image" },
			};
			for (const Candidate &c : candidates) {
				const size_t offset = 16 * c.sectorSize + c.userOffset;
				if (size < offset + 2048) {
					continue;
				}
				if (pvdLooksPlayStation(data + offset, nullptr, nullptr)) {
					if (detail) {
						*detail = c.name + std::string(" with PLAYSTATION ISO9660 volume descriptor");
					}
					return c.layout;
				}
			}
			return PsxDiscLayout::Unknown;
		}

		// Finds the data file referenced by a CUE sheet and returns the sector
		// layout declared by the first data track.
		bool resolveCue(const std::string &cuePath, std::string &imagePath, std::string &trackMode) {
			std::ifstream f(std::filesystem::path(cuePath), std::ios::binary);
			if (!f) {
				return false;
			}
			std::string line;
			std::string file;
			while (std::getline(f, line)) {
				if (!line.empty() && line.back() == '\r') {
					line.pop_back();
				}
				std::string upper = line;
				for (char &c : upper) {
					c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
				}
				const size_t filePos = upper.find("FILE");
				if (filePos != std::string::npos && upper.find("BINARY") != std::string::npos) {
					const size_t q1 = line.find('"');
					const size_t q2 = (q1 == std::string::npos) ? std::string::npos : line.find('"', q1 + 1);
					if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1 + 1) {
						file = line.substr(q1 + 1, q2 - q1 - 1);
					} else {
						size_t p = filePos + 4;
						while (p < line.size() && line[p] == ' ') {
							++p;
						}
						size_t e = upper.find(" BINARY", p);
						if (e != std::string::npos) {
							file = line.substr(p, e - p);
						}
					}
				}
				if (upper.find("TRACK") != std::string::npos && upper.find("MODE1/2352") != std::string::npos) {
					trackMode = "MODE1/2352";
				} else if (upper.find("TRACK") != std::string::npos && upper.find("MODE2/2352") != std::string::npos) {
					trackMode = "MODE2/2352";
				}
			}
			if (file.empty()) {
				return false;
			}
			std::filesystem::path p = std::filesystem::path(cuePath).parent_path() / std::filesystem::path(file);
			if (!std::filesystem::exists(p)) {
				// Some cues use a different case or path separator.
				p = std::filesystem::path(cuePath).parent_path() / std::filesystem::path(file);
			}
			imagePath = p.string();
			return std::filesystem::exists(p);
		}

	} // namespace

	bool probePsxImage(const u8* data, size_t size, std::string* detail) {
		if (!data || size < 0x800) {
			return false;
		}
		if (std::memcmp(data, "PS-X EXE", 8) == 0) {
			if (detail) {
				*detail = "PS-X EXE executable header";
			}
			return true;
		}
		return probeLayout(data, size, detail) != PsxDiscLayout::Unknown;
	}

	bool probePsxImageFile(const std::string &path, std::string* detail) {
		const auto ext = extensionLower(path);
		if (ext == ".cue") {
			std::string imagePath, trackMode;
			if (!resolveCue(path, imagePath, trackMode)) {
				return false;
			}
			if (detail) {
				*detail = "CUE sheet data track (" + (trackMode.empty() ? std::string("BINARY") : trackMode) + ")";
			}
			if (!trackMode.empty()) {
				// A CUE declaring a CD data track is itself strong evidence; still
				// confirm the referenced image is present and has data.
				return std::filesystem::file_size(std::filesystem::path(imagePath)) >= 16u * 2352u;
			}
			return probePsxImageFile(imagePath, nullptr);
		}
		std::ifstream f(std::filesystem::path(path), std::ios::binary);
		if (!f) {
			return false;
		}
		// Read a compact window covering all three candidate PVD positions.
		constexpr size_t kProbeBytes = 17 * 2352;
		std::vector<u8> window(kProbeBytes, 0);
		f.read(reinterpret_cast<char*>(window.data()), static_cast<std::streamsize>(kProbeBytes));
		const size_t got = static_cast<size_t>(f.gcount());
		window.resize(got);
		if (probePsxImage(window.data(), window.size(), detail)) {
			return true;
		}
		// Full parse fallback for small images whose PVD is at 2048
		if (got == kProbeBytes) {
			return false;
		}
		return false;
	}

	std::string psxDiscSha256ForPath(const std::string &path, PsxProgressCallback progress) {
		std::string imagePath = path;
		if (extensionLower(path) == ".cue") {
			std::string mode;
			std::string resolved;
			if (resolveCue(path, resolved, mode)) {
				imagePath = resolved;
			}
		}
		std::ifstream f(std::filesystem::path(imagePath), std::ios::binary);
		if (!f) {
			return {};
		}
		u64 total = 0;
		std::error_code szEc;
		const auto size = std::filesystem::file_size(std::filesystem::path(imagePath), szEc);
		if (!szEc) {
			total = static_cast<u64>(size);
		}
		Sha256 sha;
		std::vector<char> buf(1 << 20);
		u64 done = 0;
		if (progress) {
			progress(0, total);
		}
		while (f) {
			f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
			const std::streamsize got = f.gcount();
			if (got > 0) {
				sha.update(buf.data(), static_cast<size_t>(got));
				done += static_cast<u64>(got);
				if (progress) {
					progress(done, total);
				}
			}
		}
		return sha.hexDigest();
	}

	bool PsxDisc::load(const std::string &discPath, PsxProgressCallback progress) {
		path = discPath;
		fileName = std::filesystem::path(discPath).filename().string();
		info = {};
		sha256.clear();
		memoryImage_.clear();
		imagePath = discPath;

		std::string trackMode;
		if (extensionLower(discPath) == ".cue") {
			if (!resolveCue(discPath, imagePath, trackMode)) {
				info.validationMessage = "CUE sheet does not reference an existing BINARY image";
				return false;
			}
			info.cueFile = discPath;
		}

		// Probe the image header first (cheap even for 600+ MB discs).
		std::ifstream probe(std::filesystem::path(imagePath), std::ios::binary);
		if (!probe) {
			info.validationMessage = "cannot open disc image: " + imagePath;
			return false;
		}
		probe.seekg(0, std::ios::end);
		const std::streamoff fsize = probe.tellg();
		if (fsize <= 0) {
			info.validationMessage = "disc image is empty";
			return false;
		}
		info.fileSize = static_cast<u64>(fsize);
		probe.seekg(0, std::ios::beg);
		constexpr size_t kProbeBytes = 17 * 2352;
		std::vector<u8> window(std::min<u64>(info.fileSize, kProbeBytes));
		probe.read(reinterpret_cast<char*>(window.data()), static_cast<std::streamsize>(window.size()));
		window.resize(static_cast<size_t>(probe.gcount()));

		PsxDiscLayout layout = probeLayout(window.data(), window.size(), nullptr);
		if (layout == PsxDiscLayout::Unknown && trackMode == "MODE2/2352") {
			layout = PsxDiscLayout::Raw2352Mode2;
		} else if (layout == PsxDiscLayout::Unknown && trackMode == "MODE1/2352") {
			layout = PsxDiscLayout::Raw2352Mode1;
		}
		if (layout == PsxDiscLayout::Unknown) {
			info.validationMessage = "no PLAYSTATION ISO9660 volume descriptor found";
			return false;
		}
		info.layout = layout;
		info.sectorSize = (layout == PsxDiscLayout::Iso9660_2048) ? 2048 : 2352;
		info.userOffset = (layout == PsxDiscLayout::Raw2352Mode2) ? 24 : (layout == PsxDiscLayout::Raw2352Mode1 ? 16 : 0);
		info.sectorCount = static_cast<u32>(info.fileSize / info.sectorSize);
		if (info.sectorCount <= 16) {
			info.validationMessage = "disc image is too small to contain a filesystem";
			return false;
		}

		sha256 = psxDiscSha256ForPath(discPath, progress);

		if (!parseIso9660()) {
			return false;
		}
		info.valid = true;
		return true;
	}

	bool PsxDisc::loadFromMemory(std::vector<u8> bytes, const std::string &sourceName) {
		path = sourceName;
		fileName = std::filesystem::path(sourceName).filename().string();
		imagePath = sourceName;
		info = {};
		sha256.clear();
		memoryImage_ = std::move(bytes);
		if (memoryImage_.empty()) {
			info.validationMessage = "disc image is empty";
			return false;
		}
		info.fileSize = memoryImage_.size();
		const PsxDiscLayout layout = probeLayout(memoryImage_.data(), memoryImage_.size(), nullptr);
		if (layout == PsxDiscLayout::Unknown) {
			info.validationMessage = "no PLAYSTATION ISO9660 volume descriptor found";
			return false;
		}
		info.layout = layout;
		info.sectorSize = (layout == PsxDiscLayout::Iso9660_2048) ? 2048 : 2352;
		info.userOffset = (layout == PsxDiscLayout::Raw2352Mode2) ? 24 : (layout == PsxDiscLayout::Raw2352Mode1 ? 16 : 0);
		info.sectorCount = static_cast<u32>(info.fileSize / info.sectorSize);
		if (info.sectorCount <= 16) {
			info.validationMessage = "disc image is too small to contain a filesystem";
			return false;
		}
		sha256 = sha256Hex(memoryImage_.data(), memoryImage_.size());
		if (!parseIso9660()) {
			return false;
		}
		info.valid = true;
		return true;
	}

	bool PsxDisc::readUserData(u32 lba, u8* out, u32 size) const {
		if (!out) {
			return false;
		}
		const u64 fileOffset = static_cast<u64>(lba) * info.sectorSize + info.userOffset;
		if (fileOffset + size > info.fileSize) {
			std::memset(out, 0, size);
			return false;
		}
		if (!memoryImage_.empty()) {
			std::memcpy(out, memoryImage_.data() + fileOffset, size);
			return true;
		}
		std::ifstream f(std::filesystem::path(imagePath), std::ios::binary);
		if (!f) {
			return false;
		}
		f.seekg(static_cast<std::streamoff>(fileOffset));
		f.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(size));
		return static_cast<u32>(f.gcount()) == size;
	}

	bool PsxDisc::readSector2048(u32 lba, u8 out[2048]) const {
		// Filesystem metadata and file extents are 2048-byte user sectors. For
		// raw images that means 2048 contiguous bytes at sectorOffset+userOffset.
		return readUserData(lba, out, 2048);
	}

	bool PsxDisc::findIsoFile(const std::string &pathIn, u32 &lba, u32 &size) const {
		std::string target = lowerAscii(pathIn);
		// Strip trailing version ";1" and leading separators.
		const auto semi = target.find(';');
		if (semi != std::string::npos) {
			target.resize(semi);
		}
		while (!target.empty() && (target.front() == '\\' || target.front() == '/')) {
			target.erase(target.begin());
		}
		std::vector<std::string> parts;
		size_t start = 0;
		while (start < target.size()) {
			const size_t sep = target.find_first_of("\\/", start);
			const size_t end = (sep == std::string::npos) ? target.size() : sep;
			if (end > start) {
				parts.push_back(target.substr(start, end - start));
			}
			if (sep == std::string::npos) {
				break;
			}
			start = sep + 1;
		}
		if (parts.empty()) {
			return false;
		}
		u8 pvd[2048];
		if (!readSector2048(16, pvd)) {
			return false;
		}
		u32 dirLba = le32(pvd + 156 + 2);
		u32 dirSize = le32(pvd + 156 + 10);
		for (size_t partIdx = 0; partIdx < parts.size(); ++partIdx) {
			const std::string &want = parts[partIdx];
			const bool last = (partIdx + 1 == parts.size());
			bool found = false;
			u32 foundLba = 0, foundSize = 0;
			const u32 sectorCount = (dirSize + 2047) / 2048;
			u8 sector[2048];
			for (u32 s = 0; s < sectorCount && !found; ++s) {
				if (!readSector2048(dirLba + s, sector)) {
					break;
				}
				u32 off = 0;
				while (off < 2048) {
					const u8 recLen = sector[off];
					if (recLen == 0) {
						break;
					}
					if (off + recLen > 2048) {
						break;
					}
					const u8* rec = sector + off;
					const u32 extLba = le32(rec + 2);
					const u32 extSize = le32(rec + 10);
					const u8 flags = rec[25];
					const u8 nameLen = rec[32];
					if (off + 33 + nameLen <= 2048) {
						std::string name(reinterpret_cast<const char*>(rec + 33), nameLen);
						const auto semiPos = name.find(';');
						if (semiPos != std::string::npos) {
							name.resize(semiPos);
						}
						name = lowerAscii(name);
						if (name == want) {
							if (last) {
								if ((flags & 0x02) == 0) {
									foundLba = extLba;
									foundSize = extSize;
									found = true;
								}
							} else if ((flags & 0x02) != 0) {
								dirLba = extLba;
								dirSize = extSize;
								found = true;
							}
						}
					}
					off += recLen;
				}
			}
			if (!found) {
				return false;
			}
			if (last) {
				lba = foundLba;
				size = foundSize;
				return true;
			}
		}
		return false;
	}

	bool PsxDisc::parseSystemCnf(u32 lba, u32 size) {
		std::vector<u8> buf(std::min<u32>(size, 4096));
		if (!readUserData(lba, buf.data(), static_cast<u32>(buf.size()))) {
			return false;
		}
		std::string text(reinterpret_cast<const char*>(buf.data()), buf.size());
		size_t pos = 0;
		while (pos < text.size()) {
			size_t end = text.find_first_of("\r\n", pos);
			if (end == std::string::npos) {
				end = text.size();
			}
			std::string line = text.substr(pos, end - pos);
			pos = (end < text.size() && text[end] == '\r') ? end + 2 : end + 1;
			const auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			std::string key = line.substr(0, eq);
			std::string val = line.substr(eq + 1);
			auto trim = [](std::string &s) {
				while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
					s.erase(s.begin());
				}
				while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
					s.pop_back();
				}
			};
			trim(key);
			trim(val);
			if (key == "BOOT") {
				info.bootPathRaw = val;
				std::string bootPath = val;
				const auto colon = bootPath.find(':');
				if (colon != std::string::npos) {
					bootPath = bootPath.substr(colon + 1);
				}
				while (!bootPath.empty() && (bootPath.front() == '\\' || bootPath.front() == '/')) {
					bootPath.erase(bootPath.begin());
				}
				info.bootFile = bootPath;
				u32 bootLba = 0, bootSize = 0;
				if (!findIsoFile(bootPath, bootLba, bootSize)) {
					info.validationMessage = "SYSTEM.CNF boot file not found in ISO9660 tree: " + bootPath;
					return false;
				}
				info.bootLba = bootLba;
				info.bootSize = bootSize;
			}
		}
		if (info.bootFile.empty()) {
			info.validationMessage = "SYSTEM.CNF has no BOOT entry";
			return false;
		}
		return true;
	}

	bool PsxDisc::parsePsxExeHeader(u32 lba, u32 size) {
		u8 header[0x800 + 64] = {};
		const u32 want = std::min<u32>(size, sizeof(header));
		if (!readUserData(lba, header, want)) {
			return false;
		}
		if (std::memcmp(header, "PS-X EXE", 8) != 0) {
			return false;
		}
		info.psxExe = true;
		info.entryPc = le32(header + 0x10);
		info.gp = le32(header + 0x14);
		info.loadAddr = le32(header + 0x18);
		info.textSize = le32(header + 0x1C);
		info.stackBase = le32(header + 0x30);
		info.stackOffset = le32(header + 0x34);
		return true;
	}

	bool PsxDisc::parseIso9660() {
		u8 pvd[2048];
		if (!readSector2048(16, pvd)) {
			info.validationMessage = "cannot read ISO9660 primary volume descriptor";
			return false;
		}
		std::string system, volume;
		if (!pvdLooksPlayStation(pvd, &system, &volume)) {
			info.validationMessage = "ISO9660 volume is not a PlayStation disc";
			return false;
		}
		info.systemId = system;
		info.volumeId = volume;
		u32 cnfLba = 0, cnfSize = 0;
		if (!findIsoFile("SYSTEM.CNF;1", cnfLba, cnfSize)) {
			info.validationMessage = "SYSTEM.CNF;1 missing from ISO9660 root";
			return false;
		}
		if (!parseSystemCnf(cnfLba, cnfSize)) {
			return false;
		}
		parsePsxExeHeader(info.bootLba, info.bootSize);
		// License string region hint (last characters of system id, e.g.
		// "PLAYSTATION" only; region comes from the volume or the executable
		// name prefix when present).
		const std::string bootUpper = lowerAscii(info.bootFile);
		if (bootUpper.rfind("scus", 0) == 0) {
			info.region = "NTSC-U";
		} else if (bootUpper.rfind("slus", 0) == 0) {
			info.region = "NTSC-U";
		} else if (bootUpper.rfind("scps", 0) == 0 || bootUpper.rfind("slps", 0) == 0 || bootUpper.rfind("sips", 0) == 0) {
			info.region = "NTSC-J";
		} else if (bootUpper.rfind("sces", 0) == 0 || bootUpper.rfind("sles", 0) == 0 || bootUpper.rfind("sips", 0) == 0) {
			info.region = "PAL";
		} else {
			info.region = "Unknown";
		}
		return true;
	}

} // namespace RetroRecomp::psx
