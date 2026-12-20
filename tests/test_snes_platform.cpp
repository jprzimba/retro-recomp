#include "test_framework.h"
#include "common/controller_bindings.h"
#include "core/snes/embedded_rom.h"
#include "common/paths.h"
#include "core/snes/release.h"
#include "common/sha256.h"
#include "core/snes/cache.h"
#include "core/snes/game_id.h"
#include "core/snes/machine.h"
#include "core/snes/patches.h"
#include "core/snes/settings.h"
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;
using RetroRecomp::snes::kSnesCacheDirName;
using RetroRecomp::snes::kSnesCacheExtension;
using RetroRecomp::snes::kSnesCacheVersion;
using RetroRecomp::snes::snesCacheKey;

namespace {
void writeFile(const std::filesystem::path& path, const std::string& contents) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(contents.data(), static_cast<std::streamsize>(contents.size()));
}
} // namespace

TEST(snes_embedded_rom_trailer_roundtrip_is_distinct_from_mega_drive) {
    const auto dir = std::filesystem::temp_directory_path() / "snestests_embedded_rom";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    const auto host = dir / "snesgame.exe";
    const auto dest = dir / "Game.exe";
    std::vector<u8> hostBytes(4096);
    for (size_t i = 0; i < hostBytes.size(); ++i) hostBytes[i] = static_cast<u8>((i * 31) & 0xFF);
    std::vector<u8> romData(2048);
    for (size_t i = 0; i < romData.size(); ++i) romData[i] = static_cast<u8>((i * 11) & 0xFF);
    writeFile(host, std::string(hostBytes.begin(), hostBytes.end()));

    const std::string sha(64, 'b');
    std::string error;
    EXPECT_TRUE(appendEmbeddedSnesRom(host.string(), dest.string(), romData, sha, error));
    EXPECT_EQ(std::filesystem::file_size(dest), hostBytes.size() + romData.size() + 80u);
    EXPECT_TRUE(readEmbeddedSnesRomHash(dest.string()) == sha);

    const SnesEmbeddedRom rom = readEmbeddedSnesRom(dest.string());
    EXPECT_TRUE(rom.present);
    EXPECT_TRUE(rom.data == romData);
    EXPECT_TRUE(rom.sha256 == sha);

    std::vector<u8> copied(hostBytes.size());
    {
        std::ifstream f(dest, std::ios::binary);
        f.read(reinterpret_cast<char*>(copied.data()), static_cast<std::streamsize>(copied.size()));
    }
    EXPECT_TRUE(copied == hostBytes);

    EXPECT_FALSE(appendEmbeddedSnesRom(host.string(), dest.string(), {}, sha, error));

    // A file carrying the Mega Drive MDROM1 trailer must NOT read as a SNES
    // release: the two magics are distinct, so the pipelines can never
    // cross-read each other's executables.
    const auto mdStyle = dir / "md_style.exe";
    {
        std::ofstream f(mdStyle, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(hostBytes.data()),
                static_cast<std::streamsize>(hostBytes.size()));
        f.write(reinterpret_cast<const char*>(romData.data()),
                static_cast<std::streamsize>(romData.size()));
        const u64 size = romData.size();
        f.write(reinterpret_cast<const char*>(&size), sizeof(size));
        f.write(sha.data(), 64);
        const char mdMagic[8] = {'M', 'D', 'R', 'O', 'M', '1', '\0', '\0'};
        f.write(mdMagic, 8);
    }
    EXPECT_FALSE(readEmbeddedSnesRom(mdStyle.string()).present);
    EXPECT_TRUE(readEmbeddedSnesRomHash(mdStyle.string()).empty());

    std::filesystem::remove_all(dir, ec);
}

TEST(snes_release_build_uses_its_own_folder_and_cache) {
    const auto dir = std::filesystem::temp_directory_path() / "snestests_release";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    const std::string sha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    const std::string romPath = "C:\\roms\\Super Mario World (U) [!].smc";
    const auto sourceExe = dir / "snesgame.exe";
    const auto cacheSource = dir / "snes_cache" / (sha + ".snc");
    writeFile(sourceExe, std::string(2048, 'E'));
    writeFile(cacheSource, std::string(512, 'C'));
    const std::vector<u8> romData(1024, 0x5A);

    const auto releaseDir = dir / "ReleaseSNES";
    writeFile(releaseDir / "snes_game.ini", "romPath=legacy\n"); // must be removed
    std::string error;
    EXPECT_TRUE(writeSnesReleaseBuild(sourceExe.string(), releaseDir.string(), romPath, sha,
                                      romData, cacheSource.string(), error));

    const auto exe = std::filesystem::path(toWide(snesReleaseExePath(romPath, releaseDir.string())));
    EXPECT_TRUE(std::filesystem::exists(exe));
    EXPECT_EQ(std::filesystem::file_size(exe), 2048u + 1024u + 80u);
    EXPECT_TRUE(readEmbeddedSnesRomHash(exe.string()) == sha);
    const SnesEmbeddedRom embedded = readEmbeddedSnesRom(exe.string());
    EXPECT_TRUE(embedded.present);
    EXPECT_TRUE(embedded.data == romData);
    EXPECT_FALSE(std::filesystem::exists(releaseDir / "snes_game.ini"));
    EXPECT_TRUE(std::filesystem::exists(releaseDir / "snes_cache" / (sha + ".snc")));
    EXPECT_TRUE(snesReleaseBuildMatches(releaseDir.string(), romPath, sha));
    EXPECT_FALSE(snesReleaseBuildMatches(releaseDir.string(), romPath, std::string(64, 'f')));

    std::filesystem::remove_all(dir, ec);
}

TEST(snes_cache_key_carries_platform_guest_and_backend) {
    const std::string sha(64, 'a');
    const std::string key = snesCacheKey(sha, "cpu65c816-v1", "x64");
    EXPECT_TRUE(key.find("snes-") == 0);
    EXPECT_TRUE(key.find("cpu65c816-v1") != std::string::npos);
    EXPECT_TRUE(key.find("x64") != std::string::npos);
    EXPECT_TRUE(key.find("v1") != std::string::npos);
    EXPECT_TRUE(key.find(sha) != std::string::npos);
    EXPECT_TRUE(key != sha); // never ROM-hash-only, unlike the Mega Drive cache

    // Different guest state or host backend must produce a different key.
    EXPECT_TRUE(snesCacheKey(sha, "cpu65c816-v2", "x64") != key);
    EXPECT_TRUE(snesCacheKey(sha, "cpu65c816-v1", "arm64") != key);
    EXPECT_TRUE(snesCacheKey(sha, "cpu65c816-v1", "x64") ==
                snesCacheKey(sha, "cpu65c816-v1", "x64"));
    EXPECT_TRUE(kSnesCacheVersion == 3u);
    EXPECT_TRUE(std::string(kSnesCacheExtension) == ".snc");
    EXPECT_TRUE(std::string(kSnesCacheDirName) == "snes_cache");
}


TEST(snes_game_id_is_separate_and_identifies_smw) {
    const std::string smw = "0838e531fe22c077528febe14cb3ff7c492f1f5fa8de354192bdff7137c27f5b";
    EXPECT_TRUE(identifySnesGame(smw) == SnesGameId::SuperMarioWorld);
    EXPECT_TRUE(std::string(snesGameIdName(SnesGameId::SuperMarioWorld)) == "Super Mario World");
    EXPECT_TRUE(identifySnesGame("06d1c2b06b716052c5596aaa0c2e5632a027fee1a9a28439e509f813c30829a9") ==
                SnesGameId::ChronoTrigger);
    EXPECT_TRUE(identifySnesGame("a93ea87fc835c530b5135c5294433d15eef6dbf656144b387e89ac19cf864996") ==
                SnesGameId::ContraIII);
    EXPECT_TRUE(identifySnesGame("0ef6f4cce5a2273fa49fe1ce724e0048a8e39c91da6b00dbb693fe1ba909177d") ==
                SnesGameId::SuperCastlevaniaIV);
    EXPECT_TRUE(identifySnesGame("640acb63dae038ad6f0ae65e103416f5a1f84d4a37ddaeeab5046122def774d5") ==
                SnesGameId::SuperMetroid);
    EXPECT_TRUE(identifySnesGame(std::string(64, 'a')) == SnesGameId::Unknown);
    EXPECT_TRUE(std::string(snesGameIdName(SnesGameId::Unknown)) == "Unknown");
}

TEST(snes_settings_roundtrip_bindings_and_defaults) {
    const auto path = std::filesystem::temp_directory_path() / "snestests_settings.ini";
    std::error_code ec;
    std::filesystem::remove(path, ec);

    SnesSettings saved;
    saved.windowWidth = 1600;
    saved.windowHeight = 900;
    saved.windowMode = WindowMode::Borderless;
    saved.wideScreen = true;
    saved.fillWindow = true;
    saved.antiAliasing = AntiAliasing::SmoothSharp;
    saved.audioEnabled = false;
    saved.volume = 0.35f;
    saved.musicVolume = 40;
    saved.sfxVolume = 65;
    saved.applySfa2Patches = true;
    saved.highQualityAudio = true;
    saved.bassBoost = true;
    saved.playerBindings[0].keyboardVk[SnesPA_A] = 'J';
    saved.playerBindings[0].xinputMask[SnesPA_B] = 0x8000;
    saved.playerBindings[1].keyboardVk[SnesPA_Start] = 'P';
    saved.playerBindings[1].sonyMask[SnesPA_Select] = SonyPs;
    EXPECT_TRUE(saved.save(path.string()));

    SnesSettings loaded;
    EXPECT_TRUE(loaded.load(path.string()));
    EXPECT_EQ(loaded.windowWidth, 1600);
    EXPECT_EQ(loaded.windowHeight, 900);
    EXPECT_EQ(static_cast<int>(loaded.windowMode), static_cast<int>(WindowMode::Borderless));
    EXPECT_TRUE(loaded.wideScreen);
    EXPECT_TRUE(loaded.fillWindow);
    EXPECT_EQ(static_cast<int>(loaded.antiAliasing), static_cast<int>(AntiAliasing::SmoothSharp));
    EXPECT_TRUE(!loaded.audioEnabled);
    EXPECT_TRUE(loaded.volume > 0.34f && loaded.volume < 0.36f);
    EXPECT_EQ(loaded.musicVolume, 40);
    EXPECT_EQ(loaded.sfxVolume, 65);
    EXPECT_TRUE(loaded.applySfa2Patches);
    EXPECT_TRUE(loaded.highQualityAudio);
    EXPECT_TRUE(loaded.bassBoost);
    EXPECT_EQ(loaded.playerBindings[0].keyboardVk[SnesPA_A], static_cast<int>('J'));
    EXPECT_EQ(loaded.playerBindings[0].xinputMask[SnesPA_B], static_cast<u16>(0x8000));
    EXPECT_EQ(loaded.playerBindings[1].keyboardVk[SnesPA_Start], static_cast<int>('P'));
    EXPECT_EQ(loaded.playerBindings[1].sonyMask[SnesPA_Select], static_cast<u32>(SonyPs));
    // Unset actions keep SNES factory defaults, independent from Mega Drive.
    EXPECT_EQ(loaded.playerBindings[0].keyboardVk[SnesPA_Up], static_cast<int>(VK_UP));
    EXPECT_EQ(loaded.playerBindings[0].keyboardVk[SnesPA_B], static_cast<int>('Z'));
    EXPECT_EQ(loaded.playerBindings[1].keyboardVk[SnesPA_Down], static_cast<int>('S'));

    loaded.resetBindings();
    EXPECT_TRUE(loaded.playerBindings[0] == defaultSnesInputBindings());
    EXPECT_TRUE(loaded.playerBindings[1] == defaultSnesPlayer2InputBindings());
    EXPECT_EQ(snesPadMaskFromActions(1u << SnesPA_A), static_cast<u16>(0x0080));
    EXPECT_EQ(snesPadMaskFromActions(1u << SnesPA_B), static_cast<u16>(0x8000));
    EXPECT_EQ(snesPadMaskFromActions(1u << SnesPA_Start), static_cast<u16>(0x1000));
    EXPECT_EQ(snesPadMaskFromActions(1u << SnesPA_Select), static_cast<u16>(0x2000));
    // Physical-position defaults: SNES Y (run/shoot) = Square/Xbox X,
    // SNES B (jump) = Cross/Xbox A, SNES A (dash/spin) = Circle/Xbox B,
    // SNES X (top) = Triangle/Xbox Y.
    EXPECT_EQ(loaded.playerBindings[0].sonyMask[SnesPA_Y], static_cast<u32>(SonySquare));
    EXPECT_EQ(loaded.playerBindings[0].sonyMask[SnesPA_B], static_cast<u32>(SonyCross));
    EXPECT_EQ(loaded.playerBindings[0].sonyMask[SnesPA_A], static_cast<u32>(SonyCircle));
    EXPECT_EQ(loaded.playerBindings[0].sonyMask[SnesPA_X], static_cast<u32>(SonyTriangle));
    EXPECT_EQ(loaded.playerBindings[0].xinputMask[SnesPA_Y], static_cast<u16>(0x4000));
    EXPECT_EQ(loaded.playerBindings[0].xinputMask[SnesPA_B], static_cast<u16>(0x1000));

    // Legacy label-based factory bindings are migrated on load; customized
    // face bindings are preserved.
    {
        std::ofstream legacy(path, std::ios::trunc);
        legacy << "snesPadSonyA=" << SonyCross << "\n"
               << "snesPadSonyB=" << SonyCircle << "\n"
               << "snesPadSonyX=" << SonySquare << "\n"
               << "snesPadSonyY=" << SonyTriangle << "\n"
               << "snesPadXboxA=4096\nsnesPadXboxB=8192\n"
               << "snesPadXboxX=16384\nsnesPadXboxY=32768\n";
    }
    SnesSettings migrated;
    EXPECT_TRUE(migrated.load(path.string()));
    EXPECT_EQ(migrated.playerBindings[0].sonyMask[SnesPA_Y], static_cast<u32>(SonySquare));
    EXPECT_EQ(migrated.playerBindings[0].sonyMask[SnesPA_B], static_cast<u32>(SonyCross));
    EXPECT_EQ(migrated.playerBindings[0].sonyMask[SnesPA_A], static_cast<u32>(SonyCircle));
    EXPECT_EQ(migrated.playerBindings[0].sonyMask[SnesPA_X], static_cast<u32>(SonyTriangle));
    EXPECT_EQ(migrated.playerBindings[0].xinputMask[SnesPA_Y], static_cast<u16>(0x4000));
    EXPECT_EQ(migrated.playerBindings[0].xinputMask[SnesPA_B], static_cast<u16>(0x1000));
    {
        std::ofstream custom(path, std::ios::trunc);
        custom << "snesPadSonyA=" << SonyTriangle << "\n"
               << "snesPadSonyB=" << SonyCircle << "\n"
               << "snesPadSonyX=" << SonySquare << "\n"
               << "snesPadSonyY=" << SonyCross << "\n";
    }
    SnesSettings kept;
    EXPECT_TRUE(kept.load(path.string()));
    EXPECT_EQ(kept.playerBindings[0].sonyMask[SnesPA_A], static_cast<u32>(SonyTriangle));
    EXPECT_EQ(kept.playerBindings[0].sonyMask[SnesPA_Y], static_cast<u32>(SonyCross));
    std::filesystem::remove(path, ec);
}

TEST(snes_sfa2_patches_match_exact_usa_dump_only) {
    SnesRom rom;
    rom.sha256 = kSfa2UsaSha256;
    rom.data.assign(0x400000, 0xAA);
    EXPECT_TRUE(applySfa2Patches(rom));
    // Bank $C7 blank-gate nops, bulk-sample uploader selector, SPC receiver.
    EXPECT_EQ(rom.data[0x70222], static_cast<u8>(0xEA));
    EXPECT_EQ(rom.data[0x70229], static_cast<u8>(0xEA));
    EXPECT_EQ(rom.data[0x7022A], static_cast<u8>(0xAA));
    EXPECT_EQ(rom.data[0x7046C], static_cast<u8>(0xAA));
    EXPECT_EQ(rom.data[0x7046D], static_cast<u8>(0x03));
    EXPECT_EQ(rom.data[0x7046E], static_cast<u8>(0xAA));
    EXPECT_EQ(rom.data[0x70488], static_cast<u8>(0x4C));
    EXPECT_EQ(rom.data[0x70489], static_cast<u8>(0xEB));
    EXPECT_EQ(rom.data[0x7048A], static_cast<u8>(0x04));
    EXPECT_EQ(rom.data[0x704EB], static_cast<u8>(0xC2));
    EXPECT_EQ(rom.data[0x70598], static_cast<u8>(0xAA));
    EXPECT_EQ(rom.data[0x704CD], static_cast<u8>(0xAA)); // untouched table
    EXPECT_EQ(rom.data[0x72B12], static_cast<u8>(0xAA));
    EXPECT_EQ(rom.data[0x72B13], static_cast<u8>(0xEB));
    EXPECT_EQ(rom.data[0x72B1F], static_cast<u8>(0xD0));
    EXPECT_EQ(rom.data[0x72B7C], static_cast<u8>(0xAA));
    // Sodom (KATANA -> SODOM) fixes: life bar, select, VS and VS results.
    EXPECT_EQ(rom.data[0x88CD], static_cast<u8>(0x1D));
    EXPECT_EQ(rom.data[0xD692], static_cast<u8>(0x1D));
    EXPECT_EQ(rom.data[0x2262], static_cast<u8>(0x5C));
    EXPECT_EQ(rom.data[0x1AB8AD], static_cast<u8>(0x5E));

    // A different dump (even same size) is never patched.
    SnesRom other;
    other.sha256 = std::string(64, '0');
    other.data.assign(0x400000, 0xAA);
    EXPECT_FALSE(applySfa2Patches(other));
    EXPECT_EQ(other.data[0x70222], static_cast<u8>(0xAA));

    // The machine overlays the runtime copy only; the input ROM is untouched.
    SnesRom synthetic;
    synthetic.sha256 = kSfa2UsaSha256;
    synthetic.data.assign(0x400000, 0x00);
    synthetic.info.mapMode = SnesMapMode::LoRom;
    synthetic.info.valid = true;
    SnesMachine fixed;
    fixed.setApplySfa2Patches(true);
    EXPECT_TRUE(fixed.loadRom(synthetic));
    EXPECT_TRUE(fixed.sfa2PatchesActive());
    EXPECT_EQ(fixed.bus().rom()[0x70222], static_cast<u8>(0xEA));
    EXPECT_EQ(synthetic.data[0x70222], static_cast<u8>(0x00));
    SnesMachine regular;
    EXPECT_TRUE(regular.loadRom(synthetic));
    EXPECT_FALSE(regular.sfa2PatchesActive());
    EXPECT_EQ(regular.bus().rom()[0x70222], static_cast<u8>(0x00));
}

TEST(snes_extras_controller_profile_uses_snes_actions_and_both_pads) {
    EXPECT_TRUE(!controllerPlatformShowsSixButton(ControllerPlatform::Snes));
    EXPECT_TRUE(controllerPlatformShowsSixButton(ControllerPlatform::MegaDrive));
    EXPECT_TRUE(controllerDeviceShown(ControllerDevice::Keyboard));
    EXPECT_TRUE(controllerDeviceShown(ControllerDevice::Xbox));
    EXPECT_TRUE(controllerDeviceShown(ControllerDevice::PlayStation));
    const wchar_t* const* labels = controllerActionLabels(ControllerPlatform::Snes);
    EXPECT_TRUE(std::wcscmp(labels[4], L"A") == 0);
    EXPECT_TRUE(std::wcscmp(labels[5], L"B") == 0);
    EXPECT_TRUE(std::wcscmp(labels[6], L"X") == 0);
    EXPECT_TRUE(std::wcscmp(labels[7], L"Y") == 0);
    EXPECT_TRUE(std::wcscmp(labels[8], L"L") == 0);
    EXPECT_TRUE(std::wcscmp(labels[9], L"R") == 0);
    EXPECT_TRUE(std::wcscmp(labels[10], L"Start") == 0);
    EXPECT_TRUE(std::wcscmp(labels[11], L"Select") == 0);
    for (int i = 0; i < kControllerActionCapacity; ++i) {
        EXPECT_TRUE(std::wcscmp(labels[i], L"C") != 0);
        EXPECT_TRUE(std::wcscmp(labels[i], L"Mode") != 0);
    }
}
