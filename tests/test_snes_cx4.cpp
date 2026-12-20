#include "test_framework.h"
#include "core/snes/bus.h"
#include "core/snes/cx4.h"
#include "core/snes/machine.h"
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;

namespace {
std::vector<u8> makeCx4LoRom() {
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FC0] = 'C';
    rom[0x7FC1] = 'X';
    rom[0x7FC2] = '4';
    rom[0x7FD5] = 0x20; // LoROM
    rom[0x7FD6] = 0xF3; // Capcom Cx4 cartridge type
    rom[0x7FEA] = 0x00;
    rom[0x7FEA + 1] = 0x80;
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    for (int i = 0; i < 8; ++i) {
        rom[0x100 + i] = static_cast<u8>(0x40 + i);
    }
    return rom;
}

SnesRom makeCx4Rom(std::vector<u8> data) {
    SnesRom rom;
    rom.data = std::move(data);
    rom.info.mapMode = SnesMapMode::LoRom;
    rom.info.cartType = 0xF3;
    rom.info.valid = true;
    return rom;
}
} // namespace

TEST(snes_cx4_test_commands_and_math) {
    SnesCx4 cx4;
    SnesBus bus;
    cx4.reset();

    // $0E family: aligned commands below $40 store command >> 2 in $1F80.
    cx4.write(0x1F4D, 0x0E, bus);
    cx4.write(0x1F4F, 0x18, bus);
    EXPECT_EQ(cx4.read(0x1F80), static_cast<u8>(0x06));

    // $5C copies the 48-byte Cx4 self-test pattern into RAM.
    cx4.write(0x1F4F, 0x5C, bus);
    EXPECT_EQ(cx4.read(0x0000), static_cast<u8>(0x00));
    EXPECT_EQ(cx4.read(0x0003), static_cast<u8>(0xFF));
    EXPECT_EQ(cx4.read(0x0010), static_cast<u8>(0xFF));

    // $89 writes the immediate-ROM test bytes $36/$43/$05 at $1F80-$1F82.
    cx4.write(0x1F4F, 0x89, bus);
    EXPECT_EQ(cx4.read(0x1F80), static_cast<u8>(0x36));
    EXPECT_EQ(cx4.read(0x1F81), static_cast<u8>(0x43));
    EXPECT_EQ(cx4.read(0x1F82), static_cast<u8>(0x05));

    // $40 sums the first $800 bytes into $1F80/$1F81.
    cx4.write(0x1F4F, 0x40, bus);
    const u16 expectedSum = static_cast<u16>(cx4.read(0x1F80) | (static_cast<u16>(cx4.read(0x1F81)) << 8));
    u16 sum = 0;
    for (int i = 0; i < 0x800; ++i) {
        sum = static_cast<u16>(sum + cx4.read(static_cast<u32>(i)));
    }
    EXPECT_EQ(expectedSum, sum);

    // $15 Pythagorean distance of 3,4 is 5.
    cx4.write(0x1F4D, 0x02, bus);
    cx4.write(0x1F80, 3, bus);
    cx4.write(0x1F81, 0, bus);
    cx4.write(0x1F83, 4, bus);
    cx4.write(0x1F84, 0, bus);
    cx4.write(0x1F4F, 0x15, bus);
    EXPECT_EQ(cx4.read(0x1F80), static_cast<u8>(5));
    EXPECT_EQ(cx4.read(0x1F81), static_cast<u8>(0));
}

TEST(snes_cx4_bus_mapping_and_rom_load_command) {
    std::vector<u8> raw = makeCx4LoRom();
    SnesMachine machine;
    EXPECT_TRUE(machine.loadRom(makeCx4Rom(raw)));

    // System-bank $6000-$7FFF reaches Cx4 RAM instead of empty expansion.
    machine.bus().write(0x007F80, 0x34);
    machine.bus().write(0x807F81, 0x12);
    EXPECT_EQ(machine.bus().read(0x007F80), static_cast<u8>(0x34));
    EXPECT_EQ(machine.bus().read(0x807F81), static_cast<u8>(0x12));
    EXPECT_EQ(machine.bus().read(0x007F5E), static_cast<u8>(0x00));

    // $1F47 loads bytes from a Cx4 24-bit ROM pointer into RAM. $00:8100 maps
    // to LoROM file offset $0100, where the synthetic ROM holds 0x40..0x47.
    machine.bus().write(0x007F40, 0x00);
    machine.bus().write(0x007F41, 0x81);
    machine.bus().write(0x007F42, 0x00);
    machine.bus().write(0x007F43, 8);
    machine.bus().write(0x007F44, 0);
    machine.bus().write(0x007F45, 0x00);
    machine.bus().write(0x007F46, 0x10);
    machine.bus().write(0x007F47, 0x01);
    for (int i = 0; i < 8; ++i) {
        EXPECT_EQ(machine.bus().read(static_cast<u32>(0x7000 + i)), static_cast<u8>(0x40 + i));
    }
}
