#include "common/platform_id.h"
#include "common/paths.h"
#include "test_framework.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

using RetroRecomp::findProjectRoot;
using RetroRecomp::identifyRomPlatform;
using RetroRecomp::joinPath;
using RetroRecomp::RomPlatform;
using RetroRecomp::toWide;
using RetroRecomp::u8;
using RetroRecomp::u16;
using RetroRecomp::u32;
using RetroRecomp::u64;

namespace {

// Synthetic LoROM image: 32 KiB with a plausible internal header (map byte
// $20, a checksum/complement pair XORing to $FFFF and an aligned reset vector
// below the image size).
std::vector<u8> makeSnesLoRom(size_t headerBase = 0) {
    std::vector<u8> raw(headerBase + 0x8000, 0);
    const size_t h = headerBase + 0x7FC0;
    std::memcpy(raw.data() + h, "TEST SFC", 8);
    raw[h + 0x15] = 0x20;             // map mode: LoROM, SlowROM
    raw[h + 0x17] = 0x09;             // ROM size code: 512 KiB declared
    raw[h + 0x19] = 0x01;             // region: USA
    raw[h + 0x1C] = 0x34;             // complement (little-endian)
    raw[h + 0x1D] = 0x12;
    raw[h + 0x1E] = 0xCB;             // checksum: 0xEDCB ^ 0x1234 == 0xFFFF
    raw[h + 0x1F] = 0xED;
    raw[h + 0x3C] = 0x00;             // emulation reset vector: $0100
    raw[h + 0x3D] = 0x01;
    return raw;
}

std::vector<u8> makeSnesExHiRom(u8 mapByte, bool validChecksum) {
    constexpr u32 kSize = 0x600000;
    constexpr u32 kHeader = 0x40FFC0;
    constexpr u32 kDeclared = 0x800000;
    constexpr u32 kFast = 0x400000;
    constexpr u32 kSlow = kSize - kFast;
    std::vector<u8> raw(kSize, 0);
    std::memcpy(raw.data() + kHeader, "TEST EXHIROM", 12);
    raw[kHeader + 0x15] = mapByte;
    raw[kHeader + 0x16] = 0x02;
    raw[kHeader + 0x17] = 0x0D; // 8 MiB declared
    raw[kHeader + 0x18] = 0x03; // 8 KiB SRAM
    raw[kHeader + 0x19] = 0x01; // USA
    raw[kHeader + 0x3C] = 0x02; // reset vector $F002
    raw[kHeader + 0x3D] = 0xF0;
    if (validChecksum) {
        u64 sum = 0;
        for (u32 i = 0; i < kDeclared; ++i) {
            const u32 index = i < kFast ? i : kFast + ((i - kFast) % kSlow);
            sum += raw[index];
        }
        const u16 stored = static_cast<u16>((sum + 2u * 0x1FEu) & 0xFFFFu);
        const u16 comp = static_cast<u16>(stored ^ 0xFFFFu);
        raw[kHeader + 0x1C] = static_cast<u8>(comp & 0xFF);
        raw[kHeader + 0x1D] = static_cast<u8>(comp >> 8);
        raw[kHeader + 0x1E] = static_cast<u8>(stored & 0xFF);
        raw[kHeader + 0x1F] = static_cast<u8>(stored >> 8);
    } else {
        raw[kHeader + 0x1C] = 0x34;
        raw[kHeader + 0x1D] = 0x12;
        raw[kHeader + 0x1E] = 0xCB;
        raw[kHeader + 0x1F] = 0xED;
    }
    return raw;
}

std::vector<u8> makePsxRawMode2Image() {
    // Raw MODE2/2352 image with an ISO9660 primary volume descriptor at
    // sector 16 declaring PLAYSTATION. User data starts 24 bytes into each
    // 2352-byte sector.
    std::vector<u8> raw(20 * 2352, 0);
    u8 *pvd = raw.data() + 16 * 2352 + 24;
    pvd[0] = 1;
    std::memcpy(pvd + 1, "CD001", 5);
    std::memcpy(pvd + 8, "PLAYSTATION", 11);
    std::memcpy(pvd + 40, "TESTDISC", 8);
    return raw;
}

TEST(platform_id_detects_psx_raw_mode2_bin_over_megadrive_extension) {
    const auto info = identifyRomPlatform(makePsxRawMode2Image(), "Crash Bandicoot.bin");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::Psx));
    EXPECT_TRUE(info.consoleName.find("PlayStation") != std::string::npos);
    EXPECT_TRUE(info.detail.find("MODE2/2352") != std::string::npos);
}

TEST(platform_id_psx_iso2048_detected_before_bin_extension) {
    std::vector<u8> iso(18 * 2048, 0);
    u8 *pvd = iso.data() + 16 * 2048;
    pvd[0] = 1;
    std::memcpy(pvd + 1, "CD001", 5);
    std::memcpy(pvd + 8, "PLAYSTATION", 11);
    const auto info = identifyRomPlatform(iso, "game.bin");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::Psx));
    EXPECT_TRUE(info.detail.find("ISO9660") != std::string::npos);
}

TEST(platform_id_psx_cue_sheet_detected) {
    const std::string cue = "FILE \"Crash Bandicoot.bin\" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n";
    const std::vector<u8> bytes(cue.begin(), cue.end());
    const auto info = identifyRomPlatform(bytes, "Crash Bandicoot.cue");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::Psx));
    EXPECT_TRUE(info.detail.find("CUE") != std::string::npos);
}

std::vector<u8> makeMegaDriveImage() {
    std::vector<u8> raw(0x200, 0);
    std::memcpy(raw.data() + 0x100, "SEGA MEGA DRIVE", 15);
    return raw;
}

} // namespace

TEST(platform_id_detects_master_system_footer) {
    std::vector<u8> sms(0x8000, 0);
    std::memcpy(sms.data() + 0x7FF0, "TMR SEGA", 8);
    sms[0x7FFF] = 0x4C; // export region, 32 KiB size code
    const auto info = identifyRomPlatform(sms, "game.sms");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::MasterSystem));
    EXPECT_TRUE(info.consoleName.find("Master System") != std::string::npos);
    EXPECT_TRUE(info.detail.find("TMR SEGA") != std::string::npos);
}

TEST(platform_id_master_system_footer_wins_over_bin_extension) {
    std::vector<u8> sms(0x20000, 0);
    std::memcpy(sms.data() + 0x1FFF0, "TMR SEGA", 8);
    sms[0x1FFFF] = 0x40;
    const auto info = identifyRomPlatform(sms, "renamed.bin");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::MasterSystem));
}

TEST(platform_id_sms_extension_without_header) {
    const std::vector<u8> raw(0x8000, 0);
    const auto info = identifyRomPlatform(raw, "headerless.sms");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::MasterSystem));
    EXPECT_TRUE(info.detail.find(".sms") != std::string::npos);
}

TEST(platform_id_detects_mega_drive_signature) {
    const auto info = identifyRomPlatform(makeMegaDriveImage(), "game.bin");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::MegaDrive));
    EXPECT_TRUE(info.consoleName.find("Mega Drive") != std::string::npos);
    EXPECT_TRUE(info.detail.find("$100") != std::string::npos);
}

TEST(platform_id_detects_snes_lorom_header) {
    const auto info = identifyRomPlatform(makeSnesLoRom(), "game.sfc");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::Snes));
    EXPECT_TRUE(info.consoleName.find("SNES") != std::string::npos);
    EXPECT_TRUE(info.detail.find("LoROM") != std::string::npos);
}

TEST(platform_id_snes_header_wins_over_bin_extension) {
    // A SNES image renamed to .bin must still be identified as SNES: the
    // header probe runs before the extension fallback.
    const auto info = identifyRomPlatform(makeSnesLoRom(), "mystery.bin");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::Snes));
}

TEST(platform_id_detects_snes_exhirom_header) {
    const auto info = identifyRomPlatform(makeSnesExHiRom(0x35, true), "exhi.sfc");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::Snes));
    EXPECT_TRUE(info.detail.find("ExHiROM") != std::string::npos);
    EXPECT_TRUE(info.detail.find("40FFC0") != std::string::npos);
    EXPECT_TRUE(RetroRecomp::hasSnesInternalHeader(makeSnesExHiRom(0x35, true)));
}

TEST(platform_id_accepts_exhirom_with_corrupt_map_byte_and_matching_checksum) {
    const auto info = identifyRomPlatform(makeSnesExHiRom(0x00, true), "exhi_badmap.sfc");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::Snes));
    EXPECT_TRUE(info.detail.find("ExHiROM") != std::string::npos);
    EXPECT_TRUE(info.detail.find("map byte repaired") != std::string::npos);
}

TEST(platform_id_probe_accounts_for_smc_copier_header) {
    // A 512-byte copier header shifts every offset; the probe must skip it
    // virtually (size % 1024 == 512).
    const auto info = identifyRomPlatform(makeSnesLoRom(512), "copier.smc");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::Snes));
    EXPECT_TRUE(info.detail.find("LoROM") != std::string::npos);
}

TEST(platform_id_accepts_corrupt_map_byte_with_matching_checksum) {
    std::vector<u8> raw = makeSnesLoRom();
    raw[0x7FD7] = 0x05; // 32 KiB image declared size matches the file
    raw[0x7FD5] = 0x53; // Contra III title overflow byte
    // Match the stored checksum to the modified byte sum.
    raw[0x7FDC] = raw[0x7FDD] = raw[0x7FDE] = raw[0x7FDF] = 0;
    RetroRecomp::u16 sum = 0;
    for (RetroRecomp::u8 b : raw) sum = static_cast<RetroRecomp::u16>(sum + b);
    const RetroRecomp::u16 stored = static_cast<RetroRecomp::u16>(sum + 0x1FE);
    raw[0x7FDE] = static_cast<u8>(stored & 0xFF);
    raw[0x7FDF] = static_cast<u8>(stored >> 8);
    raw[0x7FDC] = static_cast<u8>((stored ^ 0xFFFF) & 0xFF);
    raw[0x7FDD] = static_cast<u8>(((stored ^ 0xFFFF) >> 8) & 0xFF);
    const auto info = identifyRomPlatform(raw, "game.smc");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::Snes));
    EXPECT_TRUE(info.detail.find("LoROM") != std::string::npos);
    EXPECT_TRUE(RetroRecomp::hasSnesInternalHeader(raw));
}

TEST(platform_id_accepts_odd_snes_reset_vector) {
    // MK3/UMK3 use the odd reset vector $83D7; the platform probe must still
    // identify the image as SNES (65C816 permits odd instruction addresses).
    std::vector<u8> raw = makeSnesLoRom();
    raw.resize(0x10000, 0); // image must contain the odd $83D7 reset target
    raw[0x7FDC] = raw[0x7FDD] = raw[0x7FDE] = raw[0x7FDF] = 0;
    raw[0x7FFC] = 0xD7;
    raw[0x7FFD] = 0x83;
    RetroRecomp::u16 sum = 0;
    for (RetroRecomp::u8 b : raw) sum = static_cast<RetroRecomp::u16>(sum + b);
    const RetroRecomp::u16 stored = static_cast<RetroRecomp::u16>(sum + 0x1FE);
    raw[0x7FDE] = static_cast<u8>(stored & 0xFF);
    raw[0x7FDF] = static_cast<u8>(stored >> 8);
    raw[0x7FDC] = static_cast<u8>((stored ^ 0xFFFF) & 0xFF);
    raw[0x7FDD] = static_cast<u8>(((stored ^ 0xFFFF) >> 8) & 0xFF);
    const auto info = identifyRomPlatform(raw, "mk3.smc");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::Snes));
    EXPECT_TRUE(info.detail.find("LoROM") != std::string::npos);
}

TEST(platform_id_falls_back_to_extension_for_headerless_dumps) {
    const std::vector<u8> zeros(0x1000, 0);
    const auto snes = identifyRomPlatform(zeros, "headerless.smc");
    EXPECT_EQ(static_cast<int>(snes.platform), static_cast<int>(RomPlatform::Snes));
    EXPECT_TRUE(snes.detail.find(".smc") != std::string::npos);

    const auto md = identifyRomPlatform(zeros, "headerless.bin");
    EXPECT_EQ(static_cast<int>(md.platform), static_cast<int>(RomPlatform::MegaDrive));
    EXPECT_TRUE(md.detail.find(".bin") != std::string::npos);
}

TEST(platform_id_unknown_for_non_rom_files) {
    const std::vector<u8> zeros(0x1000, 0);
    const auto info = identifyRomPlatform(zeros, "notes.txt");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::Unknown));
    EXPECT_TRUE(info.consoleName.find("Unknown") != std::string::npos);
}

TEST(platform_id_snes_header_probe_is_content_only) {
    // hasSnesInternalHeader ignores the file extension: it is the pure
    // content evidence the Mega Drive loader uses to avoid deinterleaving an
    // SNES copier image whose header starts with the SMD $AABB marker.
    EXPECT_TRUE(RetroRecomp::hasSnesInternalHeader(makeSnesLoRom()));
    EXPECT_TRUE(RetroRecomp::hasSnesInternalHeader(makeSnesLoRom(512)));
    EXPECT_FALSE(RetroRecomp::hasSnesInternalHeader(makeMegaDriveImage()));
    EXPECT_FALSE(RetroRecomp::hasSnesInternalHeader(std::vector<u8>(0x8000, 0)));
}

TEST(platform_id_does_not_claim_snes_for_mega_drive_images) {
    // Random game data must not satisfy the SNES probe: a Mega Drive image
    // keeps its own identity even when its bytes sit at the LoROM header
    // offsets.
    std::vector<u8> raw = makeMegaDriveImage();
    raw.resize(0x10000, 0x5A);
    // Even a map byte + reset vector at the header offset is not enough
    // without the checksum/complement pair.
    raw[0x7FD5] = 0x20;
    raw[0x7FFC] = 0x00;
    raw[0x7FFD] = 0x01;
    const auto info = identifyRomPlatform(raw, "game.md");
    EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::MegaDrive));
}

TEST(platform_id_identifies_real_roms_when_present) {
    // Real dumps are user data and may be absent; the synthetic tests above
    // are the always-on coverage.
    {
        const std::string path =
            joinPath(findProjectRoot(), "roms\\Super Mario World (U) [!].smc");
        if (!std::filesystem::exists(toWide(path))) {
            std::printf("  (Super Mario World ROM not present; SNES test skipped)\n");
        } else {
            std::ifstream f(toWide(path), std::ios::binary | std::ios::ate);
            EXPECT_TRUE(static_cast<bool>(f));
            const auto size = f.tellg();
            f.seekg(0);
            std::vector<u8> bytes(static_cast<size_t>(size));
            EXPECT_TRUE(static_cast<bool>(f.read(reinterpret_cast<char*>(bytes.data()), size)));
            const auto info = identifyRomPlatform(bytes, "Super Mario World (U) [!].smc");
            EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::Snes));
            EXPECT_TRUE(info.detail.find("LoROM") != std::string::npos);
        }
    }
    {
        const std::string path = joinPath(findProjectRoot(), "Shinobi III.bin");
        if (!std::filesystem::exists(toWide(path))) {
            std::printf("  (Shinobi III.bin not present; Mega Drive test skipped)\n");
        } else {
            std::ifstream f(toWide(path), std::ios::binary | std::ios::ate);
            EXPECT_TRUE(static_cast<bool>(f));
            const auto size = f.tellg();
            f.seekg(0);
            std::vector<u8> bytes(static_cast<size_t>(size));
            EXPECT_TRUE(static_cast<bool>(f.read(reinterpret_cast<char*>(bytes.data()), size)));
            const auto info = identifyRomPlatform(bytes, "Shinobi III.bin");
            EXPECT_EQ(static_cast<int>(info.platform), static_cast<int>(RomPlatform::MegaDrive));
            EXPECT_TRUE(info.detail.find("$100") != std::string::npos);
        }
    }
}
