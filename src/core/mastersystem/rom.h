#pragma once
// Sega Master System ROM container. Accepts raw .sms images (optionally with
// a 512-byte copier header) and validates the standard "TMR SEGA" footer when
// present. The ROM image is the platform's read-only cartridge: it is never
// modified. Mapper selection (Sega / Codemasters / plain) is decided by the
// bus from the image size and the header checksum.
#include "common/types.h"
#include <string>
#include <vector>

namespace RetroRecomp::mastersystem {

	struct SmsRomInfo {
		bool valid = false;
		std::string validationMessage;
		std::string fileName;
		std::string productCode; // 2-3 ASCII characters + version nibble
		std::string regionName; // "Japan", "Export", "Game Gear" ...
		std::string sizeName; // "256 KiB" ...
		std::string systemId; // "Sega Master System"
		bool hasHeader = false;
		bool pal = false;
		bool codemasters = false; // header checksum does not match the Sega sum
		bool hasBattery = false;
		u32 romSize = 0; // bytes after any copier header
		u32 declaredSize = 0; // from the header size nibble (0 when unknown)
		u8 regionCode = 0;
		u8 sizeCode = 0;
	};

	class SmsRom {
	public:
		bool load(const std::string &path);
		bool loadFromMemory(std::vector<u8> bytes, const std::string &sourceName);

		const std::vector<u8> &data() const {
			return data_;
		}
		const SmsRomInfo &info() const {
			return info_;
		}
		const std::string &sha256() const {
			return sha256_;
		}

		// Standard Sega header checksum: 16-bit sum of the 32 KiB window ending
		// at the header (bytes before the 16-byte footer). Returns the sum with
		// the 16-byte footer excluded, matching the header checksum field.
		static u16 segaChecksum(const std::vector<u8> &image, size_t headerOffset);

	private:
		std::vector<u8> data_;
		SmsRomInfo info_;
		std::string sha256_;
	};

} // namespace RetroRecomp::mastersystem
