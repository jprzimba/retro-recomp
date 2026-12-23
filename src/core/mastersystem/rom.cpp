#include "core/mastersystem/rom.h"

#include "common/paths.h"
#include "common/sha256.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <string>

namespace RetroRecomp::mastersystem {
	namespace {
		constexpr std::array<u8, 8> kHeaderMagic = { 'T', 'M', 'R', ' ', 'S', 'E', 'G', 'A' };
		constexpr u32 kCopierHeaderSize = 512;

		const char* regionName(u8 region) {
			switch (region) {
				case 3:
					return "Sega Master System (Japan)";
				case 4:
					return "Sega Master System (Export)";
				case 5:
					return "Game Gear (Japan)";
				case 6:
					return "Game Gear (Export)";
				case 7:
					return "Game Gear (International)";
				default:
					return "Unknown region";
			}
		}

		const char* sizeName(u8 size) {
			switch (size) {
				case 0x0:
					return "256 KiB";
				case 0x1:
					return "512 KiB";
				case 0x2:
					return "1 MiB";
				case 0x3:
					return "2 MiB";
				case 0x4:
					return "4 MiB";
				case 0xA:
					return "8 KiB";
				case 0xB:
					return "16 KiB";
				case 0xC:
					return "32 KiB";
				case 0xD:
					return "48 KiB";
				case 0xE:
					return "64 KiB";
				case 0xF:
					return "128 KiB";
				default:
					return "Unknown size";
			}
		}

		u32 declaredSizeBytes(u8 size) {
			switch (size) {
				case 0x0:
					return 256u * 1024u;
				case 0x1:
					return 512u * 1024u;
				case 0x2:
					return 1024u * 1024u;
				case 0x3:
					return 2u * 1024u * 1024u;
				case 0x4:
					return 4u * 1024u * 1024u;
				case 0xA:
					return 8u * 1024u;
				case 0xB:
					return 16u * 1024u;
				case 0xC:
					return 32u * 1024u;
				case 0xD:
					return 48u * 1024u;
				case 0xE:
					return 64u * 1024u;
				case 0xF:
					return 128u * 1024u;
				default:
					return 0;
			}
		}
	} // namespace

	u16 SmsRom::segaChecksum(const std::vector<u8> &image, size_t headerOffset) {
		// The BIOS checksums the lower region up to the 16-byte footer and,
		// for images larger than the header window, the upper region after it
		// (sum of every ROM byte except the footer itself). This is what
		// distinguishes a standard Sega-mapper cartridge from a Codemasters
		// one, whose checksum does not validate.
		u32 sum = 0;
		for (size_t i = 0; i < headerOffset && i < image.size(); ++i) {
			sum += image[i];
		}
		for (size_t i = headerOffset + 16; i < image.size(); ++i) {
			sum += image[i];
		}
		return static_cast<u16>(sum & 0xFFFFu);
	}

	bool SmsRom::load(const std::string &path) {
		std::ifstream in(toWide(path), std::ios::binary | std::ios::ate);
		if (!in) {
			info_ = {};
			info_.validationMessage = "cannot open ROM: " + path;
			return false;
		}
		const auto size = in.tellg();
		if (size <= 0) {
			info_ = {};
			info_.validationMessage = "ROM image is empty";
			return false;
		}
		std::vector<u8> bytes(static_cast<size_t>(size));
		in.seekg(0);
		in.read(reinterpret_cast<char*>(bytes.data()), size);
		if (!in) {
			info_ = {};
			info_.validationMessage = "failed to read ROM: " + path;
			return false;
		}
		return loadFromMemory(std::move(bytes), path);
	}

	bool SmsRom::loadFromMemory(std::vector<u8> bytes, const std::string &sourceName) {
		data_.clear();
		info_ = {};
		sha256_.clear();
		info_.fileName = sourceName;
		info_.systemId = "Sega Master System";

		// Copier dumps may carry a 512-byte header; it is stripped from the
		// runtime image but never written back to the user's file.
		if (bytes.size() % 1024 == 512 && bytes.size() > kCopierHeaderSize) {
			bytes.erase(bytes.begin(), bytes.begin() + kCopierHeaderSize);
		}
		if (bytes.empty()) {
			info_.validationMessage = "ROM image is empty";
			return false;
		}
		data_ = std::move(bytes);
		info_.romSize = static_cast<u32>(data_.size());
		sha256_ = sha256Hex(data_.data(), data_.size());

		// Locate the "TMR SEGA" footer. Standard dumps place it at 7FF0/3FF0/
		// 1FF0 or at the end of the image; some images carry it elsewhere in
		// the first 32 KiB, so that window is checked as a fallback.
		size_t headerOffset = SIZE_MAX;
		const size_t candidates[] = { 0x7FF0, 0x3FF0, 0x1FF0, data_.size() >= 16 ? data_.size() - 16 : SIZE_MAX };
		for (size_t candidate : candidates) {
			if (candidate != SIZE_MAX && candidate + 16 <= data_.size() && std::memcmp(data_.data() + candidate, kHeaderMagic.data(), kHeaderMagic.size()) == 0) {
				headerOffset = candidate;
				break;
			}
		}
		if (headerOffset == SIZE_MAX) {
			for (size_t offset = 0; offset + 16 <= std::min<size_t>(data_.size(), 0x8000); offset += 0x10) {
				if (std::memcmp(data_.data() + offset, kHeaderMagic.data(), kHeaderMagic.size()) == 0) {
					headerOffset = offset;
					break;
				}
			}
		}

		if (headerOffset != SIZE_MAX) {
			info_.hasHeader = true;
			const u8* header = data_.data() + headerOffset;
			const u8 regionSize = header[15];
			info_.regionCode = static_cast<u8>((regionSize >> 4) & 0x0F);
			info_.sizeCode = static_cast<u8>(regionSize & 0x0F);
			info_.regionName = regionName(info_.regionCode);
			info_.sizeName = sizeName(info_.sizeCode);
			info_.declaredSize = declaredSizeBytes(info_.sizeCode);
			info_.pal = info_.regionCode == 3; // Japanese SMS is NTSC; export PAL handled by host
			const u16 stored = static_cast<u16>(header[0x0A] | (header[0x0B] << 8));
			const u16 computed = segaChecksum(data_, headerOffset);
			info_.codemasters = stored != computed;
			// Header byte 0xB0 area markers are absent on SMS; battery-backed
			// cartridge RAM is advertised by mapper control use, not the header.
		} else {
			info_.regionName = "Unknown region";
			info_.sizeName = std::to_string(data_.size() / 1024) + " KiB";
		}

		info_.valid = true;
		info_.validationMessage = "Sega Master System ROM (" + info_.sizeName + ")";
		return true;
	}

} // namespace RetroRecomp::mastersystem
