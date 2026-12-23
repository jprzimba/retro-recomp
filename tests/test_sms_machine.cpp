#include "test_framework.h"
#include "common/paths.h"
#include "core/mastersystem/hardware/bus.h"
#include "core/mastersystem/machine.h"
#include "core/mastersystem/settings.h"
#include <filesystem>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::mastersystem;

namespace {

std::vector<u8> makeTinySmsRom() {
    std::vector<u8> rom(0x8000, 0);
    // DI ; LD SP,DFF0h ; LD A,01h ; OUT (3Eh),A ; JR -2
    const u8 program[] = { 0xF3, 0x31, 0xF0, 0xDF, 0x3E, 0x01, 0xD3, 0x3E, 0x18, 0xFE };
    std::memcpy(rom.data(), program, sizeof(program));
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

TEST(sms_bus_ram_mirror_and_io_ports) {
    SmsRom rom;
    EXPECT_TRUE(rom.loadFromMemory(makeTinySmsRom(), "tiny.sms"));
    SmsMachine machine;
    EXPECT_TRUE(machine.loadRom(std::move(rom)));
    machine.reset();

    // The 8 KiB work RAM is mirrored through $E000-$FFFF.
    machine.bus().write(0xC000, 0x5A);
    EXPECT_EQ(machine.bus().read(0xC000), 0x5Au);
    EXPECT_EQ(machine.bus().read(0xE000), 0x5Au);
    machine.bus().write(0xFFFF, 0x3C);
    EXPECT_EQ(machine.bus().read(0xDFFF), 0x3Cu);
    EXPECT_EQ(machine.bus().read(0xFFFF), 0x3Cu);

    // PSG port writes reach the PSG, VDP ports reach the VDP.
    machine.bus().out(0x7E, 0x80);
    machine.bus().out(0x7E, 0x00);
    machine.bus().out(0xBF, 0x00);
    machine.bus().out(0xBF, 0x80);
    machine.bus().out(0xBE, 0x77);
    EXPECT_EQ(machine.vdp().vram()[0x0000], 0x77u);

    // Digital pad bits are active-low on port $DC.
    machine.setButton(0, SmsBus::Button2, true);
    const u8 pad = machine.bus().in(0xDC);
    EXPECT_EQ(pad & 0x20u, 0u);
    EXPECT_EQ(pad & 0x10u, 0x10u);
    machine.setButton(0, SmsBus::Button2, false);
    EXPECT_EQ(machine.bus().in(0xDC) & 0x20u, 0x20u);
}

TEST(sms_bus_sega_mapper_banks_and_cart_ram) {
    // 64 KiB ROM with one distinct byte per 16 KiB bank.
    std::vector<u8> image(0x10000, 0);
    for (u32 bank = 0; bank < 4; ++bank) {
        for (u32 i = 0; i < 0x4000; ++i) {
            image[bank * 0x4000 + i] = static_cast<u8>(bank * 0x11);
        }
    }
    SmsRom rom;
    EXPECT_TRUE(rom.loadFromMemory(std::move(image), "mapper.sms"));
    SmsMachine machine;
    EXPECT_TRUE(machine.loadRom(std::move(rom)));
    machine.reset();

    EXPECT_EQ(machine.bus().read(0x0500), 0x00u); // bank 0
    EXPECT_EQ(machine.bus().read(0x4100), 0x11u); // bank 1
    EXPECT_EQ(machine.bus().read(0x8100), 0x22u); // bank 2

    machine.bus().write(0xFFFD, 0x03); // slot 0 -> bank 3
    EXPECT_EQ(machine.bus().read(0x0500), 0x33u);
    EXPECT_EQ(machine.bus().read(0x0100), 0x00u); // first 1 KiB stays bank 0
    machine.bus().write(0xFFFF, 0x00); // slot 2 -> bank 0
    EXPECT_EQ(machine.bus().read(0x8100), 0x00u);

    // Cartridge RAM in slot 2 when enabled by $FFFC bit 3.
    machine.bus().write(0xFFFC, 0x08);
    machine.bus().write(0x8100, 0x5A);
    EXPECT_EQ(machine.bus().read(0x8100), 0x5Au);
    EXPECT_TRUE(machine.bus().cartRamDirty());
    machine.bus().write(0xFFFC, 0x00);
    EXPECT_EQ(machine.bus().read(0x8100), 0x00u); // back to ROM bank 0
}

TEST(sms_bus_joypad_ports_and_vcounter) {
    SmsRom rom;
    EXPECT_TRUE(rom.loadFromMemory(makeTinySmsRom(), "tiny.sms"));
    SmsMachine machine;
    EXPECT_TRUE(machine.loadRom(std::move(rom)));
    machine.reset();

    // Active-low: pressing button 1 clears bit 4 on player 1's port only.
    machine.setButton(0, SmsBus::Button1, true);
    EXPECT_EQ(machine.bus().in(0xDC) & 0x10, 0x00u);
    EXPECT_EQ(machine.bus().in(0xDD) & 0x10, 0x10u);
    machine.setButton(0, SmsBus::Button1, false);
    EXPECT_EQ(machine.bus().in(0xDC) & 0x10, 0x10u);

    machine.setButton(1, SmsBus::ButtonUp, true);
    EXPECT_EQ(machine.bus().in(0xDD) & 0x01, 0x00u);
    machine.setButton(1, SmsBus::ButtonUp, false);

    // Port 7E reads back the VDP V counter (Sonic's boot wait loop).
    EXPECT_EQ(machine.bus().in(0x7E), static_cast<u32>(machine.vdp().vCounter()));
    EXPECT_EQ(machine.bus().in(0x7F), 0x00u); // H counter baseline
}

TEST(sms_settings_roundtrip_preserves_bindings) {
    const auto dir = std::filesystem::temp_directory_path() / "retrorecomp_sms_settings_test";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::string path = (dir / "settings.ini").string();

    SmsSettings settings;
    settings.playerBindings[0].keyboardVk[SmsPA_Button1] = 'K';
    settings.playerBindings[1].xinputMask[SmsPA_Button2] = 0x2000;
    settings.playerBindings[0].sonyMask[SmsPA_Pause] = SonyOptions;
    settings.musicVolume = 65;
    EXPECT_TRUE(settings.save(path));

    SmsSettings loaded;
    EXPECT_TRUE(loaded.load(path));
    EXPECT_EQ(loaded.playerBindings[0].keyboardVk[SmsPA_Button1], 'K');
    EXPECT_EQ(loaded.playerBindings[1].xinputMask[SmsPA_Button2], 0x2000);
    EXPECT_EQ(loaded.playerBindings[0].sonyMask[SmsPA_Pause], static_cast<u32>(SonyOptions));
    EXPECT_EQ(loaded.musicVolume, 65);

    // Defaults cover directions, both buttons and Pause on every device.
    const SmsInputBindings defaults = defaultSmsInputBindings();
    for (int i = 0; i < kSmsActionCount; ++i) {
        EXPECT_TRUE(defaults.keyboardVk[i] != 0);
        EXPECT_TRUE(defaults.xinputMask[i] != 0);
        EXPECT_TRUE(defaults.sonyMask[i] != 0);
    }
    std::filesystem::remove_all(dir, ec);
}

TEST(sms_machine_runs_tiny_rom) {
    SmsRom rom;
    EXPECT_TRUE(rom.loadFromMemory(makeTinySmsRom(), "tiny.sms"));
    SmsMachine machine;
    EXPECT_TRUE(machine.loadRom(std::move(rom)));
    for (int i = 0; i < 5; ++i) {
        machine.runFrame();
    }
    EXPECT_EQ(machine.frameCount(), 5u);
    // The program parks in JR -2 at $0009.
    EXPECT_TRUE(machine.cpu().pc() >= 0x0000 && machine.cpu().pc() <= 0x000B);
}

TEST(sms_real_sonic_boots_when_present) {
    SmsRom rom;
    if (!loadRealSonic(rom)) {
        return; // ROM not supplied in this checkout
    }
    SmsMachine machine;
    EXPECT_TRUE(machine.loadRom(std::move(rom)));
    for (int i = 0; i < 240; ++i) {
        machine.runFrame();
    }
    // The game must have left its boot/mapper setup and be executing ROM code.
    EXPECT_TRUE(machine.cpu().pc() != 0x0000);
    EXPECT_TRUE(machine.vdp().registers()[2] != 0 || machine.vdp().registers()[4] != 0);
    // It uploads graphics and turns the display on within the first 4 s.
    EXPECT_TRUE((machine.vdp().registers()[1] & 0x40) != 0);

    std::vector<u32> rgba;
    int w = 0, h = 0;
    machine.renderFrame(rgba, w, h);
    EXPECT_EQ(w, 256);
    EXPECT_EQ(h, 192);
    u32 nonBlack = 0;
    for (u32 pixel : rgba) {
        if ((pixel & 0x00FFFFFFu) != 0) {
            ++nonBlack;
        }
    }
    EXPECT_TRUE(nonBlack > 0);
}
