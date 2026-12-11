#include "test_framework.h"
#include "test_util.h"
#include "common/paths.h"
#include "common/game_id.h"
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

TEST(game_identity_is_keyed_on_sha256) {
    // Per-game behaviour (native mods, quirks) is gated on the ROM hash so a
    // renamed file still gets the right treatment and unknown ROMs never get
    // hooks meant for another game.
    EXPECT_TRUE(identifyGame("e0c50ed80fa1b75325344c2260a26841936d077e2ae1689c2522e3cc484739e3") ==
                GameId::ShinobiIII);
    EXPECT_TRUE(identifyGame("1b7f6635bd713f37f3c2f44f302b872c2e3c5f56e63637918dad4637146900fd") ==
                GameId::Sonic1);
    EXPECT_TRUE(identifyGame("07329f4561044a504923eb0742894485c61fc42ebb0891eebff247ca2e086d61") ==
                GameId::Sonic2);
    EXPECT_TRUE(identifyGame("d6404843c5ba32486f4c8c744acb7e1932069376960d886b1de37969787d3f9c") ==
                GameId::Sonic3);
    EXPECT_TRUE(identifyGame("6e12e6b33c26ebfcd0be433251d21cf6284eafe9f71b027bda3767ae59affec1") ==
                GameId::SonicKnuckles);
    EXPECT_TRUE(identifyGame("75613dde5ae0cc9d16ed5110c3e353bf73f1fabc5656af6165deecd93585df4b") ==
                GameId::GoldenAxe);
    EXPECT_TRUE(identifyGame("5fb310a3b4f25121d4340ad9e7d1ca8a305032d74a6a14b151d6911e41dd1005") ==
                GameId::GoldenAxe2);
    // Case-insensitive (ROM headers/tools may print uppercase).
    EXPECT_TRUE(identifyGame("E0C50ED80FA1B75325344C2260A26841936D077E2AE1689C2522E3CC484739E3") ==
                GameId::ShinobiIII);
    EXPECT_TRUE(identifyGame(std::string(64, '0')) == GameId::Unknown);
    EXPECT_TRUE(std::string(gameIdName(GameId::Sonic1)) == "Sonic the Hedgehog");
    EXPECT_TRUE(std::string(gameIdName(GameId::Sonic2)) == "Sonic the Hedgehog 2");
    EXPECT_TRUE(std::string(gameIdName(GameId::Sonic3)) == "Sonic the Hedgehog 3");
    EXPECT_TRUE(std::string(gameIdName(GameId::SonicKnuckles)) == "Sonic & Knuckles");
    EXPECT_TRUE(std::string(gameIdName(GameId::GoldenAxe2)) == "Golden Axe II");
}