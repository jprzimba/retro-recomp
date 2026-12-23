#include "test_framework.h"
#include "common/paths.h"
#include "core/mastersystem/rom.h"
#include <filesystem>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::mastersystem;

namespace {

std::vector<u8> makeSmsRom(u32 size, bool header, u8 regionSize = 0x4C) {
    std::vector<u8> rom(size, 0);
    // Reset vector: DI ; JR -2
    rom[0] = 0xF3;
    rom[1] = 0x18;
    rom[2] = 0xFE;
    if (header && size >= 0x8000) {
        const size_t off = 0x7FF0;
        const char magic[] = "TMR SEGA";
        std::memcpy(rom.data() + off, magic, 8);
        rom[off + 8] = 0x12;
        rom[off + 9] = 0x34;
        rom[off + 15] = regionSize;
        u32 sum = 0;
        for (size_t i = 0; i < off; ++i) {
            sum += rom[i];
        }
        rom[off + 10] = static_cast<u8>(sum & 0xFF);
        rom[off + 11] = static_cast<u8>((sum >> 8) & 0xFF);
    }
    return rom;
}

bool loadRealSonic(SmsRom &rom) {
    const std::string root = findProjectRoot();
    if (root.empty()) {
        return false;
    }
    const std::string path = joinPath(joinPath(root, "roms"), "Sonic the Hedgehog.sms");
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return false;
    }
    return rom.load(path);
}

} // namespace

TEST(sms_rom_parses_header_and_region) {
    SmsRom rom;
    EXPECT_TRUE(rom.loadFromMemory(makeSmsRom(0x8000, true, 0x4C), "synthetic.sms"));
    EXPECT_TRUE(rom.info().valid);
    EXPECT_TRUE(rom.info().hasHeader);
    EXPECT_EQ(rom.info().regionCode, 4u);
    EXPECT_EQ(rom.info().sizeCode, 0xCu);
    EXPECT_TRUE(rom.info().regionName.find("Export") != std::string::npos);
    EXPECT_TRUE(!rom.info().codemasters);
    EXPECT_EQ(rom.info().romSize, 0x8000u);
    EXPECT_TRUE(rom.sha256().size() == 64u);
}

TEST(sms_rom_strips_copier_header) {
    std::vector<u8> withHeader(512, 0xAA);
    const auto rom = makeSmsRom(0x8000, true);
    withHeader.insert(withHeader.end(), rom.begin(), rom.end());
    SmsRom parsed;
    EXPECT_TRUE(parsed.loadFromMemory(std::move(withHeader), "copier.sms"));
    EXPECT_EQ(parsed.data().size(), 0x8000u);
    EXPECT_EQ(parsed.data()[0], 0xF3u);
}

TEST(sms_rom_headerless_image_is_accepted) {
    SmsRom rom;
    EXPECT_TRUE(rom.loadFromMemory(makeSmsRom(0x4000, false), "plain.sms"));
    EXPECT_TRUE(rom.info().valid);
    EXPECT_TRUE(!rom.info().hasHeader);
    EXPECT_EQ(rom.data().size(), 0x4000u);
}

TEST(sms_real_sonic_rom_loads_when_present) {
    SmsRom rom;
    if (!loadRealSonic(rom)) {
        return; // ROM not supplied in this checkout
    }
    EXPECT_TRUE(rom.info().valid);
    EXPECT_EQ(rom.info().romSize, static_cast<u32>(rom.data().size()));
    EXPECT_TRUE(rom.data().size() >= 256u * 1024u);
    EXPECT_TRUE(rom.info().regionCode == 4u);
}
