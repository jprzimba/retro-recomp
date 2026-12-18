#pragma once
#include "common/types.h"
#include <string>
#include <vector>

namespace RetroRecomp {

struct RomHeader {
    std::string systemName;      // "SEGA MEGA DRIVE" / "SEGA GENESIS"
    std::string copyright;
    std::string domesticName;
    std::string internationalName;
    std::string serial;
    u16 checksum = 0;
    std::string ioSupport;
    u32 romStart = 0, romEnd = 0;
    u32 ramStart = 0, ramEnd = 0;
    // Battery-backed extra RAM declared at $1B0 ("RA" + type + start/end).
    // sramType: $E0 battery word, $F0 battery byte-even, $F8 battery
    // byte-odd (the others are the non-battery-accessible variants).
    bool sramPresent = false;
    u32 sramStart = 0, sramEnd = 0;
    u8 sramType = 0;
    std::string region;
    bool pal = false;
    bool valid = false;
    std::string validationMessage;
};

struct Rom {
    std::string path;
    std::string fileName;
    std::vector<u8> data;
    std::string sha256;
    u32 checksumComputed = 0;
    RomHeader header;

    bool load(const std::string& path);
    bool loadFromMemory(std::vector<u8> bytes, const std::string& sourceName);
    u32 read8(u32 addr) const { return addr < data.size() ? data[addr] : 0xFF; }
    u32 read16(u32 addr) const {
        if (addr + 1 < data.size()) return (u32(data[addr]) << 8) | data[addr + 1];
        return 0xFFFF;
    }
    u32 read32(u32 addr) const {
        if (addr + 3 < data.size())
            return (u32(data[addr]) << 24) | (u32(data[addr+1]) << 16) |
                   (u32(data[addr+2]) << 8) | data[addr+3];
        return 0xFFFFFFFF;
    }
    u32 size() const { return static_cast<u32>(data.size()); }
};

// The 68000 exception vector table occupies $000-$0FF. Executable code can
// begin right after it in headerless dumps (Aq Renkan Awa's reset stub is at
// $100); with a standard 512-byte header the entry is at $200 or later.
inline constexpr u32 kMinRomCodeAddress = 0x100;

// Inspect a ROM image and fill header information. Does not modify the file.
bool validateRom(const std::vector<u8>& data, RomHeader& out, std::string& error);
// Checksum over 0x200..end in big-endian words (Mega Drive convention).
u16 computeRomChecksum(const std::vector<u8>& data);
} // namespace RetroRecomp
