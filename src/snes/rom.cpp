#include "snes/rom.h"
#include "common/paths.h"
#include "common/sha256.h"
#include <cstdio>
#include <cstring>
#include <fstream>

namespace RetroRecomp::snes {
	namespace {

		u16 readLE16(const std::vector<u8> &d, u32 off) {
			if (off + 1 >= d.size()) {
				return 0;
			}
			return static_cast<u16>(d[off] | (d[off + 1] << 8));
		}

		// Copies the 21-byte title field and trims trailing spaces (the field is not
		// NUL-terminated and may contain Shift-JIS bytes we keep verbatim).
		std::string readTitle(const std::vector<u8> &d, u32 off) {
			std::string title;
			for (u32 i = 0; i < 21 && off + i < d.size(); ++i) {
				const char c = static_cast<char>(d[off + i]);
				if (c == '\0') {
					break;
				}
				title.push_back(c);
			}
			while (!title.empty() && (title.back() == ' ' || title.back() == '\0')) {
				title.pop_back();
			}
			return title;
		}

		// Byte sum over the ROM as if it were the power-of-two size declared in the
		// header: smaller images are mirrored, larger images contribute only the
		// declared prefix (SNES header spec; see docs/SNES.md).
		u16 computeSnesChecksum(const std::vector<u8> &d, u32 declaredSize) {
			u64 sum = 0;
			if (declaredSize == 0 || d.empty()) {
				return 0;
			}
			const u64 n = declaredSize;
			for (u64 i = 0; i < n; ++i) {
				sum += d[static_cast<size_t>(i % d.size())];
			}
			return static_cast<u16>(sum & 0xFFFFu);
		}

	} // namespace

	const char* snesMapModeName(SnesMapMode mode) {
		switch (mode) {
			case SnesMapMode::LoRom:
				return "LoROM";
			case SnesMapMode::HiRom:
				return "HiROM";
			case SnesMapMode::ExLoRom:
				return "ExLoROM";
			case SnesMapMode::ExHiRom:
				return "ExHiROM";
			case SnesMapMode::Unknown:
				return "Unknown";
		}
		return "Unknown";
	}

	const char* snesRegionName(u8 region) {
		switch (region) {
			case 0x00:
				return "Japan";
			case 0x01:
				return "USA";
			case 0x02:
				return "Europe";
			case 0x03:
				return "Sweden";
			case 0x04:
				return "Finland";
			case 0x05:
				return "Denmark";
			case 0x06:
				return "France";
			case 0x07:
				return "Holland";
			case 0x08:
				return "Spain";
			case 0x09:
				return "Germany";
			case 0x0A:
				return "Italy";
			case 0x0B:
				return "China";
			case 0x0C:
				return "Korea";
			case 0x0D:
				return "Common";
			case 0x0E:
				return "Canada";
			case 0x0F:
				return "Brazil";
			case 0x10:
				return "Australia";
			default:
				return "Unknown";
		}
	}

	bool snesRegionIsPal(u8 region) {
		switch (region) {
			case 0x02:
			case 0x03:
			case 0x04:
			case 0x05:
			case 0x06:
			case 0x07:
			case 0x08:
			case 0x09:
			case 0x0A:
			case 0x0B:
			case 0x0C:
			case 0x11:
				return true;
			default:
				return false;
		}
	}

	bool SnesRom::load(const std::string &p) {
		path = p;
		fileName = p;
		const size_t slash = fileName.find_last_of("\\/");
		if (slash != std::string::npos) {
			fileName = fileName.substr(slash + 1);
		}

		std::ifstream f(toWide(p), std::ios::binary | std::ios::ate);
		if (!f) {
			return false;
		}
		const std::streamoff size = f.tellg();
		if (size <= 0 || size > static_cast<std::streamoff>(kMaxSnesImageSize)) {
			return false;
		}
		f.seekg(0, std::ios::beg);
		std::vector<u8> bytes(static_cast<size_t>(size));
		if (!f.read(reinterpret_cast<char*>(bytes.data()), size)) {
			return false;
		}
		return loadFromMemory(std::move(bytes), path);
	}

	bool SnesRom::loadFromMemory(std::vector<u8> bytes, const std::string &sourceName) {
		path = sourceName;
		fileName = sourceName;
		const size_t slash = fileName.find_last_of("\\/");
		if (slash != std::string::npos) {
			fileName = fileName.substr(slash + 1);
		}

		data.clear();
		sha256.clear();
		hadCopierHeader = false;
		info = SnesRomInfo {};

		if (bytes.size() < kMinSnesImageSize) {
			info.validationMessage = "image is smaller than the 32 KiB needed for a LoROM header";
			return false;
		}

		// .smc dumps from copier devices carry a 512-byte header; size % 1024 == 512
		// is the standard detection. It is metadata, never executed, and must be
		// stripped before hashing/parsing so the hash matches the raw SFC image.
		if (bytes.size() % 1024 == 512) {
			bytes.erase(bytes.begin(), bytes.begin() + 512);
			hadCopierHeader = true;
		}
		if (bytes.size() < kMinSnesImageSize) {
			info.validationMessage = "image is smaller than the 32 KiB needed for a LoROM header";
			return false;
		}

		data = std::move(bytes);
		sha256 = sha256Hex(data.data(), data.size());

		// Locate the internal header. LoROM images keep it at $007FC0 and HiROM
		// images at $00FFC0; both are checked so a mis-mapped image is reported
		// instead of silently parsed from the wrong offset.
		struct Candidate {
			u32 offset;
			SnesMapMode mode;
			u8 mapByte;
		};
		std::vector<Candidate> candidates;
		// Map-mode byte layout: bit5 marks a valid SNES map-mode value (0x20..0x3F),
		// the low nibble selects Lo(0)/Hi(1)/ExLo(2)/ExHi(3) and bit4 marks the
		// FastROM variants (0x30..0x33). Requiring bit5 keeps a zeroed byte from
		// aliasing as LoROM.
		auto layoutNibble = [](u8 m) { return static_cast<u8>(m & 0x0F); };
		if (data.size() >= 0x8000 && (data[0x7FD5] & 0x20) != 0 && layoutNibble(data[0x7FD5]) == 0x0) {
			candidates.push_back({ 0x7FC0, SnesMapMode::LoRom, data[0x7FD5] });
		}
		// S-DD1 cartridges declare map-mode byte $32 with cartridge type $43 or
		// $45 (Snes9x keys on the pair $4332/$4532). The S-DD1 is LoROM-based;
		// banks $C0-$FF are remapped through its MMC, so keep it as LoROM and
		// flag the coprocessor for SnesBus.
		if (data.size() >= 0x8000 && data[0x7FD5] == 0x32 && (data[0x7FD6] == 0x43 || data[0x7FD6] == 0x45)) {
			candidates.push_back({ 0x7FC0, SnesMapMode::LoRom, data[0x7FD5] });
		}
		if (data.size() >= 0x10000 && (data[0xFFD5] & 0x20) != 0 && layoutNibble(data[0xFFD5]) == 0x1) {
			candidates.push_back({ 0xFFC0, SnesMapMode::HiRom, data[0xFFD5] });
		}

		if (candidates.empty()) {
			// Some original cartridges carry a corrupt map-mode byte (Contra III's
			// 22-character title overflows the 21-byte field and overwrites $7FD5
			// with 'S' = $53). Real hardware ignores this header byte, so when the
			// header location is structurally sound and its stored checksum matches
			// the image under that layout, infer the layout from the header offset
			// instead of rejecting the dump.
			struct Fallback {
				u32 offset;
				SnesMapMode mode;
			};
			const Fallback fallbacks[] = {
				{ 0x7FC0, SnesMapMode::LoRom },
				{ 0xFFC0, SnesMapMode::HiRom },
			};
			for (const Fallback &fb : fallbacks) {
				if (data.size() < fb.offset + 0x40) {
					continue;
				}
				const u16 stored = readLE16(data, fb.offset + 0x1E);
				const u16 complement = readLE16(data, fb.offset + 0x1C);
				if (static_cast<u16>(stored ^ complement) != 0xFFFF) {
					continue;
				}
				const u8 sizeCode = data[fb.offset + 0x17];
				if (sizeCode > 20) {
					continue;
				}
				const u32 declared = 1u << (sizeCode + 10);
				if (computeSnesChecksum(data, declared) != stored) {
					continue;
				}
				candidates.push_back({ fb.offset, fb.mode, data[fb.offset + 0x15] });
				info.validationMessage += "invalid map-mode byte; layout inferred from matching checksum; ";
				break;
			}
		}

		if (candidates.empty()) {
			// ExLoROM/ExHiROM keep the header past the 4 MiB window; recognise the
			// mode so the message names it, but the container does not support it
			// yet. The header lives at file offset $0040FFC0, so the image must
			// actually hold that offset before it is read (a 512 KiB image passes
			// a plain >= $50000 check and used to read out of bounds here).
			if (data.size() >= 0x410000 && (data[0x40FFD5] & 0x20) != 0 && (layoutNibble(data[0x40FFD5]) == 0x2 || layoutNibble(data[0x40FFD5]) == 0x3)) {
				info.mapMode = (layoutNibble(data[0x40FFD5]) == 0x2) ? SnesMapMode::ExLoRom : SnesMapMode::ExHiRom;
				info.headerOffset = 0x40FFC0;
				info.validationMessage = std::string("unsupported map mode ") + snesMapModeName(info.mapMode) + " (planned; only LoROM and HiROM containers are handled)";
				return false;
			}
			info.validationMessage = "no SNES internal header found at $007FC0 or $00FFC0";
			return false;
		}

		// Prefer the candidate whose checksum/complement pair is consistent when
		// both LoROM and HiROM locations plausibly decode (rare, but a header
		// field can alias).
		const Candidate* chosen = &candidates[0];
		for (const Candidate &c : candidates) {
			const u16 sum = readLE16(data, c.offset + 0x1E);
			const u16 comp = readLE16(data, c.offset + 0x1C);
			if ((sum ^ comp) == 0xFFFF) {
				chosen = &c;
				break;
			}
		}

		info.mapMode = chosen->mode;
		info.fastRom = (chosen->mapByte & 0x10) != 0;
		info.headerOffset = chosen->offset;
		const u32 h = chosen->offset;
		info.title = readTitle(data, h);
		info.cartType = data[h + 0x16];
		info.sdd1 = (chosen->offset == 0x7FC0 && data[0x7FD5] == 0x32 &&
		             (data[0x7FD6] == 0x43 || data[0x7FD6] == 0x45));
		info.romSizeCode = data[h + 0x17];
		info.sramSizeCode = data[h + 0x18];
		info.region = data[h + 0x19];
		info.regionName = snesRegionName(info.region);
		info.pal = snesRegionIsPal(info.region);
		info.developer = data[h + 0x1A];
		info.version = data[h + 0x1B];
		info.checksumComplement = readLE16(data, h + 0x1C);
		info.checksum = readLE16(data, h + 0x1E);
		info.nativeResetVector = readLE16(data, h + 0x30);
		info.emulationResetVector = readLE16(data, h + 0x3C);

		// Declared sizes: 1 << (code + 10). Code 0 for SRAM means "no SRAM".
		if (info.romSizeCode <= 20) {
			info.romSize = 1u << (info.romSizeCode + 10);
		}
		if (info.sramSizeCode == 0) {
			info.sramSize = 0;
		} else if (info.sramSizeCode <= 20) {
			info.sramSize = 1u << (info.sramSizeCode + 10);
		} else {
			info.validationMessage += "unusual SRAM size code; ";
		}

		info.checksumPairValid = ((info.checksum ^ info.checksumComplement) == 0xFFFF);
		if (info.romSize != 0 && info.romSize <= 64u * 1024u * 1024u) {
			info.checksumComputed = computeSnesChecksum(data, info.romSize);
			info.checksumMatches = (info.checksumComputed == info.checksum);
		}
		if (!info.checksumPairValid) {
			info.validationMessage += "checksum/complement pair does not sum to FFFF; ";
		}
		if (!info.checksumMatches) {
			char buf[160];
			std::snprintf(buf, sizeof buf, "computed checksum %04X does not match stored %04X; ", info.checksumComputed, info.checksum);
			info.validationMessage += buf;
		}

		// The reset vector lives at $00FFFC for both LoROM and HiROM headers and
		// must land inside the image. The 65C816 does not require an even PC:
		// Mortal Kombat 3 and Ultimate Mortal Kombat 3 both reset to the odd
		// address $83D7 (valid code). Only reject vectors outside the image.
		if (info.emulationResetVector >= data.size()) {
			info.validationMessage += "reset vector is outside ROM; ";
			info.valid = false;
			return false;
		}

		info.valid = true;
		return true;
	}
} // namespace RetroRecomp::snes
