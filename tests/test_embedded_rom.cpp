#include "test_framework.h"
#include "core/megadrive/embedded_rom.h"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;

TEST(embedded_rom_trailer_roundtrip) {
    const auto dir = std::filesystem::temp_directory_path() / "retrotests_embedded_rom";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    const auto host = dir / "retrogame.exe";
    const auto dest = dir / "Game.exe";
    std::vector<u8> hostBytes(4096);
    for (size_t i = 0; i < hostBytes.size(); ++i)
        hostBytes[i] = static_cast<u8>((i * 29) & 0xFF);
    std::vector<u8> romData(2048);
    for (size_t i = 0; i < romData.size(); ++i)
        romData[i] = static_cast<u8>((i * 7) & 0xFF);
    {
        std::ofstream f(host, std::ios::binary);
        f.write(reinterpret_cast<const char*>(hostBytes.data()),
                static_cast<std::streamsize>(hostBytes.size()));
    }

    const std::string sha(64, 'a');
    std::string error;
    EXPECT_TRUE(appendEmbeddedRom(host.string(), dest.string(), romData, sha, error));
    EXPECT_EQ(std::filesystem::file_size(dest), hostBytes.size() + romData.size() + 80u);
    EXPECT_TRUE(readEmbeddedRomHash(dest.string()) == sha);

    const EmbeddedRom rom = readEmbeddedRom(dest.string());
    EXPECT_TRUE(rom.present);
    EXPECT_TRUE(rom.data == romData);
    EXPECT_TRUE(rom.sha256 == sha);

    std::vector<u8> copied(hostBytes.size());
    {
        std::ifstream f(dest, std::ios::binary);
        f.read(reinterpret_cast<char*>(copied.data()), static_cast<std::streamsize>(copied.size()));
    }
    EXPECT_TRUE(copied == hostBytes);
    EXPECT_TRUE(readEmbeddedRom(host.string()).present == false);

    EXPECT_TRUE(!appendEmbeddedRom(host.string(), dest.string(), {}, sha, error));

    std::filesystem::remove_all(dir, ec);
}

TEST(mega_drive_embedded_rom_ignores_snes_trailer) {
    // The SNES core ships its own SNESROM1 trailer; the Mega Drive reader
    // must treat such a file as "no embedded ROM" instead of misreading it.
    const auto dir = std::filesystem::temp_directory_path() / "retrotests_embedded_snes_trailer";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    const auto file = dir / "snes_style.exe";
    const std::vector<u8> romData(1024, 0x3C);
    const std::string sha(64, 'c');
    {
        std::ofstream f(file, std::ios::binary | std::ios::trunc);
        const std::string host(4096, 'E');
        f.write(host.data(), static_cast<std::streamsize>(host.size()));
        f.write(reinterpret_cast<const char*>(romData.data()),
                static_cast<std::streamsize>(romData.size()));
        const u64 size = romData.size();
        f.write(reinterpret_cast<const char*>(&size), sizeof(size));
        f.write(sha.data(), 64);
        const char snesMagic[8] = {'S', 'N', 'E', 'S', 'R', 'O', 'M', '1'};
        f.write(snesMagic, 8);
    }
    EXPECT_TRUE(readEmbeddedRomHash(file.string()).empty());
    EXPECT_FALSE(readEmbeddedRom(file.string()).present);

    std::filesystem::remove_all(dir, ec);
}
