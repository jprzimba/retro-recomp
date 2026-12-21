#include "test_framework.h"
#include "core/psx/cpu/cpu.h"
#include "core/psx/cpu/interrupt.h"
#include "core/psx/hardware/bios.h"
#include "core/psx/hardware/bus.h"
#include "core/psx/hardware/dma.h"
#include "core/psx/hardware/expansion.h"
#include "core/psx/hardware/gpu/gpu.h"
#include "core/psx/hardware/mdec.h"
#include "core/psx/hardware/io/cdrom_drive.h"
#include "core/psx/hardware/io/joypad.h"
#include "core/psx/hardware/io/timers.h"
#include "core/psx/hardware/ram.h"
#include "core/psx/hardware/spu/spu.h"
#include "core/psx/machine.h"
#include "core/psx/settings.h"
#include <array>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::psx;

namespace {

struct HardwareFixture {
    bios::Bios bios;
    memory::Expansion expansion;
    cpu::Interrupts interrupts;
    memory::Scratchpad scratchpad;
    memory::Ram ram;
    gpu::Gpu gpu;
    mdec::Mdec mdec;
    spu::Spu spu;
    io::Joypad joypad;
    io::CdromDrive cdrom;
    io::Timers timers;
    memory::Dma dma;
    bus::Bus bus;
    Settings settings;
    cpu::Cpu cpu;

    HardwareFixture() :
        expansion(""),
        ram(""),
        dma(ram, gpu, interrupts, cdrom, spu, mdec),
        bus(bios, expansion, interrupts, scratchpad, ram, dma, gpu, spu, joypad, cdrom, timers, mdec),
        cpu(bus, settings) {
        interrupts.init(&cpu);
        joypad.init(&interrupts);
        timers.init(&interrupts);
        cdrom.init(&interrupts);
    }
};

void writeMdecQuantAll(HardwareFixture &f, u8 value) {
    f.bus.write32(0x1F801820u, 0x40000000u); // MDEC(2): luminance table
    const u32 word = static_cast<u32>(value) * 0x01010101u;
    for (int i = 0; i < 16; ++i) {
        f.bus.write32(0x1F801820u, word);
    }
}

void cdCommand(HardwareFixture &f, u8 cmd) {
    f.cdrom.write_reg(0, 0); // index 0
    f.cdrom.write_reg(1, cmd);
}

void cdAckIrq(HardwareFixture &f) {
    f.cdrom.write_reg(0, 1); // index 1
    f.cdrom.write_reg(3, 0);
}

} // namespace

TEST(psx_mdec_decodes_mono_block_with_transposed_scale_table) {
    constexpr std::array<u32, 16> kExpected = {
        0x8286898b, 0x75777a7e, 0x8286898b, 0x75777a7e,
        0x8286898b, 0x75777a7e, 0x8286898b, 0x75777a7e,
        0x8286898b, 0x75777a7e, 0x8286898b, 0x75777a7e,
        0x8286898b, 0x75777a7e, 0x8286898b, 0x75777a7e,
    };

    mdec::Mdec mdec;
    // Quant table all 8 so the AC coefficient at raster index 1 decodes to 64.
    mdec.writeRegister(0, 0x40000000u);
    for (int i = 0; i < 16; ++i) {
        mdec.writeRegister(0, 0x08080808u);
    }
    // 8-bit mono unsigned, 2 parameter words: DC qscale=1/DC=0, AC run=0/value=64, EOB+pad.
    mdec.writeRegister(0, 0x28000002u);
    mdec.writeRegister(0, 0x00400400u);
    mdec.writeRegister(0, 0xFE00FE00u);

    for (u32 i = 0; i < kExpected.size(); ++i) {
        EXPECT_EQ(mdec.readRegister(0), kExpected[i]);
    }
    EXPECT_EQ(mdec.readRegister(0), 0xFFFFFFFFu);
}

TEST(psx_mdec_24bit_color_macroblock_packs_192_words) {
    mdec::Mdec mdec;
    // Quant table zero with qscale=1 makes all DC coefficients zero.
    mdec.writeRegister(0, 0x40000000u);
    for (int i = 0; i < 16; ++i) {
        mdec.writeRegister(0, 0x00000000u);
    }
    // 24-bit unsigned color macroblock: six blocks, one parameter word each (DC + EOB).
    mdec.writeRegister(0, 0x32000006u);
    for (int i = 0; i < 6; ++i) {
        mdec.writeRegister(0, 0xFE000400u);
    }
    for (int i = 0; i < 192; ++i) {
        EXPECT_EQ(mdec.readRegister(0), 0x80808080u);
    }
    EXPECT_EQ(mdec.readRegister(0), 0xFFFFFFFFu);
}

TEST(psx_dma_request_mode_feeds_mdec_in_and_drains_output) {
    constexpr std::array<u32, 16> kExpected = {
        0x8286898b, 0x75777a7e, 0x8286898b, 0x75777a7e,
        0x8286898b, 0x75777a7e, 0x8286898b, 0x75777a7e,
        0x8286898b, 0x75777a7e, 0x8286898b, 0x75777a7e,
        0x8286898b, 0x75777a7e, 0x8286898b, 0x75777a7e,
    };

    HardwareFixture f;
    f.bus.write32(0x1F801824u, 0x60000000u); // enable MDEC DMA in/out requests
    writeMdecQuantAll(f, 8);
    f.bus.write32(0x1F801820u, 0x28000002u); // 8-bit mono decode, 2 parameter words
    f.ram.write<u32>(0x1000, 0x00400400u);
    f.ram.write<u32>(0x1004, 0xFE00FE00u);

    // DMA0 (MDECin): one 2-word block from RAM 0x1000.
    f.bus.write32(0x1F801080u, 0x1000u);
    f.bus.write32(0x1F801084u, 0x00010002u);
    f.bus.write32(0x1F801088u, 0x01000201u);
    EXPECT_EQ(f.bus.read32(0x1F801088u) & 0x01000000u, 0u);

    // DMA1 (MDECout): two 8-word blocks to RAM 0x2000.
    f.bus.write32(0x1F801090u, 0x2000u);
    f.bus.write32(0x1F801094u, 0x00020008u);
    f.bus.write32(0x1F801098u, 0x01000200u);
    EXPECT_EQ(f.bus.read32(0x1F801098u) & 0x01000000u, 0u);

    for (u32 i = 0; i < kExpected.size(); ++i) {
        EXPECT_EQ(f.ram.read<u32>(0x2000u + i * 4u), kExpected[i]);
    }
    EXPECT_EQ(f.mdec.readRegister(0), 0xFFFFFFFFu);
}

TEST(psx_dma_dicr_flags_require_channel_and_master_enable) {
    HardwareFixture f;

    auto runOtc = [&]() {
        f.ram.write<u32>(0x1000, 0x11223344u);
        f.bus.write32(0x1F8010E0u, 0x1004u); // DMA6 MADR
        f.bus.write32(0x1F8010E4u, 0x00000001u); // one word
        f.bus.write32(0x1F8010E8u, 0x11000002u); // enable + manual trigger + backward
    };

    // Clear flags, enable channel 6 and DICR master -> completion sets bit30.
    f.bus.write32(0x1F8010F4u, 0x7FC00000u);
    runOtc();
    EXPECT_TRUE((f.bus.read32(0x1F8010F4u) & 0x40000000u) != 0);

    // Master enabled but channel 6 disabled -> no flag.
    f.bus.write32(0x1F8010F4u, 0x7F800000u);
    runOtc();
    EXPECT_TRUE((f.bus.read32(0x1F8010F4u) & 0x40000000u) == 0);

    // Channel 6 enabled but master disabled -> no flag.
    f.bus.write32(0x1F8010F4u, 0x7F400000u);
    runOtc();
    EXPECT_TRUE((f.bus.read32(0x1F8010F4u) & 0x40000000u) == 0);
}

TEST(psx_cdrom_seek_response_waits_for_seek_completion) {
    HardwareFixture f;
    f.cdrom.reset();

    cdCommand(f, 0x15); // SeekL: FirstInt3 now, SecondInt2 after seek delay
    EXPECT_EQ(f.cdrom.read_reg(1), 0x10u); // previous status (shell open)
    cdAckIrq(f);

    for (u32 i = 0; i < io::READ_SECTOR_DELAY_STEPS - 1; ++i) {
        f.cdrom.step();
    }
    EXPECT_EQ(f.cdrom.read_reg(0) & 0x20u, 0u); // response FIFO still empty

    f.cdrom.step();
    f.cdrom.write_reg(0, 1); // index 1: interrupt flags
    EXPECT_EQ(f.cdrom.read_reg(3), 0xE2u); // SecondInt2 pending
    EXPECT_EQ(f.cdrom.read_reg(1), 0x12u); // spindle on, seeking cleared
}

TEST(psx_cdrom_queued_response_bytes_stay_private_until_ack) {
    HardwareFixture f;
    f.cdrom.reset();

    cdCommand(f, 0x0A); // Init queues FirstInt3 (0x10) and SecondInt2 (0x12)
    EXPECT_TRUE((f.cdrom.read_reg(0) & 0x20u) != 0);
    EXPECT_EQ(f.cdrom.read_reg(1), 0x10u);
    EXPECT_TRUE((f.cdrom.read_reg(0) & 0x20u) == 0);

    cdAckIrq(f); // acknowledge FirstInt3; SecondInt2 response becomes readable
    EXPECT_TRUE((f.cdrom.read_reg(0) & 0x20u) != 0);
    EXPECT_EQ(f.cdrom.read_reg(1), 0x12u);
    f.cdrom.write_reg(0, 1);
    EXPECT_EQ(f.cdrom.read_reg(3), 0xE2u);
    cdAckIrq(f);
    f.cdrom.write_reg(0, 1);
    EXPECT_EQ(f.cdrom.read_reg(3) & 0x07u, 0u);
}

TEST(psx_machine_renders_24bit_packed_display) {
    PsxMachine machine;
    // Pixel 0 = (0x11,0x22,0x33), pixel 1 = (0x44,0x55,0x66) at VRAM row 0.
    machine.gpu().set_vram_pos<true>(0, 0, 0x2211u);
    machine.gpu().set_vram_pos<true>(1, 0, 0x4433u);
    machine.gpu().set_vram_pos<true>(2, 0, 0x6655u);
    // Pixel (0,1) = (0xAA,0xBB,0xCC) verifies the 1024-word VRAM row stride.
    machine.gpu().set_vram_pos<true>(0, 1, 0xBBAAu);
    machine.gpu().set_vram_pos<true>(1, 1, 0x00CCu);

    machine.cpu().bus().write32(0x1F801814u, 0x08000011u); // 320x240, 24-bit display
    machine.cpu().bus().write32(0x1F801814u, 0x05000000u); // display area (0,0)
    EXPECT_TRUE(machine.gpu().is24BitDisplay());

    std::vector<u32> rgba;
    int width = 0, height = 0;
    machine.renderFrame(rgba, width, height);
    EXPECT_EQ(width, 320);
    EXPECT_EQ(height, 240);
    EXPECT_EQ(rgba[0], 0xFF112233u);
    EXPECT_EQ(rgba[1], 0xFF445566u);
    EXPECT_EQ(rgba[320], 0xFFAABBCCu);
}
