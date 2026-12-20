#include "test_framework.h"
#include "common/paths.h"
#include "core/psx/embedded_rom.h"
#include "core/psx/release.h"
#include "core/psx/input.h"
#include "core/psx/recompiler/jit.h"
#include "core/psx/settings.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::psx;

TEST(psx_release_trailer_roundtrip) {
    const auto dir = std::filesystem::temp_directory_path() / "retrorecomp_psx_release_test";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::string sourceExe = (dir / "dummy_game.exe").string();
    const std::string discFile = (dir / "dummy.bin").string();
    const std::string releaseExe = (dir / "packaged.exe").string();
    {
        std::ofstream f(sourceExe, std::ios::binary | std::ios::trunc);
        f << "MZ-dummy-game-host-payload";
    }
    std::vector<u8> disc(2352u * 20u);
    for (size_t i = 0; i < disc.size(); ++i) {
        disc[i] = static_cast<u8>((i * 37u) & 0xFFu);
    }
    {
        std::ofstream f(discFile, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char *>(disc.data()), static_cast<std::streamsize>(disc.size()));
    }
    const std::string sha = "a1b2c3d4e5f60718293a4b5c6d7e8f90123456789abcdef0123456789abcdef0";
    std::string error;
    EXPECT_TRUE(appendEmbeddedPsxDisc(sourceExe, releaseExe, discFile, sha, error));
    EXPECT_TRUE(readEmbeddedPsxDiscHash(releaseExe) == sha);
    const PsxEmbeddedDisc embedded = readEmbeddedPsxDisc(releaseExe);
    EXPECT_TRUE(embedded.present);
    EXPECT_TRUE(embedded.sha256 == sha);
    EXPECT_EQ(embedded.data.size(), disc.size());
    EXPECT_TRUE(embedded.data == disc);
    std::filesystem::remove_all(dir, ec);
}

TEST(psx_settings_roundtrip_preserves_bindings_and_bios_path) {
    const auto dir = std::filesystem::temp_directory_path() / "retrorecomp_psx_settings_test";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::string path = (dir / "settings.ini").string();

    PsxSettings settings;
    settings.biosPath = "C:/bios/SCPH1001.BIN";
    settings.playerBindings[0].keyboardVk[psx::PsxPA_Cross] = 'K';
    settings.playerBindings[1].xinputMask[psx::PsxPA_L2] = 0x0400;
    settings.playerBindings[0].sonyMask[psx::PsxPA_R3] = SonyR3;
    settings.musicVolume = 70;
    EXPECT_TRUE(settings.save(path));

    PsxSettings loaded;
    EXPECT_TRUE(loaded.load(path));
    EXPECT_TRUE(loaded.biosPath == settings.biosPath);
    EXPECT_EQ(loaded.playerBindings[0].keyboardVk[psx::PsxPA_Cross], 'K');
    EXPECT_EQ(loaded.playerBindings[1].xinputMask[psx::PsxPA_L2], 0x0400);
    EXPECT_EQ(loaded.playerBindings[0].sonyMask[psx::PsxPA_R3], static_cast<u32>(SonyR3));
    EXPECT_EQ(loaded.musicVolume, 70);

    // Default PS1 bindings cover every digital pad button exactly once.
    const PsxInputBindings defaults = defaultPsxInputBindings();
    std::set<u8> buttons;
    for (int i = 0; i < psx::kPsxActionCount; ++i) {
        buttons.insert(kPsxActionButtonIndex[i]);
        EXPECT_TRUE(defaults.keyboardVk[i] != 0 || i == psx::PsxPA_L3 || i == psx::PsxPA_R3);
        EXPECT_TRUE(defaults.sonyMask[i] != 0);
    }
    EXPECT_EQ(buttons.size(), 16u);
    std::filesystem::remove_all(dir, ec);
}

TEST(psx_release_build_packages_embedded_disc_cache_and_readme) {
    const auto dir = std::filesystem::temp_directory_path() / "retrorecomp_psx_package_test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const std::string sourceExe = (dir / "source.exe").string();
    const std::string discFile = (dir / "TestDisc.bin").string();
    const std::string releaseDir = (dir / "ReleasePSX").string();
    const std::string cacheDir = (dir / "psx_cache").string();
    {
        std::ofstream f(sourceExe, std::ios::binary | std::ios::trunc);
        f << "dummy-host";
    }
    const std::vector<u8> bytes(2352u * 20u, 0x5A);
    {
        std::ofstream f(discFile, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    const std::string sha = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
    PsxDisc disc;
    disc.path = discFile;
    disc.imagePath = discFile;
    disc.sha256 = sha;
    disc.info.fileSize = bytes.size();
    disc.info.valid = true;
    std::string cachePath, error;
    EXPECT_TRUE(writeInitialPsxCache(disc, cacheDir, cachePath, error));
    EXPECT_TRUE(std::filesystem::exists(std::filesystem::path(cachePath)));
    EXPECT_TRUE(writePsxReleaseBuild(sourceExe, releaseDir, discFile, disc, cachePath, error));
    EXPECT_TRUE(psxReleaseBuildMatches(releaseDir, discFile, sha));
    const std::string exe = psxReleaseExePath(discFile, releaseDir);
    EXPECT_TRUE(std::filesystem::exists(std::filesystem::path(exe)));
    EXPECT_TRUE(readEmbeddedPsxDiscHash(exe) == sha);
    EXPECT_TRUE(std::filesystem::exists(std::filesystem::path(releaseDir) / "README.txt"));
    std::filesystem::remove_all(dir, ec);
}

TEST(psx_progress_callbacks_report_bytes) {
    const auto dir = std::filesystem::temp_directory_path() / "retrorecomp_psx_progress_test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const std::string imagePath = (dir / "image.bin").string();
    const std::string sourceExe = (dir / "source.exe").string();
    const std::string packedExe = (dir / "packed.exe").string();
    {
        std::ofstream f(imagePath, std::ios::binary | std::ios::trunc);
        std::vector<char> chunk(256 * 1024, static_cast<char>(0x5A));
        for (int i = 0; i < 10; ++i) {
            f.write(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        }
    }
    {
        std::ofstream f(sourceExe, std::ios::binary | std::ios::trunc);
        f << "dummy-host";
    }
    u64 lastDone = 0, lastTotal = 0;
    u64 calls = 0;
    bool monotonic = true;
    const std::string hash = psxDiscSha256ForPath(imagePath, [&](u64 done, u64 total) {
        if (calls > 0 && done < lastDone) {
            monotonic = false;
        }
        lastDone = done;
        lastTotal = total;
        ++calls;
    });
    EXPECT_EQ(hash.size(), static_cast<size_t>(64));
    EXPECT_TRUE(calls >= 3);
    EXPECT_TRUE(monotonic);
    EXPECT_EQ(lastDone, lastTotal);
    EXPECT_EQ(lastTotal, static_cast<u64>(10 * 256 * 1024));

    calls = 0;
    lastDone = 0;
    lastTotal = 0;
    std::string error;
    EXPECT_TRUE(appendEmbeddedPsxDisc(sourceExe, packedExe, imagePath, hash, error, [&](u64 done, u64 total) {
        lastDone = done;
        lastTotal = total;
        ++calls;
    }));
    EXPECT_TRUE(calls >= 2);
    EXPECT_EQ(lastDone, lastTotal);
    EXPECT_TRUE(lastTotal > static_cast<u64>(10 * 256 * 1024));
    std::filesystem::remove_all(dir, ec);
}

TEST(psx_cache_key_is_platform_and_state_versioned) {
    const std::string key = psxCacheKey("deadbeef");
    EXPECT_TRUE(key.find("psx-") == 0);
    EXPECT_TRUE(key.find("mips-r3000a-v1") != std::string::npos);
    EXPECT_TRUE(key.find("x64") != std::string::npos);
    EXPECT_TRUE(key.find("deadbeef") != std::string::npos);
    EXPECT_EQ(kPsxCpuStateLayout != nullptr, 1);
}
