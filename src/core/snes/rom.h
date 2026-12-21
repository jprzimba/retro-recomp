#pragma once
// SNES ROM container: .sfc images and .smc dumps with the 512-byte copier
// header removed, plus internal-header parsing (LoROM/HiROM/ExHiROM). This is
// the SNES platform's ROM layer; it is deliberately separate from the Mega
// Drive `common/rom.h` so the two platforms can evolve independently.
//
// Nothing here executes 65C816 code yet: the container only validates the
// image and exposes the header facts the future decoder/analysis needs.
// See docs/SNES.md and docs/SNES_ARCHITECTURE.md.
#include "common/types.h"
#include <string>
#include <vector>

namespace RetroRecomp::snes {

	// 32 KiB is the smallest image that still carries a LoROM header at $007FC0.
	inline constexpr u32 kMinSnesImageSize = 0x8000;
	inline constexpr u32 kMaxSnesImageSize = 64u * 1024u * 1024u;

	enum class SnesMapMode {
		LoRom,
		HiRom,
		ExHiRom,
		Unknown,
	};

	const char* snesMapModeName(SnesMapMode mode);
	const char* snesRegionName(u8 region);
	// True for the PAL/SECAM 50 Hz region codes in the cartridge header (Europe,
	// Scandinavia, France/SECAM, Holland, Spain, Germany, Italy, China, Indonesia,
	// Australia). The PPU STAT78 bit 4 exposes this to games such as Super
	// Metroid (E), which locks out an NTSC console.
	[[nodiscard]] bool snesRegionIsPal(u8 region);

	struct SnesRomInfo {
		std::string title; // 21-byte field, trailing spaces trimmed
		SnesMapMode mapMode = SnesMapMode::Unknown;
		bool fastRom = false;
		// Cartridge type $43/$45 with map-mode byte $32 is an S-DD1 game
		// (Street Fighter Alpha 2, Star Ocean). The container maps it as LoROM
		// with the S-DD1 MMC/decompressor enabled in SnesBus.
		bool sdd1 = false;
		u8 cartType = 0;
		u8 romSizeCode = 0;
		u32 romSize = 0; // declared size, 1 << (romSizeCode + 10)
		u8 sramSizeCode = 0;
		u32 sramSize = 0; // 0 when the code is 0, else 1 << (sramSizeCode + 10)
		u8 region = 0;
		std::string regionName;
		bool pal = false; // PAL/SECAM 50 Hz region (see snesRegionIsPal)
		u8 developer = 0;
		u8 version = 0;
		u16 checksum = 0; // stored, little-endian
		u16 checksumComplement = 0; // stored, little-endian
		u16 checksumComputed = 0; // byte sum over the declared power-of-two size
		bool checksumPairValid = false;
		bool checksumMatches = false;
		u32 headerOffset = 0; // 0x7FC0 LoROM / 0xFFC0 HiROM / 0x40FFC0 ExHiROM
		u16 nativeResetVector = 0;
		u16 emulationResetVector = 0;
		bool valid = false;
		std::string validationMessage;
	};

	struct SnesRom {
		std::string path;
		std::string fileName;
		std::vector<u8> data; // raw image with any 512-byte copier header removed
		std::string sha256; // SHA-256 of the raw image (post-strip)
		bool hadCopierHeader = false;
		SnesRomInfo info;

		// Loads, strips a copier header if present, hashes and parses the header.
		bool load(const std::string &path);
		bool loadFromMemory(std::vector<u8> bytes, const std::string &sourceName);
		u32 read8(u32 addr) const {
			return addr < data.size() ? data[addr] : 0xFF;
		}
		u32 size() const {
			return static_cast<u32>(data.size());
		}
	};

} // namespace RetroRecomp::snes
