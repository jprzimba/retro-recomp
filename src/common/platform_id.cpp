#include "common/platform_id.h"
#include <cstring>

namespace RetroRecomp {
	namespace {

		std::string lowerExtension(const std::string &fileName) {
			const size_t slash = fileName.find_last_of("\\/");
			const size_t start = (slash == std::string::npos) ? 0 : slash + 1;
			const size_t dot = fileName.find_last_of('.');
			if (dot == std::string::npos || dot < start) {
				return {};
			}
			std::string ext = fileName.substr(dot);
			for (char &c : ext) {
				if (c >= 'A' && c <= 'Z') {
					c = static_cast<char>(c - 'A' + 'a');
				}
			}
			return ext;
		}

		// LoROM/HiROM/ExHiROM header probe. Returns true and (optionally) fills
		// detail when the image carries a plausible SNES internal header. A
		// 512-byte copier header shifts every offset, so it is skipped virtually
		// (never mutating the data).
		bool snesHeaderProbe(const std::vector<u8> &data, std::string* detail) {
			const size_t base = (data.size() % 1024 == 512) ? 512 : 0;
			if (data.size() < base + 0x8000) {
				return false;
			}
			const size_t usable = data.size() - base;

			auto le16 = [&](size_t off) -> u16 {
				return static_cast<u16>(data[base + off] | (data[base + off + 1] << 8));
			};

			struct Candidate {
				size_t offset; // header offset within the header-stripped image
				u8 layoutNibble;
				const char* name;
				const char* offsetText;
				bool exHiRom;
			};
			const Candidate candidates[] = {
				{ 0x7FC0, 0x0, "LoROM", "007FC0", false },
				{ 0xFFC0, 0x1, "HiROM", "00FFC0", false },
				{ 0x40FFC0, 0x5, "ExHiROM", "40FFC0", true },
			};

			auto checksumMatches = [&](const Candidate &c) -> bool {
				const u8 code = data[base + c.offset + 0x17];
				if (code > 20) {
					return false;
				}
				const u64 declared = u64 { 1 } << (code + 10);
				u64 sum = 0;
				if (c.exHiRom) {
					if (usable <= 0x400000) {
						return false;
					}
					const u64 slowSize = usable - 0x400000;
					for (u64 i = 0; i < declared; ++i) {
						const size_t index = i < 0x400000
							? base + static_cast<size_t>(i)
							: base + 0x400000 + static_cast<size_t>((i - 0x400000) % slowSize);
						sum += data[index];
					}
				} else {
					for (u64 i = 0; i < declared; ++i) {
						sum += data[base + static_cast<size_t>(i % usable)];
					}
				}
				return static_cast<u16>(sum & 0xFFFFu) == le16(c.offset + 0x1E);
			};

			for (const Candidate &c : candidates) {
				if (usable <= c.offset + 0x3D) {
					continue;
				}
				const u8 mapByte = data[base + c.offset + 0x15];
				// Bit5 marks a valid SNES map-mode value (0x20..0x3F); the low nibble
				// selects the layout (0=LoROM, 1=HiROM, 2=LoROM+S-DD1, 3=LoROM+SA-1,
				// 5=ExHiROM). Requiring bit5 keeps a zeroed byte from aliasing as
				// LoROM. A corrupt map byte (Contra III writes 'S' = $53 there when
				// its title overflows) is still accepted when the checksum/complement
				// pair and computed checksum both match.
				const bool validMap = (mapByte & 0x20) != 0 && (mapByte & 0x0F) == c.layoutNibble;
				if (!validMap && !checksumMatches(c)) {
					continue;
				}
				// The checksum/complement pair must XOR to $FFFF; a random image hits
				// this only once in 65536 tries, which keeps the probe from claiming a
				// Mega Drive image as SNES.
				if ((le16(c.offset + 0x1E) ^ le16(c.offset + 0x1C)) != 0xFFFF) {
					continue;
				}
				const u16 reset = le16(c.offset + 0x3C);
				// 65C816 instructions may start at odd addresses; MK3/UMK3 reset to
				// the odd vector $83D7. Only an out-of-image vector is invalid.
				if (reset >= usable) {
					continue;
				}
				if (detail) {
					*detail = std::string(c.name) + " internal header at $" + c.offsetText + (validMap ? "" : " (map byte repaired via checksum)");
				}
				return true;
			}
			return false;
		}

		bool isSnesExtension(const std::string &ext) {
			return ext == ".smc" || ext == ".sfc" || ext == ".swc" || ext == ".fig";
		}

		bool isMasterSystemExtension(const std::string &ext) {
			return ext == ".sms";
		}

		// Sega Master System / Game Gear software ends with a "TMR SEGA"
		// footer at a 32 KiB-aligned position or at the end of the image. A
		// 512-byte copier header shifts every offset.
		bool masterSystemHeaderProbe(const std::vector<u8> &data, std::string* detail) {
			const size_t base = (data.size() % 1024 == 512) ? 512 : 0;
			if (data.size() < base + 0x2000) {
				return false;
			}
			const auto usable = data.size() - base;
			const auto matchesAt = [&](size_t offset) {
				return offset + 16 <= usable && std::memcmp(data.data() + base + offset, "TMR SEGA", 8) == 0;
			};
			for (const size_t offset : { size_t { 0x1FF0 }, size_t { 0x3FF0 }, size_t { 0x7FF0 } }) {
				if (matchesAt(offset)) {
					if (detail) {
						char text[64] {};
						std::snprintf(text, sizeof text, "TMR SEGA footer at 0x%zX", offset);
						*detail = text;
					}
					return true;
				}
			}
			if (matchesAt(usable - 16)) {
				if (detail) {
					*detail = "TMR SEGA footer at end of image";
				}
				return true;
			}
			return false;
		}

		bool isMegaDriveExtension(const std::string &ext) {
			return ext == ".bin" || ext == ".md" || ext == ".gen" || ext == ".smd";
		}

		// PlayStation ISO9660 volume probe. Raw MODE2/2352 discs share the Mega
		// Drive `.bin` extension, so content detection must run before the
		// extension fallback. The full parser lives in src/core/psx/disc.cpp.
		bool psxImageProbe(const std::vector<u8> &data, std::string* detail) {
			if (data.size() >= 8 && std::memcmp(data.data(), "PS-X EXE", 8) == 0) {
				if (detail) {
					*detail = "PS-X EXE executable header";
				}
				return true;
			}
			struct Candidate {
				size_t sectorSize;
				size_t userOffset;
				const char* name;
			};
			const Candidate candidates[] = {
				{ 2352, 24, "raw MODE2/2352 CD image" },
				{ 2048, 0, "ISO9660 2048-byte-sector image" },
				{ 2352, 16, "raw MODE1/2352 CD image" },
			};
			for (const Candidate &c : candidates) {
				const size_t off = 16 * c.sectorSize + c.userOffset;
				if (data.size() < off + 40) {
					continue;
				}
				const u8* pvd = data.data() + off;
				if (pvd[0] != 1 || std::memcmp(pvd + 1, "CD001", 5) != 0) {
					continue;
				}
				bool hasPlayStation = false;
				for (size_t i = 8; i + 11 <= 40; ++i) {
					if (std::memcmp(pvd + i, "PLAYSTATION", 11) == 0) {
						hasPlayStation = true;
						break;
					}
				}
				if (hasPlayStation) {
					if (detail) {
						*detail = std::string(c.name) + " with PLAYSTATION ISO9660 volume descriptor";
					}
					return true;
				}
			}
			return false;
		}

	} // namespace

	RomPlatformInfo identifyRomPlatform(const std::vector<u8> &data, const std::string &fileName) {
		RomPlatformInfo out;
		const std::string ext = lowerExtension(fileName);

		std::string detail;
		if (snesHeaderProbe(data, &detail)) {
			out.platform = RomPlatform::Snes;
			out.consoleName = "Super Nintendo (SNES)";
			out.detail = detail;
			return out;
		}

		if (masterSystemHeaderProbe(data, &detail)) {
			out.platform = RomPlatform::MasterSystem;
			out.consoleName = "Sega Master System";
			out.detail = detail;
			return out;
		}

		if (data.size() >= 0x104 && std::memcmp(data.data() + 0x100, "SEGA", 4) == 0) {
			out.platform = RomPlatform::MegaDrive;
			out.consoleName = "Sega Mega Drive";
			out.detail = "SEGA console-name signature at $100";
			return out;
		}

		// PlayStation evidence is content-based: raw MODE2/2352 `.bin` images
		// share the Mega Drive `.bin` extension, so the ISO9660 PLAYSTATION
		// volume probe must run before any extension fallback.
		if (psxImageProbe(data, &detail)) {
			out.platform = RomPlatform::Psx;
			out.consoleName = "Sony PlayStation";
			out.detail = detail;
			return out;
		}
		if (ext == ".cue" && data.size() < 1024 * 1024) {
			const std::string text(reinterpret_cast<const char*>(data.data()), data.size());
			const bool hasFile = text.find("FILE") != std::string::npos && text.find("TRACK") != std::string::npos;
			const bool cdMode = text.find("MODE1/2352") != std::string::npos || text.find("MODE2/2352") != std::string::npos || text.find("MODE1/2048") != std::string::npos;
			if (hasFile && cdMode) {
				out.platform = RomPlatform::Psx;
				out.consoleName = "Sony PlayStation";
				out.detail = "CUE sheet with CD data track";
				return out;
			}
		}

		// Headerless dumps: fall back to the file extension.
		if (isSnesExtension(ext)) {
			out.platform = RomPlatform::Snes;
			out.consoleName = "Super Nintendo (SNES)";
			out.detail = "file extension " + ext + " (internal header not recognised)";
			return out;
		}
		if (isMasterSystemExtension(ext)) {
			out.platform = RomPlatform::MasterSystem;
			out.consoleName = "Sega Master System";
			out.detail = "file extension " + ext + " (no TMR SEGA footer)";
			return out;
		}
		if (isMegaDriveExtension(ext)) {
			out.platform = RomPlatform::MegaDrive;
			out.consoleName = "Sega Mega Drive";
			out.detail = "file extension " + ext + " (no SEGA header signature)";
			return out;
		}

		out.platform = RomPlatform::Unknown;
		out.consoleName = "Unknown console";
		out.detail = "no recognised internal header, signature or ROM extension";
		return out;
	}

	bool hasSnesInternalHeader(const std::vector<u8> &data) {
		return snesHeaderProbe(data, nullptr);
	}

} // namespace RetroRecomp
