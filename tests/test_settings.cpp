#include "test_framework.h"
#include "launcher/settings.h"
#include "runtime/sony_pad.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace md;

TEST(settings_roundtrip_and_minimum_window) {
    const auto path = std::filesystem::temp_directory_path() / "mdtests_settings.ini";
    std::error_code ec;
    std::filesystem::remove(path, ec);

    Settings saved;
    saved.windowWidth = 800;   // Below the supported minimum: load must clamp.
    saved.windowHeight = 400;
    saved.windowMode = WindowMode::Borderless;
    saved.wideScreen = true;
    saved.antiAliasing = AntiAliasing::Fxaa;
    saved.musicVolume = 25;
    saved.sfxVolume = 75;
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
    EXPECT_EQ(loaded.musicVolume, 25);
    EXPECT_EQ(loaded.sfxVolume, 75);
    EXPECT_TRUE(!loaded.sixButton);

    std::filesystem::remove(path, ec);

    // Default is pixel-sharp (no anti-aliasing), and a legacy
    // antiAliasing=2 (the old FXAA+LINEAR value) now loads as the
    // bicubic SmoothSharp mode that replaced it.
    Settings fresh;
    EXPECT_EQ(static_cast<int>(fresh.antiAliasing), static_cast<int>(AntiAliasing::Off));
    {
        std::ofstream f(path, std::ios::trunc);
        f << "antiAliasing=2\n";
    }
    Settings legacy;
    EXPECT_TRUE(legacy.load(path.string()));
    EXPECT_EQ(static_cast<int>(legacy.antiAliasing), static_cast<int>(AntiAliasing::SmoothSharp));
    std::filesystem::remove(path, ec);
}

TEST(settings_bindings_roundtrip_and_reset) {
    const auto path = std::filesystem::temp_directory_path() / "mdtests_settings_bindings.ini";
    std::error_code ec;
    std::filesystem::remove(path, ec);

    Settings saved;
    saved.bindings.keyboardVk[PA_A] = 'J';
    saved.bindings.keyboardVk[PA_X] = 'K';
    saved.bindings.xinputMask[PA_B] = 0x8000;    // Xbox Y button -> B
    saved.bindings.xinputMask[PA_Mode] = 0x0020; // Back -> Mode
    saved.bindings.sonyMask[PA_A] = SonySquare;
    saved.bindings.sonyMask[PA_Start] = SonyPs;
    EXPECT_TRUE(saved.save(path.string()));

    Settings loaded;
    EXPECT_TRUE(loaded.load(path.string()));
    EXPECT_EQ(loaded.bindings.keyboardVk[PA_A], static_cast<int>('J'));
    EXPECT_EQ(loaded.bindings.keyboardVk[PA_X], static_cast<int>('K'));
    EXPECT_EQ(loaded.bindings.xinputMask[PA_B], static_cast<u16>(0x8000));
    EXPECT_EQ(loaded.bindings.xinputMask[PA_Mode], static_cast<u16>(0x0020));
    EXPECT_EQ(loaded.bindings.sonyMask[PA_A], static_cast<u32>(SonySquare));
    EXPECT_EQ(loaded.bindings.sonyMask[PA_Start], static_cast<u32>(SonyPs));
    // Untouched actions keep their defaults.
    EXPECT_EQ(loaded.bindings.keyboardVk[PA_Up], static_cast<int>(VK_UP));
    EXPECT_EQ(loaded.bindings.sonyMask[PA_B], static_cast<u32>(SonyCircle));

    loaded.resetBindings();
    EXPECT_TRUE(loaded.bindings == defaultInputBindings());

    std::filesystem::remove(path, ec);
}

TEST(settings_never_write_last_rom_path) {
    const auto path = std::filesystem::temp_directory_path() / "mdtests_settings_release.ini";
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
