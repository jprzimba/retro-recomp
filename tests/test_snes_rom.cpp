#include "test_framework.h"
#include "common/paths.h"
#include "common/sha256.h"
#include "core/snes/bus.h"
#include "core/snes/rom.h"
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace RetroRecomp;
using RetroRecomp::snes::SnesBus;
using RetroRecomp::snes::SnesMapMode;
using RetroRecomp::snes::SnesRom;
using RetroRecomp::snes::SnesRomInfo;
using RetroRecomp::snes::snesRegionIsPal;

namespace {

// Builds a self-consistent synthetic SNES image: the stored checksum is chosen
// so the byte sum over the whole image equals it (the four checksum bytes
// always contribute 0x1FE regardless of their value, because a byte and its
// one's complement sum to 0xFF).
std::vector<u8> makeSnesImage(u32 size, u8 mapByte, const char* title, u16 resetVector) {
    std::vector<u8> d(size, 0);
    const u32 hdr = ((mapByte & 0x0F) == 0x1) ? 0xFFC0u : 0x7FC0u;
    for (size_t i = 0; i < 21 && title[i] != '\0'; ++i) d[hdr + i] = static_cast<u8>(title[i]);
    d[hdr + 0x15] = mapByte;
    d[hdr + 0x16] = 0x02; // ROM + RAM
    u32 code = 0;
    while ((1u << (code + 10)) < size) ++code;
    d[hdr + 0x17] = static_cast<u8>(code);
    d[hdr + 0x18] = 0; // no SRAM
    d[hdr + 0x19] = 0x01; // USA
    d[hdr + 0x1A] = 0x01;
    d[hdr + 0x1B] = 0x00;
    // Native reset vector ($FFF0 header slot) left unused ($FFFF).
    // Emulation reset vector at header + $3C.
    d[hdr + 0x3C] = static_cast<u8>(resetVector & 0xFF);
    d[hdr + 0x3D] = static_cast<u8>(resetVector >> 8);

    u16 s0 = 0;
    for (u8 b : d) s0 = static_cast<u16>(s0 + b);
    const u16 stored = static_cast<u16>(s0 + 0x1FE); // checksum fields add 0x1FE
    const u16 comp = static_cast<u16>(stored ^ 0xFFFF);
    d[hdr + 0x1C] = static_cast<u8>(comp & 0xFF);
    d[hdr + 0x1D] = static_cast<u8>(comp >> 8);
    d[hdr + 0x1E] = static_cast<u8>(stored & 0xFF);
    d[hdr + 0x1F] = static_cast<u8>(stored >> 8);
    return d;
}

// Builds a self-consistent 6 MiB ExHiROM image: 4 MiB fast region followed by
// a 2 MiB slow region that is mirrored once for the declared 8 MiB checksum.
std::vector<u8> makeExHiRomImage(const char* title, u16 resetVector) {
    constexpr u32 kSize = 0x600000;
    constexpr u32 kHeader = 0x40FFC0;
    constexpr u32 kDeclared = 0x800000;
    constexpr u32 kFastSize = 0x400000;
    constexpr u32 kSlowSize = kSize - kFastSize;
    std::vector<u8> d(kSize, 0);
    for (size_t i = 0; i < 21 && title[i] != '\0'; ++i) d[kHeader + i] = static_cast<u8>(title[i]);
    d[kHeader + 0x15] = 0x35; // FastROM ExHiROM (map mode 5)
    d[kHeader + 0x16] = 0x02; // ROM + RAM + battery
    d[kHeader + 0x17] = 0x0D; // 1 << (13 + 10) = 8 MiB declared
    d[kHeader + 0x18] = 0x03; // 8 KiB SRAM
    d[kHeader + 0x19] = 0x00; // Japan
    d[kHeader + 0x1A] = 0x01;
    d[kHeader + 0x1B] = 0x00;
    d[kHeader + 0x3C] = static_cast<u8>(resetVector & 0xFF);
    d[kHeader + 0x3D] = static_cast<u8>(resetVector >> 8);

    u64 sum = 0;
    for (u32 i = 0; i < kDeclared; ++i) {
        const u32 index = i < kFastSize ? i : kFastSize + ((i - kFastSize) % kSlowSize);
        sum += d[index];
    }
    // The 4 checksum bytes live in the mirrored slow region, so writing a
    // checksum/complement pair adds 2 * 0x1FE to the declared byte sum.
    const u16 stored = static_cast<u16>((sum + 2u * 0x1FEu) & 0xFFFFu);
    const u16 comp = static_cast<u16>(stored ^ 0xFFFFu);
    d[kHeader + 0x1C] = static_cast<u8>(comp & 0xFF);
    d[kHeader + 0x1D] = static_cast<u8>(comp >> 8);
    d[kHeader + 0x1E] = static_cast<u8>(stored & 0xFF);
    d[kHeader + 0x1F] = static_cast<u8>(stored >> 8);
    return d;
}

} // namespace

TEST(snes_smc_copier_header_is_stripped_and_lorom_parses) {
    const std::vector<u8> raw = makeSnesImage(0x8000, 0x20, "TEST GAME", 0x4000);
    std::vector<u8> smc(512, 0xCD);
    smc.insert(smc.end(), raw.begin(), raw.end());

    SnesRom rom;
    EXPECT_TRUE(rom.loadFromMemory(smc, "test.smc"));
    EXPECT_TRUE(rom.hadCopierHeader);
    EXPECT_TRUE(rom.data == raw);
    EXPECT_EQ(rom.size(), 0x8000u);
    EXPECT_TRUE(rom.sha256 == sha256Hex(raw.data(), raw.size()));

    const SnesRomInfo& i = rom.info;
    EXPECT_TRUE(i.valid);
    EXPECT_TRUE(i.mapMode == SnesMapMode::LoRom);
    EXPECT_FALSE(i.fastRom);
    EXPECT_EQ(i.headerOffset, 0x7FC0u);
    EXPECT_TRUE(i.title == "TEST GAME");
    EXPECT_EQ(i.romSize, 0x8000u);
    EXPECT_EQ(i.sramSize, 0u);
    EXPECT_EQ(i.region, 0x01u);
    EXPECT_TRUE(i.regionName == "USA");
    EXPECT_TRUE(i.checksumPairValid);
    EXPECT_TRUE(i.checksumMatches);
    EXPECT_EQ(i.emulationResetVector, 0x4000u);

    // Without the copier header the same image loads with no strip.
    SnesRom plain;
    EXPECT_TRUE(plain.loadFromMemory(raw, "test.sfc"));
    EXPECT_FALSE(plain.hadCopierHeader);
    EXPECT_TRUE(plain.data == raw);
}

TEST(snes_hirom_header_parses) {
    const std::vector<u8> raw = makeSnesImage(0x10000, 0x21, "HIROM TEST", 0x8000);
    SnesRom rom;
    EXPECT_TRUE(rom.loadFromMemory(raw, "hi.sfc"));
    EXPECT_TRUE(rom.info.valid);
    EXPECT_TRUE(rom.info.mapMode == SnesMapMode::HiRom);
    EXPECT_EQ(rom.info.headerOffset, 0xFFC0u);
    EXPECT_TRUE(rom.info.title == "HIROM TEST");
    EXPECT_EQ(rom.info.emulationResetVector, 0x8000u);
    EXPECT_TRUE(rom.info.checksumMatches);
}

TEST(snes_checksum_mismatch_is_warning_not_rejection) {
    std::vector<u8> raw = makeSnesImage(0x8000, 0x20, "BAD CHECKSUM", 0x4000);
    raw[0x7FDC] = 0x00; // corrupt complement/checksum pair
    raw[0x7FDD] = 0x00;
    raw[0x7FDE] = 0x00;
    raw[0x7FDF] = 0x00;
    SnesRom rom;
    EXPECT_TRUE(rom.loadFromMemory(raw, "badck.sfc"));
    EXPECT_TRUE(rom.info.valid); // structure is fine; checksum is a warning
    EXPECT_FALSE(rom.info.checksumPairValid);
    EXPECT_FALSE(rom.info.checksumMatches);
    EXPECT_TRUE(rom.info.validationMessage.find("checksum") != std::string::npos);
}

TEST(snes_odd_reset_vector_is_accepted) {
    // Mortal Kombat 3 / Ultimate Mortal Kombat 3 reset to the odd address
    // $83D7; the 65C816 allows instruction starts at odd addresses.
    std::vector<u8> raw = makeSnesImage(0x8000, 0x20, "ODD RESET", 0x4001);
    SnesRom rom;
    EXPECT_TRUE(rom.loadFromMemory(raw, "oddreset.sfc"));
    EXPECT_TRUE(rom.info.valid);
    EXPECT_EQ(rom.info.emulationResetVector, 0x4001u);
}

TEST(snes_bad_reset_vector_is_rejected) {
    std::vector<u8> raw = makeSnesImage(0x8000, 0x20, "BAD RESET", 0x8000); // past the 32 KiB image
    SnesRom rom;
    EXPECT_FALSE(rom.loadFromMemory(raw, "badreset.sfc"));
    EXPECT_FALSE(rom.info.valid);
    EXPECT_TRUE(rom.info.validationMessage.find("reset vector") != std::string::npos);
}

TEST(snes_exhirom_header_parses_and_checksum_matches) {
    std::vector<u8> raw = makeExHiRomImage("EXHIROM GAME", 0xF002);
    SnesRom rom;
    EXPECT_TRUE(rom.loadFromMemory(raw, "exhi.sfc"));
    EXPECT_TRUE(rom.info.valid);
    EXPECT_TRUE(rom.info.mapMode == SnesMapMode::ExHiRom);
    EXPECT_TRUE(rom.info.fastRom);
    EXPECT_EQ(rom.info.headerOffset, 0x40FFC0u);
    EXPECT_TRUE(rom.info.title == "EXHIROM GAME");
    EXPECT_EQ(rom.info.romSize, 0x800000u);
    EXPECT_EQ(rom.info.sramSize, 0x2000u);
    EXPECT_TRUE(rom.info.regionName == "Japan");
    EXPECT_EQ(rom.info.emulationResetVector, 0xF002u);
    EXPECT_TRUE(rom.info.checksumPairValid);
    EXPECT_TRUE(rom.info.checksumMatches);
    EXPECT_TRUE(rom.info.validationMessage.empty());
}

TEST(snes_exhirom_bus_maps_fast_slow_and_sram_regions) {
    std::vector<u8> raw = makeExHiRomImage("EXHIROM MAP", 0xF002);
    raw[0x000000] = 0xA0; // fast offset $000000 -> $C0:0000
    raw[0x008000] = 0xA1; // fast offset $008000 -> $C0:8000 / $80:8000
    raw[0x018000] = 0xA2; // fast offset $018000 -> $C1:8000
    raw[0x3FFFFF] = 0xA3; // fast offset $3FFFFF -> $FF:FFFF
    raw[0x400000] = 0xB0; // slow offset $000000 -> $40:0000 / mirrored at $60:0000
    raw[0x408000] = 0xB1; // slow offset $008000 -> $00:8000
    raw[0x410000] = 0xB2; // slow offset $010000 -> $41:0000
    raw[0x418000] = 0xB3; // slow offset $018000 -> $01:8000
    raw[0x500000] = 0xB4; // slow offset $100000 -> $70:0000 (2 MiB slow mirror)

    SnesRom rom;
    EXPECT_TRUE(rom.loadFromMemory(raw, "exhi_map.sfc"));
    SnesBus bus;
    EXPECT_TRUE(bus.load(rom));
    EXPECT_EQ(bus.read(0xC00000), static_cast<u16>(0xA0));
    EXPECT_EQ(bus.read(0xC08000), static_cast<u16>(0xA1));
    EXPECT_EQ(bus.read(0xC18000), static_cast<u16>(0xA2));
    EXPECT_EQ(bus.read(0xFFFFFF), static_cast<u16>(0xA3));
    EXPECT_EQ(bus.read(0x808000), static_cast<u16>(0xA1));
    EXPECT_EQ(bus.read(0x400000), static_cast<u16>(0xB0));
    EXPECT_EQ(bus.read(0x600000), static_cast<u16>(0xB0)); // slow region mirror
    EXPECT_EQ(bus.read(0x008000), static_cast<u16>(0xB1));
    EXPECT_EQ(bus.read(0x410000), static_cast<u16>(0xB2));
    EXPECT_EQ(bus.read(0x018000), static_cast<u16>(0xB3));
    EXPECT_EQ(bus.read(0x700000), static_cast<u16>(0xB4));
    EXPECT_EQ(bus.read(0x40FFC0), static_cast<u16>(raw[0x40FFC0]));

    // ExHiROM SRAM lives at banks $20-$3F/$A0-$BF, $6000-$7FFF.
    bus.write(0x206000, 0x5C);
    EXPECT_EQ(bus.read(0x206000), static_cast<u16>(0x5C));
    EXPECT_EQ(bus.read(0xA06000), static_cast<u16>(0x5C));
    EXPECT_EQ(bus.read(0x306000), static_cast<u16>(0x5C));
    EXPECT_EQ(bus.read(0x006000), static_cast<u16>(0xFF));
}

TEST(snes_corrupt_map_byte_falls_back_to_matching_checksum) {
    // Contra III's title field is 22 characters long and overwrites the map
    // byte at $7FD5 with 'S' = $53. The cart's checksum still matches the
    // LoROM byte sum, so the container infers LoROM from the header offset.
    std::vector<u8> raw = makeSnesImage(0x8000, 0x20, "CONTRA3 THE ALIEN WAR", 0x4000);
    raw[0x7FD5] = 0x53;
    // Recompute the stored checksum after changing the map byte (old checksum
    // field bytes must be zeroed before summing).
    raw[0x7FDC] = raw[0x7FDD] = raw[0x7FDE] = raw[0x7FDF] = 0;
    u16 sum = 0;
    for (u8 b : raw) sum = static_cast<u16>(sum + b);
    const u16 stored = static_cast<u16>(sum + 0x1FE);
    raw[0x7FDE] = static_cast<u8>(stored & 0xFF);
    raw[0x7FDF] = static_cast<u8>(stored >> 8);
    raw[0x7FDC] = static_cast<u8>((stored ^ 0xFFFF) & 0xFF);
    raw[0x7FDD] = static_cast<u8>(((stored ^ 0xFFFF) >> 8) & 0xFF);

    SnesRom rom;
    EXPECT_TRUE(rom.loadFromMemory(raw, "contra.smc"));
    EXPECT_TRUE(rom.info.valid);
    EXPECT_TRUE(rom.info.mapMode == SnesMapMode::LoRom);
    EXPECT_EQ(rom.info.headerOffset, 0x7FC0u);
    EXPECT_TRUE(rom.info.checksumPairValid);
    EXPECT_TRUE(rom.info.checksumMatches);
    EXPECT_TRUE(rom.info.validationMessage.find("map-mode") != std::string::npos);
}


TEST(snes_sdd1_map_byte_is_detected_as_lorom_coprocessor) {
    // Street Fighter Alpha 2 / Star Ocean declare map-mode byte $32 with
    // cartridge type $43 (or $45). Snes9x keys on the pair $4332/$4532; the
    // container must accept it as LoROM (FastROM bit 4 set) and flag S-DD1.
    std::vector<u8> raw = makeSnesImage(0x8000, 0x32, "STREET FIGHTER ALPHA2", 0x4000);
    raw[0x7FD6] = 0x43;
    raw[0x7FDC] = raw[0x7FDD] = raw[0x7FDE] = raw[0x7FDF] = 0;
    u16 sum = 0;
    for (u8 b : raw) sum = static_cast<u16>(sum + b);
    const u16 stored = static_cast<u16>(sum + 0x1FE);
    raw[0x7FDE] = static_cast<u8>(stored & 0xFF);
    raw[0x7FDF] = static_cast<u8>(stored >> 8);
    raw[0x7FDC] = static_cast<u8>((stored ^ 0xFFFF) & 0xFF);
    raw[0x7FDD] = static_cast<u8>(((stored ^ 0xFFFF) >> 8) & 0xFF);

    SnesRom rom;
    EXPECT_TRUE(rom.loadFromMemory(raw, "sfa2.sfc"));
    EXPECT_TRUE(rom.info.valid);
    EXPECT_TRUE(rom.info.mapMode == SnesMapMode::LoRom);
    EXPECT_TRUE(rom.info.fastRom);
    EXPECT_TRUE(rom.info.sdd1);
    EXPECT_EQ(rom.info.cartType, 0x43u);
    EXPECT_EQ(rom.info.headerOffset, 0x7FC0u);
    EXPECT_TRUE(rom.info.checksumMatches);
    EXPECT_TRUE(rom.info.validationMessage.find("map-mode") == std::string::npos);
}

TEST(snes_pal_region_header_is_detected) {
    std::vector<u8> raw = makeSnesImage(0x8000, 0x20, "PAL TEST", 0x4000);
    raw[0x7FD9] = 0x02; // Europe/PAL
    SnesRom rom;
    EXPECT_TRUE(rom.loadFromMemory(raw, "pal.sfc"));
    EXPECT_TRUE(rom.info.valid);
    EXPECT_TRUE(rom.info.regionName == "Europe");
    EXPECT_TRUE(rom.info.pal);
    EXPECT_TRUE(snesRegionIsPal(0x02));
    EXPECT_TRUE(snesRegionIsPal(0x11));
    EXPECT_FALSE(snesRegionIsPal(0x00));
    EXPECT_FALSE(snesRegionIsPal(0x01));
    EXPECT_FALSE(snesRegionIsPal(0x10)); // Brazil PAL-M is 60 Hz-like
}

TEST(snes_super_mario_world_header_if_present) {
    // The user-supplied SMW dump (512-byte copier header + 512 KiB LoROM)
    // exercises the container against a real commercial image; skip when the
    // ROM is not present so the suite stays self-contained.
    const std::string path = joinPath(findProjectRoot(),
                                      "roms\\Super Mario World (U) [!].smc");
    if (!std::filesystem::exists(toWide(path))) {
        std::printf("  (Super Mario World (U) [!].smc not present; SNES test skipped)\n");
        return;
    }
    SnesRom rom;
    EXPECT_TRUE(rom.load(path));
    EXPECT_TRUE(rom.hadCopierHeader);
    EXPECT_EQ(rom.size(), 0x80000u);
    EXPECT_TRUE(rom.info.valid);
    EXPECT_TRUE(rom.info.mapMode == SnesMapMode::LoRom);
    EXPECT_TRUE(rom.info.title == "SUPER MARIOWORLD");
    EXPECT_EQ(rom.info.romSize, 0x80000u);
    EXPECT_EQ(rom.info.sramSize, 0x800u); // SRAM code 1 -> 2 KiB
    EXPECT_TRUE(rom.info.regionName == "USA");
    EXPECT_TRUE(rom.info.checksumPairValid);
    EXPECT_TRUE(rom.info.checksumMatches);
    // The stored reset vector is little-endian: bytes 00 80 -> $8000. In
    // LoROM, $8000 in bank 0 mirrors file offset 0, where the reset stub
    // (SEI/...) lives.
    EXPECT_EQ(rom.info.emulationResetVector, 0x8000u);
}

TEST(snes_real_exhirom_roms_when_present) {
    struct Expected {
        const char* name;
        const char* title;
        u16 resetVector;
    };
    const Expected expected[] = {
        { "Tales of Phantasia (Japan).sfc", "TALES OF PHANTASIA", 0xF01A },
        { "Daikaijuu Monogatari 2 (J) [!].smc", "DAIKAIJYUMONOGATARI2", 0xFF80 },
        { "Daikaijuu Monogatari 2 (J) [h1].smc", "DAIKAIJYUMONOGATARI2", 0xFF80 },
    };
    for (const Expected& e : expected) {
        const std::string path = joinPath(findProjectRoot(), std::string("roms\\") + e.name);
        if (!std::filesystem::exists(toWide(path))) {
            continue;
        }
        SnesRom rom;
        EXPECT_TRUE(rom.load(path));
        EXPECT_TRUE(rom.info.valid);
        EXPECT_TRUE(rom.info.mapMode == SnesMapMode::ExHiRom);
        EXPECT_EQ(rom.info.headerOffset, 0x40FFC0u);
        EXPECT_TRUE(rom.info.title == e.title);
        EXPECT_EQ(rom.info.romSize, 0x800000u);
        EXPECT_EQ(rom.info.sramSize, 0x2000u);
        EXPECT_TRUE(rom.info.regionName == "Japan");
        EXPECT_EQ(rom.info.emulationResetVector, e.resetVector);
        EXPECT_TRUE(rom.info.checksumPairValid);
        if (std::string(e.name).find("[h1]") == std::string::npos) {
            EXPECT_TRUE(rom.info.checksumMatches);
        }
    }
}

TEST(snes_image_without_header_reports_missing_header) {
    // A 512 KiB image with no recognisable header must not read the ExHiROM
    // header at $0040FFC0 (it used to read out of bounds for any image between
    // 320 KiB and 4 MiB, crashing the launcher on a garbage SNES image).
    std::vector<u8> raw(0x80000, 0x5A);
    SnesRom rom;
    EXPECT_FALSE(rom.loadFromMemory(raw, "garbage.sfc"));
    EXPECT_FALSE(rom.info.valid);
    EXPECT_TRUE(rom.info.validationMessage.find("no SNES internal header") != std::string::npos);
    EXPECT_TRUE(rom.info.mapMode == SnesMapMode::Unknown);
}
