#include "test_framework.h"
#include "test_util.h"
#include "common/paths.h"
#include <filesystem>
#include <fstream>
#include <cctype>

using namespace md;

TEST(rom_validation_synthetic) {
    std::vector<u8> data(0x400, 0);
    std::memcpy(data.data() + 0x100, "SEGA GENESIS    ", 16);
    data[0x100 + 0x10] = ' '; // not needed, just ensure header area is sane
    RomHeader header;
    std::string err;
    // Reset vector points into the image and stack pointer is in RAM.
    md::writeBE32(data.data() + 0, 0x00FF0000);
    md::writeBE32(data.data() + 4, 0x00000200);
    md::writeBE16(data.data() + 0x18E, computeRomChecksum(data));
    EXPECT_TRUE(validateRom(data, header, err));
    EXPECT_TRUE(header.valid);
    EXPECT_EQ(header.checksum, computeRomChecksum(data));

    std::vector<u8> bad(0x100, 0);
    EXPECT_FALSE(validateRom(bad, header, err));
}

TEST(rom_shinobi_iii_present) {
    std::string path = joinPath(findProjectRoot(), "Shinobi III.bin");
    if (!std::filesystem::exists(toWide(path))) {
        std::printf("  (Shinobi III.bin not present; ROM-specific test skipped)\n");
        return;
    }
    Rom rom;
    EXPECT_TRUE(rom.load(path));
    EXPECT_EQ(rom.size(), 1048576u);
    EXPECT_EQ(rom.sha256.size(), 64u);
    EXPECT_TRUE(rom.header.valid);
    EXPECT_EQ(rom.header.checksum, rom.checksumComputed);
    EXPECT_EQ(rom.read32(4), 0x00000320u);
    std::string both = rom.header.domesticName + " " + rom.header.internationalName;
    for (char& c : both) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    EXPECT_TRUE(both.find("shinobi") != std::string::npos);
}
