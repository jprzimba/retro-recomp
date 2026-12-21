#include "test_framework.h"
#include "core/snes/bus.h"
#include "core/snes/dsp1.h"
#include "core/snes/machine.h"
#include <initializer_list>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;

namespace {
SnesRom makeDsp1HiRom(u8 cartType = 0x05) {
    SnesRom rom;
    rom.data.assign(0x8000, 0);
    rom.info.mapMode = SnesMapMode::HiRom;
    rom.info.cartType = cartType;
    rom.info.sramSize = 2048;
    rom.info.valid = true;
    return rom;
}

void dspCommand(SnesBus& bus, u8 command, std::initializer_list<u8> parameters) {
    bus.write(0x006000, command);
    for (u8 b : parameters) {
        bus.write(0x006000, b);
    }
}

u16 dspReadWord(SnesBus& bus) {
    const u8 lo = bus.read(0x006000);
    const u8 hi = bus.read(0x006000);
    return static_cast<u16>(lo | (static_cast<u16>(hi) << 8));
}
} // namespace

TEST(snes_dsp1_hirom_mapping_status_and_sram) {
    SnesMachine machine;
    EXPECT_TRUE(machine.loadRom(makeDsp1HiRom()));
    EXPECT_TRUE(machine.dsp1Enabled());
    SnesBus& bus = machine.bus();

    // DSP-1 HiROM map: banks $00-$1F / $80-$9F at $6000-$7FFF. The status
    // side ($7000-$7FFF) reads 0x80 (ready) and ignores writes; the data side
    // ($6000-$6FFF) returns 0x80 while no output is pending.
    EXPECT_EQ(bus.read(0x007000), static_cast<u8>(0x80));
    EXPECT_EQ(bus.read(0x807000), static_cast<u8>(0x80));
    EXPECT_EQ(bus.read(0x006000), static_cast<u8>(0x80));
    bus.write(0x007000, 0x55);
    EXPECT_EQ(bus.read(0x007000), static_cast<u8>(0x80));

    // HiROM cartridge SRAM remains at banks $20-$3F / $A0-$BF, $6000-$7FFF,
    // separate from the DSP window in banks $00-$1F.
    bus.write(0x306000, 0x5A);
    EXPECT_EQ(bus.read(0x306000), static_cast<u8>(0x5A));

    // A non-DSP cartridge does not expose the DSP-1 window; $00:7000 is not
    // HiROM SRAM either (SRAM starts at bank $20), so it reads as unmapped.
    SnesMachine plain;
    EXPECT_TRUE(plain.loadRom(makeDsp1HiRom(0x02)));
    EXPECT_TRUE(!plain.dsp1Enabled());
    EXPECT_EQ(plain.bus().read(0x007000), static_cast<u8>(0xFF));
    plain.bus().write(0x007000, 0x12);
    EXPECT_EQ(plain.bus().read(0x007000), static_cast<u8>(0xFF));
}

TEST(snes_dsp1_multiply_inverse_and_range_commands) {
    SnesMachine machine;
    EXPECT_TRUE(machine.loadRom(makeDsp1HiRom()));
    SnesBus& bus = machine.bus();

    // 0x00 MULT signed: 0x4000 * 0x4000 >> 15 = 0x2000.
    dspCommand(bus, 0x00, {0x00, 0x40, 0x00, 0x40});
    EXPECT_EQ(dspReadWord(bus), static_cast<u16>(0x2000));
    EXPECT_EQ(bus.read(0x006000), static_cast<u8>(0x80)); // drained

    // 0x20 MULT rounds up by one.
    dspCommand(bus, 0x20, {0x00, 0x40, 0x00, 0x40});
    EXPECT_EQ(dspReadWord(bus), static_cast<u16>(0x2001));

    // 0x10 inverse of 0x4000 * 2^0 -> 0x7FFF * 2^1.
    dspCommand(bus, 0x10, {0x00, 0x40, 0x00, 0x00});
    EXPECT_EQ(dspReadWord(bus), static_cast<u16>(0x7FFF));
    EXPECT_EQ(dspReadWord(bus), static_cast<u16>(0x0001));

    // 0x18 range: (0x4000^2 + 0x4000^2 - 0) >> 15 = 0x4000.
    dspCommand(bus, 0x18, {0x00, 0x40, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00});
    EXPECT_EQ(dspReadWord(bus), static_cast<u16>(0x4000));

    // 0x08 radius returns the doubled sum of squares as low/high words:
    // (0x4000^2) << 1 = 0x20000000 -> low $0000, high $2000.
    dspCommand(bus, 0x08, {0x00, 0x40, 0x00, 0x00, 0x00, 0x00});
    EXPECT_EQ(dspReadWord(bus), static_cast<u16>(0x0000));
    EXPECT_EQ(dspReadWord(bus), static_cast<u16>(0x2000));
}

TEST(snes_dsp1_sin_cos_and_parameter_commands) {
    SnesMachine machine;
    EXPECT_TRUE(machine.loadRom(makeDsp1HiRom()));
    SnesBus& bus = machine.bus();

    // 0x04 sin/cos(angle 0, radius 0x4000) = 0, 0x3FFF.
    dspCommand(bus, 0x04, {0x00, 0x00, 0x00, 0x40});
    EXPECT_EQ(dspReadWord(bus), static_cast<u16>(0x0000));
    EXPECT_EQ(dspReadWord(bus), static_cast<u16>(0x3FFF));

    // 0x02 projection parameter setup accepts seven words and returns four
    // output words (VOFS, VVA, CX, CY), then drains to ready.
    dspCommand(bus, 0x02, {
        0x00, 0x01, 0x00, 0x02, 0x00, 0x04,
        0x00, 0x00, 0x00, 0x80, 0x00, 0x00,
        0x00, 0x00
    });
    for (int i = 0; i < 4; ++i) {
        (void)dspReadWord(bus);
    }
    EXPECT_EQ(bus.read(0x006000), static_cast<u8>(0x80));

    // 0x0A raster mode takes one scanline word and streams 8 output bytes
    // (four matrix words) per scanline; drain two scanlines.
    dspCommand(bus, 0x0A, {0x00, 0x00});
    for (int i = 0; i < 8; ++i) {
        (void)bus.read(0x006000);
    }
    for (int i = 0; i < 8; ++i) {
        (void)bus.read(0x006000);
    }
    // Reading the last output byte of a raster line starts the next line, so
    // further reads keep streaming matrix words instead of returning ready.
    (void)bus.read(0x006000);
}
