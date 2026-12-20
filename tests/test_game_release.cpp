#include "test_framework.h"
#include "core/megadrive/game_release.h"
#include "core/megadrive/embedded_rom.h"
#include "common/paths.h"
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;

namespace {
void writeFile(const std::filesystem::path& path, const std::string& contents) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(contents.data(), static_cast<std::streamsize>(contents.size()));
}
}

TEST(release_build_packaging_and_validation) {
    const auto dir = std::filesystem::temp_directory_path() / "retrotests_release";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    const std::string sha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    const std::string romPath = "C:\\roms\\Shinobi III.bin";
    const auto sourceExe = dir / "retrogame.exe";
    const auto cacheSource = dir / "cache" / (sha + ".mdc");
    writeFile(sourceExe, std::string(2048, 'E'));
    writeFile(cacheSource, std::string(512, 'C'));
    const std::vector<u8> romData(1024, 0xA5);

    const auto releaseDir = dir / "Release";
    writeFile(releaseDir / "game.ini", "romPath=legacy\n"); // must be removed
    std::string error;
    EXPECT_TRUE(writeReleaseBuild(sourceExe.string(), releaseDir.string(), romPath, sha, romData,
                                  cacheSource.string(), error));

    const auto exe = std::filesystem::path(toWide(releaseExePath(romPath, releaseDir.string())));
    EXPECT_TRUE(std::filesystem::exists(exe));
    EXPECT_EQ(std::filesystem::file_size(exe), 2048u + 1024u + 80u);
    EXPECT_TRUE(readEmbeddedRomHash(exe.string()) == sha);
    const EmbeddedRom embedded = readEmbeddedRom(exe.string());
    EXPECT_TRUE(embedded.present);
    EXPECT_TRUE(embedded.data == romData);
    EXPECT_TRUE(!std::filesystem::exists(releaseDir / "game.ini"));
    EXPECT_TRUE(std::filesystem::exists(releaseDir / "cache" / (sha + ".mdc")));
    EXPECT_TRUE(releaseBuildMatches(releaseDir.string(), romPath, sha));
    EXPECT_TRUE(!releaseBuildMatches(releaseDir.string(), romPath, std::string(64, 'f')));

    // No metadata is needed: detection uses the embedded hash even when the
    // external ROM path/name changes or game.ini is absent.
    EXPECT_TRUE(releaseBuildMatches(releaseDir.string(), "D:\\games\\renamed.bin", sha));

    std::filesystem::remove_all(dir, ec);
}
