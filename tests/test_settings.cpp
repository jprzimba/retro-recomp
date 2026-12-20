#include "test_framework.h"
#include "launcher/settings.h"
#include "common/controller_bindings.h"
#include "common/sony_pad.h"
#include <windows.h>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace RetroRecomp;

TEST(settings_roundtrip_and_minimum_window) {
    const auto path = std::filesystem::temp_directory_path() / "retrotests_settings.ini";
    std::error_code ec;
    std::filesystem::remove(path, ec);

    Settings saved;
    saved.windowWidth = 800;   // Below the supported minimum: load must clamp.
    saved.windowHeight = 400;
    saved.windowMode = WindowMode::Borderless;
    saved.wideScreen = true;
    saved.antiAliasing = AntiAliasing::Fxaa;
    saved.graphicsProfile = GraphicsProfile::RtxRemastered;
    saved.dlssMode = DlssMode::Dlaa;
    saved.musicVolume = 25;
    saved.sfxVolume = 75;
    saved.applySfa2Patches = true;
    saved.sixButton = false;
    EXPECT_TRUE(saved.save(path.string()));

    Settings loaded;
    EXPECT_TRUE(loaded.load(path.string()));
    EXPECT_EQ(loaded.windowWidth, kMinWindowWidth);
    EXPECT_EQ(loaded.windowHeight, kMinWindowHeight);
    EXPECT_EQ(static_cast<int>(loaded.windowMode),
              static_cast<int>(WindowMode::Borderless));
    EXPECT_TRUE(loaded.wideScreen);
    EXPECT_EQ(static_cast<int>(loaded.antiAliasing),
              static_cast<int>(AntiAliasing::Fxaa));
    EXPECT_EQ(static_cast<int>(loaded.graphicsProfile),
              static_cast<int>(GraphicsProfile::RtxRemastered));
    EXPECT_EQ(static_cast<int>(loaded.dlssMode),
              static_cast<int>(DlssMode::Dlaa));
    EXPECT_EQ(loaded.musicVolume, 25);
    EXPECT_EQ(loaded.sfxVolume, 75);
    EXPECT_TRUE(loaded.applySfa2Patches);
    EXPECT_TRUE(!loaded.sixButton);

    std::filesystem::remove(path, ec);

    // Default is pixel-sharp (no anti-aliasing), and a legacy
    // antiAliasing=2 (the old FXAA+LINEAR value) now loads as the
    // bicubic SmoothSharp mode that replaced it.
    Settings fresh;
    EXPECT_EQ(static_cast<int>(fresh.antiAliasing), static_cast<int>(AntiAliasing::Off));
    EXPECT_EQ(static_cast<int>(fresh.graphicsProfile), static_cast<int>(GraphicsProfile::Classic));
    EXPECT_EQ(static_cast<int>(fresh.dlssMode), static_cast<int>(DlssMode::Auto));
    {
        std::ofstream f(path, std::ios::trunc);
        f << "antiAliasing=2\n";
    }
    Settings legacy;
    EXPECT_TRUE(legacy.load(path.string()));
    EXPECT_EQ(static_cast<int>(legacy.antiAliasing), static_cast<int>(AntiAliasing::SmoothSharp));
    std::filesystem::remove(path, ec);
}

TEST(settings_windowed_size_clamps_to_work_area) {
    // Default 1280x720 plus a typical 16x39 frame fits a 1080p work area.
    WindowClientSize fit = clampWindowedClientSize(1280, 720, 16, 39, 1920, 1040);
    EXPECT_EQ(fit.width, 1280);
    EXPECT_EQ(fit.height, 720);
    // A requested monitor-sized client area must still leave the caption and
    // borders on-screen (preserving 16:9) instead of looking fullscreen.
    fit = clampWindowedClientSize(1920, 1080, 16, 39, 1920, 1040);
    EXPECT_TRUE(fit.width + 16 <= 1920);
    EXPECT_TRUE(fit.height + 39 <= 1040);
    EXPECT_TRUE(fit.width > 1500 && fit.height > 800);
    const double aspect = static_cast<double>(fit.width) / static_cast<double>(fit.height);
    EXPECT_TRUE(aspect > 1.70 && aspect < 1.85);
    // Already-oversized requests shrink to the work area exactly.
    fit = clampWindowedClientSize(3840, 2160, 16, 39, 1920, 1040);
    EXPECT_TRUE(fit.width + 16 <= 1920);
    EXPECT_TRUE(fit.height + 39 <= 1040);
}

TEST(settings_bindings_roundtrip_and_reset) {
    const auto path = std::filesystem::temp_directory_path() / "retrotests_settings_bindings.ini";
    std::error_code ec;
    std::filesystem::remove(path, ec);

    Settings saved;
    saved.playerBindings[0].keyboardVk[PA_A] = 'J';
    saved.playerBindings[0].keyboardVk[PA_X] = 'K';
    saved.playerBindings[0].xinputMask[PA_B] = 0x8000;    // Xbox Y button -> B
    saved.playerBindings[0].xinputMask[PA_Mode] = 0x0020; // Back -> Mode
    saved.playerBindings[0].sonyMask[PA_A] = SonySquare;
    saved.playerBindings[0].sonyMask[PA_Start] = SonyPs;
    // Player 2 has independent bindings.
    saved.playerBindings[1].keyboardVk[PA_A] = '1';
    saved.playerBindings[1].keyboardVk[PA_B] = '2';
    saved.playerBindings[1].xinputMask[PA_C] = 0x4000; // Xbox X button -> C
    saved.playerBindings[1].sonyMask[PA_C] = SonyTriangle;
    EXPECT_TRUE(saved.save(path.string()));

    Settings loaded;
    EXPECT_TRUE(loaded.load(path.string()));
    EXPECT_EQ(loaded.playerBindings[0].keyboardVk[PA_A], static_cast<int>('J'));
    EXPECT_EQ(loaded.playerBindings[0].keyboardVk[PA_X], static_cast<int>('K'));
    EXPECT_EQ(loaded.playerBindings[0].xinputMask[PA_B], static_cast<u16>(0x8000));
    EXPECT_EQ(loaded.playerBindings[0].xinputMask[PA_Mode], static_cast<u16>(0x0020));
    EXPECT_EQ(loaded.playerBindings[0].sonyMask[PA_A], static_cast<u32>(SonySquare));
    EXPECT_EQ(loaded.playerBindings[0].sonyMask[PA_Start], static_cast<u32>(SonyPs));
    EXPECT_EQ(loaded.playerBindings[1].keyboardVk[PA_A], static_cast<int>('1'));
    EXPECT_EQ(loaded.playerBindings[1].keyboardVk[PA_B], static_cast<int>('2'));
    EXPECT_EQ(loaded.playerBindings[1].xinputMask[PA_C], static_cast<u16>(0x4000));
    EXPECT_EQ(loaded.playerBindings[1].sonyMask[PA_C], static_cast<u32>(SonyTriangle));
    // Untouched actions keep their defaults.
    EXPECT_EQ(loaded.playerBindings[0].keyboardVk[PA_Up], static_cast<int>(VK_UP));
    EXPECT_EQ(loaded.playerBindings[0].sonyMask[PA_B], static_cast<u32>(SonyCircle));
    EXPECT_EQ(loaded.playerBindings[1].keyboardVk[PA_Up], static_cast<int>('W'));
    EXPECT_EQ(loaded.playerBindings[1].keyboardVk[PA_Start], static_cast<int>(VK_SPACE));

    loaded.resetBindings();
    EXPECT_TRUE(loaded.playerBindings[0] == defaultInputBindings());
    EXPECT_TRUE(loaded.playerBindings[1] == defaultPlayer2InputBindings());

    std::filesystem::remove(path, ec);
}

TEST(settings_legacy_bindings_load_player2_defaults) {
    // A settings.ini written before Player 2 existed (legacy Player 1
    // keys only) must still load, with factory Player 2 bindings.
    const auto path = std::filesystem::temp_directory_path() / "retrotests_settings_legacy.ini";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    {
        std::ofstream f(path, std::ios::trunc);
        f << "keyA=74\n";       // Player 1: 'J' key -> A
        f << "padSonyB=2\n";    // Player 1: Sony bit 1 -> B
    }
    Settings loaded;
    EXPECT_TRUE(loaded.load(path.string()));
    EXPECT_EQ(loaded.playerBindings[0].keyboardVk[PA_A], static_cast<int>('J'));
    EXPECT_EQ(loaded.playerBindings[0].sonyMask[PA_B], 2);
    EXPECT_TRUE(loaded.playerBindings[1] == defaultPlayer2InputBindings());
    std::filesystem::remove(path, ec);

    // The factory keyboard sets are disjoint, so both players can
    // share one keyboard without a key driving both pads.
    const InputBindings p1 = defaultInputBindings();
    const InputBindings p2 = defaultPlayer2InputBindings();
    for (int i = 0; i < PA_Count; ++i) {
        if (p1.keyboardVk[i] == 0) continue;
        for (int j = 0; j < PA_Count; ++j)
            EXPECT_TRUE(p2.keyboardVk[j] != p1.keyboardVk[i]);
    }
}

TEST(settings_never_write_last_rom_path) {
    const auto path = std::filesystem::temp_directory_path() / "retrotests_settings_release.ini";
    std::error_code ec;
    std::filesystem::remove(path, ec);

    Settings settings;
    EXPECT_TRUE(settings.save(path.string()));
    {
        std::ifstream f(path, std::ios::binary);
        const std::string content((std::istreambuf_iterator<char>(f)),
                                  std::istreambuf_iterator<char>());
        EXPECT_TRUE(content.find("lastRomPath=") == std::string::npos);
        EXPECT_TRUE(content.find("windowWidth=") != std::string::npos);
    }

    std::filesystem::remove(path, ec);
}


TEST(settings_snes_bindings_are_separate_from_megadrive) {
    const auto path = std::filesystem::temp_directory_path() / "retrotests_settings_snes.ini";
    std::error_code ec;
    std::filesystem::remove(path, ec);

    Settings saved;
    // Mega Drive and SNES bindings must not alias each other.
    saved.playerBindings[0].keyboardVk[PA_A] = 'J';
    saved.snesPlayerBindings[0].keyboardVk[snes::SnesPA_A] = 'K';
    saved.snesPlayerBindings[1].keyboardVk[snes::SnesPA_Start] = 'P';
    EXPECT_TRUE(saved.save(path.string()));

    Settings loaded;
    EXPECT_TRUE(loaded.load(path.string()));
    EXPECT_EQ(loaded.playerBindings[0].keyboardVk[PA_A], static_cast<int>('J'));
    EXPECT_EQ(loaded.snesPlayerBindings[0].keyboardVk[snes::SnesPA_A], static_cast<int>('K'));
    EXPECT_EQ(loaded.snesPlayerBindings[1].keyboardVk[snes::SnesPA_Start], static_cast<int>('P'));
    // Untouched SNES action keeps its own default; MD default is unchanged.
    EXPECT_EQ(loaded.snesPlayerBindings[0].keyboardVk[snes::SnesPA_B], static_cast<int>('Z'));
    EXPECT_EQ(loaded.playerBindings[0].keyboardVk[PA_B], static_cast<int>('X'));
    loaded.resetSnesBindings();
    EXPECT_TRUE(loaded.snesPlayerBindings[0] == snes::defaultSnesInputBindings());
    EXPECT_EQ(loaded.playerBindings[0].keyboardVk[PA_A], static_cast<int>('J'));

    // The launcher's shared settings loader migrates untouched legacy SNES
    // label-based face bindings and leaves custom ones intact.
    {
        std::ofstream legacy(path, std::ios::trunc);
        legacy << "snesPadSonyA=" << SonyCross << "\n"
               << "snesPadSonyB=" << SonyCircle << "\n"
               << "snesPadSonyX=" << SonySquare << "\n"
               << "snesPadSonyY=" << SonyTriangle << "\n";
    }
    Settings migrated;
    EXPECT_TRUE(migrated.load(path.string()));
    EXPECT_EQ(migrated.snesPlayerBindings[0].sonyMask[snes::SnesPA_Y], static_cast<u32>(SonySquare));
    EXPECT_EQ(migrated.snesPlayerBindings[0].sonyMask[snes::SnesPA_B], static_cast<u32>(SonyCross));
    EXPECT_EQ(migrated.snesPlayerBindings[0].sonyMask[snes::SnesPA_A], static_cast<u32>(SonyCircle));
    EXPECT_EQ(migrated.snesPlayerBindings[0].sonyMask[snes::SnesPA_X], static_cast<u32>(SonyTriangle));
    {
        std::ofstream custom(path, std::ios::trunc);
        custom << "snesPadSonyA=" << SonyTriangle << "\n"
               << "snesPadSonyB=" << SonyCircle << "\n"
               << "snesPadSonyX=" << SonySquare << "\n"
               << "snesPadSonyY=" << SonyCross << "\n";
    }
    Settings kept;
    EXPECT_TRUE(kept.load(path.string()));
    EXPECT_EQ(kept.snesPlayerBindings[0].sonyMask[snes::SnesPA_A], static_cast<u32>(SonyTriangle));
    EXPECT_EQ(kept.snesPlayerBindings[0].sonyMask[snes::SnesPA_Y], static_cast<u32>(SonyCross));
    std::filesystem::remove(path, ec);
}

TEST(controller_bindings_editor_is_platform_aware_and_keeps_both_pads) {
    EXPECT_EQ(controllerActionCount(ControllerPlatform::MegaDrive), 12);
    EXPECT_EQ(controllerActionCount(ControllerPlatform::Snes), 12);
    EXPECT_EQ(controllerActionCount(ControllerPlatform::Psx), 16);
    for (const ControllerPlatform platform : {ControllerPlatform::MegaDrive, ControllerPlatform::Snes, ControllerPlatform::Psx}) {
        // Keyboard, Xbox and PlayStation bindings are always shown for both
        // platforms; only the guest action labels differ.
        EXPECT_TRUE(controllerDeviceShown(ControllerDevice::Keyboard));
        EXPECT_TRUE(controllerDeviceShown(ControllerDevice::Xbox));
        EXPECT_TRUE(controllerDeviceShown(ControllerDevice::PlayStation));
        const wchar_t* const* labels = controllerActionLabels(platform);
        EXPECT_TRUE(labels != nullptr);
        EXPECT_TRUE(labels[0] != nullptr);
    }
    const wchar_t* const* md = controllerActionLabels(ControllerPlatform::MegaDrive);
    const wchar_t* const* snes = controllerActionLabels(ControllerPlatform::Snes);
    EXPECT_TRUE(std::wcscmp(md[4], L"B") == 0);
    EXPECT_TRUE(std::wcscmp(md[5], L"C") == 0);
    EXPECT_TRUE(std::wcscmp(md[11], L"Mode") == 0);
    EXPECT_TRUE(std::wcscmp(snes[4], L"A") == 0);
    EXPECT_TRUE(std::wcscmp(snes[8], L"L") == 0);
    EXPECT_TRUE(std::wcscmp(snes[9], L"R") == 0);
    EXPECT_TRUE(std::wcscmp(snes[10], L"Start") == 0);
    EXPECT_TRUE(std::wcscmp(snes[11], L"Select") == 0);
    const wchar_t* const* psx = controllerActionLabels(ControllerPlatform::Psx);
    EXPECT_TRUE(std::wcscmp(psx[4], L"Triangle") == 0);
    EXPECT_TRUE(std::wcscmp(psx[5], L"Circle") == 0);
    EXPECT_TRUE(std::wcscmp(psx[6], L"Cross") == 0);
    EXPECT_TRUE(std::wcscmp(psx[7], L"Square") == 0);
    EXPECT_TRUE(std::wcscmp(psx[9], L"L2") == 0);
    EXPECT_TRUE(std::wcscmp(psx[13], L"R3") == 0);
    EXPECT_TRUE(std::wcscmp(psx[14], L"Start") == 0);
    EXPECT_TRUE(std::wcscmp(psx[15], L"Select") == 0);
    // Mega Drive-only actions must never leak into the SNES list and
    // SNES-only L/R/Select must never leak into the Mega Drive list.
    for (int i = 0; i < kControllerActionCapacity; ++i) {
        EXPECT_TRUE(std::wcscmp(snes[i], L"C") != 0);
        EXPECT_TRUE(std::wcscmp(snes[i], L"Mode") != 0);
        EXPECT_TRUE(std::wcscmp(md[i], L"L") != 0);
        EXPECT_TRUE(std::wcscmp(md[i], L"R") != 0);
        EXPECT_TRUE(std::wcscmp(md[i], L"Select") != 0);
    }
    EXPECT_TRUE(controllerPlatformShowsSixButton(ControllerPlatform::MegaDrive));
    EXPECT_TRUE(!controllerPlatformShowsSixButton(ControllerPlatform::Snes));
    EXPECT_TRUE(!controllerPlatformShowsSixButton(ControllerPlatform::Psx));
}
