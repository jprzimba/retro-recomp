#include "test_framework.h"
#include "launcher/settings.h"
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
    saved.wideScreen = true;
    saved.antiAliasing = AntiAliasing::FxaaSmooth;
    saved.bloom = false;
    saved.crt = true;
    saved.sharpen = false;
    saved.musicVolume = 25;
    saved.sfxVolume = 75;
    saved.sixButton = false;
    EXPECT_TRUE(saved.save(path.string()));

    Settings loaded;
    EXPECT_TRUE(loaded.load(path.string()));
    EXPECT_EQ(loaded.windowWidth, kMinWindowWidth);
    EXPECT_EQ(loaded.windowHeight, kMinWindowHeight);
    EXPECT_TRUE(loaded.wideScreen);
    EXPECT_EQ(static_cast<int>(loaded.antiAliasing),
              static_cast<int>(AntiAliasing::FxaaSmooth));
    EXPECT_TRUE(!loaded.bloom);
    EXPECT_TRUE(loaded.crt);
    EXPECT_TRUE(!loaded.sharpen);
    EXPECT_EQ(loaded.musicVolume, 25);
    EXPECT_EQ(loaded.sfxVolume, 75);
    EXPECT_TRUE(!loaded.sixButton);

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
