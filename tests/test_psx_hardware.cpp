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
#include "core/psx/disc.h"
#include "core/psx/embedded_rom.h"
#include "core/psx/release.h"
#include "core/psx/machine.h"
#include "core/psx/hardware/io/cdrom_disk.h"
#include "core/psx/settings.h"
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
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

TEST(psx_dma_linked_list_cycle_is_bounded) {
    HardwareFixture f;
    f.dma.reset();

    // Packet A (RAM 0x1000) fills a 16x1 red strip at (0,0) and links to
    // packet B at 0x1010; B fills blue and links back to A (a cyclic list).
    // Each fill-rectangle command is header + command + position + size.
    f.ram.write<u32>(0x1000, (3u << 24) | 0x1010u);
    f.ram.write<u32>(0x1004, 0x020000FFu);
    f.ram.write<u32>(0x1008, 0x00000000u);
    f.ram.write<u32>(0x100C, 0x00010001u);
    f.ram.write<u32>(0x1010, (3u << 24) | 0x1000u);
    f.ram.write<u32>(0x1014, 0x02FF0000u);
    f.ram.write<u32>(0x1018, 0x00000000u);
    f.ram.write<u32>(0x101C, 0x00010001u);

    f.bus.write32(0x1F8010A0u, 0x1000u); // DMA2 MADR
    f.bus.write32(0x1F8010A4u, 0u); // DMA2 BCR (unused in linked-list mode)
    f.bus.write32(0x1F8010A8u, 0x01000401u); // From RAM, linked list, enable

    // A then B run once; the repeated A is discarded and B's blue wins.
    const auto pixel = gpu::RGB16::from_word(f.gpu.get_vram_pos(0, 0));
    EXPECT_EQ(static_cast<u32>(pixel.r), 0u);
    EXPECT_EQ(static_cast<u32>(pixel.g), 0u);
    EXPECT_EQ(static_cast<u32>(pixel.b), 31u);
}

TEST(psx_joypad_held_button_stays_pressed_across_reads) {
    io::DigitalController pad;
    auto poll = [&pad]() -> u16 {
        pad.reset();
        (void)pad.read(0x01);
        (void)pad.read(0x42);
        (void)pad.read(0x00);
        const u8 lo = pad.read(0x00);
        const u8 hi = pad.read(0x00);
        return static_cast<u16>(lo) | (static_cast<u16>(hi) << 8);
    };

    // While the host holds a D-pad direction, repeated controller polls (some
    // game loops read the pad more than once per frame) must all see it
    // pressed; the old down-mask restored the released bit after the first
    // read, creating repeated press edges and doubled menu/map navigation.
    constexpr u16 kRightBit = static_cast<u16>(1u << io::BTN_PAD_RIGHT);
    pad.update_button(io::BTN_PAD_RIGHT, true);
    EXPECT_EQ(poll() & kRightBit, 0u);
    EXPECT_EQ(poll() & kRightBit, 0u);
    pad.update_button(io::BTN_PAD_RIGHT, false);
    EXPECT_EQ(poll() & kRightBit, kRightBit);

    // A short tap released between polls must still be observed once.
    constexpr u16 kLeftBit = static_cast<u16>(1u << io::BTN_PAD_LEFT);
    pad.update_button(io::BTN_PAD_LEFT, true);
    pad.update_button(io::BTN_PAD_LEFT, false);
    EXPECT_EQ(poll() & kLeftBit, 0u);
    EXPECT_EQ(poll() & kLeftBit, kLeftBit);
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

TEST(psx_cdrom_read_toc_queues_second_response_after_delay) {
    HardwareFixture f;
    f.cdrom.reset();

    cdCommand(f, 0x1E); // ReadTOC: FirstInt3 now, SecondInt2 after ~1 second
    f.cdrom.write_reg(0, 1);
    EXPECT_EQ(f.cdrom.read_reg(3), 0xE3u); // FirstInt3 pending
    f.cdrom.write_reg(0, 0);
    EXPECT_EQ(f.cdrom.read_reg(1), 0x10u); // shell-open status
    cdAckIrq(f);

    for (u32 i = 0; i < io::READ_TOC_DELAY_STEPS - 1; ++i) {
        f.cdrom.step();
    }
    EXPECT_EQ(f.cdrom.read_reg(0) & 0x20u, 0u); // response FIFO still empty

    f.cdrom.step();
    f.cdrom.write_reg(0, 1);
    EXPECT_EQ(f.cdrom.read_reg(3), 0xE2u); // SecondInt2 pending
    f.cdrom.write_reg(0, 0);
    EXPECT_EQ(f.cdrom.read_reg(1), 0x10u);
}

TEST(psx_cdrom_test_scex_counter_commands_return_expected_responses) {
    HardwareFixture f;
    f.cdrom.reset();

    // Test 04 (start SCEx reading): INT3 with status byte.
    f.cdrom.write_reg(0, 0);
    f.cdrom.write_reg(2, 0x04);
    cdCommand(f, 0x19);
    f.cdrom.write_reg(0, 1);
    EXPECT_EQ(f.cdrom.read_reg(3), 0xE3u); // FirstInt3, not INT5 error
    f.cdrom.write_reg(0, 0);
    EXPECT_EQ(f.cdrom.read_reg(1), 0x10u);
    cdAckIrq(f);

    // Test 05 (read SCEx counters): INT3 with (total, success) = (0, 0).
    f.cdrom.write_reg(0, 0);
    f.cdrom.write_reg(2, 0x05);
    cdCommand(f, 0x19);
    f.cdrom.write_reg(0, 1);
    EXPECT_EQ(f.cdrom.read_reg(3), 0xE3u);
    f.cdrom.write_reg(0, 0);
    EXPECT_EQ(f.cdrom.read_reg(1), 0x00u);
    EXPECT_EQ(f.cdrom.read_reg(1), 0x00u);
    EXPECT_EQ(f.cdrom.read_reg(0) & 0x20u, 0u); // FIFO drained
}

TEST(psx_cdrom_command_irq_is_delayed_after_command_write) {
    HardwareFixture f;
    f.interrupts.reset();
    f.cdrom.reset();

    f.cdrom.write_reg(0, 1); // index 1: interrupt enable register
    f.cdrom.write_reg(2, 0x1F);
    f.cdrom.write_reg(0, 0); // index 0
    cdCommand(f, 0x01); // Getstat -> FirstInt3 response

    // Response bytes are visible immediately for polling code, but the
    // completion IRQ is delayed so synchronous libcd command wrappers return
    // before callbacks run (Yu-Gi-Oh! Forbidden Memories sound-loader race).
    EXPECT_TRUE((f.cdrom.read_reg(0) & 0x20u) != 0);
    EXPECT_EQ(f.interrupts.read<u16>(0) & (1u << 2), 0u);
    for (u32 i = 0; i < io::COMMAND_IRQ_DELAY_STEPS - 1; ++i) {
        f.cdrom.step();
    }
    EXPECT_EQ(f.interrupts.read<u16>(0) & (1u << 2), 0u);
    f.cdrom.step();
    EXPECT_TRUE((f.interrupts.read<u16>(0) & (1u << 2)) != 0);
    EXPECT_EQ(f.cdrom.read_reg(1), 0x10u); // shell-open status from Getstat
}

TEST(psx_cdrom_getparam_getloc_and_read_sector_header) {
    HardwareFixture f;
    std::vector<u8> sector(io::SECTOR_SIZE, 0);
    sector[0] = 0x00;
    for (int i = 1; i <= 10; ++i) {
        sector[static_cast<size_t>(i)] = 0xFF;
    }
    sector[11] = 0x00;
    sector[12] = 0x00;
    sector[13] = 0x02;
    sector[14] = 0x00;
    sector[15] = 0x02;
    sector[16] = 0x07;
    sector[17] = 0x09;
    sector[18] = 0x08; // data sector, no XA audio
    sector[19] = 0x00;
    std::memcpy(sector.data() + 20, sector.data() + 16, 4);
    sector[24] = 0x55;

    f.cdrom.insert_disk_memory(sector.data(), sector.size());
    f.cdrom.reset();

    f.cdrom.write_reg(0, 0);
    f.cdrom.write_reg(2, 0x07);
    f.cdrom.write_reg(2, 0x09);
    cdCommand(f, 0x0D); // Setfilter
    f.cdrom.write_reg(0, 0);
    f.cdrom.write_reg(2, 0x48);
    cdCommand(f, 0x0E); // Setmode: XA enable + filter
    f.cdrom.write_reg(0, 0);
    f.cdrom.write_reg(2, 0x00);
    f.cdrom.write_reg(2, 0x02);
    f.cdrom.write_reg(2, 0x00);
    cdCommand(f, 0x02); // Setloc 00:02:00
    cdCommand(f, 0x1B); // ReadS
    for (u32 i = 0; i < 1600; ++i) {
        f.cdrom.step();
    }

    cdCommand(f, 0x0F); // Getparam
    EXPECT_EQ(f.cdrom.read_reg(1), 0x22u); // stat: motor on + reading
    EXPECT_EQ(f.cdrom.read_reg(1), 0x48u); // mode
    EXPECT_EQ(f.cdrom.read_reg(1), 0x00u);
    EXPECT_EQ(f.cdrom.read_reg(1), 0x07u); // filter file
    EXPECT_EQ(f.cdrom.read_reg(1), 0x09u); // filter channel

    cdCommand(f, 0x10); // GetlocL
    const u8 expectedHeader[8] = { 0x00, 0x02, 0x00, 0x02, 0x07, 0x09, 0x08, 0x00 };
    for (u8 expected : expectedHeader) {
        EXPECT_EQ(f.cdrom.read_reg(1), expected);
    }

    cdCommand(f, 0x11); // GetlocP
    const u8 expectedPos[8] = { 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00 };
    for (u8 expected : expectedPos) {
        EXPECT_EQ(f.cdrom.read_reg(1), expected);
    }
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

TEST(psx_gte_op_and_division_saturation_flags) {
    HardwareFixture f;
    auto &gte = f.cpu.gte();

    // OP (outer/cross product) uses the rotation-matrix diagonal as D1..D3.
    gte.write_reg(32, 2u); // RT11 = 2
    gte.write_reg(34, 3u); // RT22 = 3
    gte.write_reg(36, 5u); // RT33 = 5
    gte.write_reg(9, 7u);  // IR1
    gte.write_reg(10, 11u); // IR2
    gte.write_reg(11, 13u); // IR3
    gte.cmd(0x0Cu); // OP, sf = 0
    EXPECT_EQ(gte.read_reg(25), static_cast<u32>(-16)); // MAC1
    EXPECT_EQ(gte.read_reg(26), 9u); // MAC2
    EXPECT_EQ(gte.read_reg(27), 1u); // MAC3
    EXPECT_EQ(gte.read_reg(9), static_cast<u32>(-16));
    EXPECT_EQ(gte.read_reg(10), 9u);
    EXPECT_EQ(gte.read_reg(11), 1u);

    // RTPS + UNR division can saturate the 17-bit quotient to 1FFFFh
    // without raising the divide-overflow flag (FE3Fh / 7F20h per hardware).
    HardwareFixture sat;
    auto &g = sat.cpu.gte();
    g.write_reg(32, 0x1000u); // RT11
    g.write_reg(33, 0u);
    g.write_reg(34, 0x1000u); // RT22
    g.write_reg(35, 0u);
    g.write_reg(36, 0x1000u); // RT33
    g.write_reg(39, 0x7F20u); // TRZ -> SZ3
    g.write_reg(58, 0xFE3Fu); // H
    g.cmd(0x00080001u); // RTPS, sf = 1
    const u32 satFlag = g.read_reg(63);
    EXPECT_EQ(satFlag & (1u << 17), 0u);

    // H >= 2*SZ3 does raise divide-overflow and saturates the quotient.
    g.write_reg(58, 0xFF00u);
    g.cmd(0x00080001u);
    const u32 ovfFlag = g.read_reg(63);
    EXPECT_TRUE((ovfFlag & (1u << 17)) != 0u);
}

TEST(psx_gpu_vram_transfers_wrap_coordinates_modulo_vram) {
    gpu::Gpu gpu;
    gpu.set_vram_pos<true>(1023, 0, 0x1234u);
    gpu.set_vram_pos<true>(0, 0, 0x5678u);
    gpu.set_vram_pos<true>(0, 511, 0x9ABCu);
    gpu.set_vram_pos<true>(0, 0, 0x5678u);

    // VRAM->CPU at x=1023, width=2 crosses the 1024-pixel row boundary; the
    // second word must wrap to x=0 rather than asserting or reading past VRAM.
    gpu.write_reg(0, 0xC0000000u);
    gpu.write_reg(0, 1023u);
    gpu.write_reg(0, 2u | (1u << 16));
    const u32 wrappedX = gpu.dma_read_vram();
    EXPECT_EQ(wrappedX & 0xFFFFu, 0x1234u);
    EXPECT_EQ(wrappedX >> 16, 0x5678u);

    // Start at y=511 with height=2; the second word wraps to y=0.
    gpu.set_vram_pos<true>(0, 0, 0x5678u);
    gpu.write_reg(0, 0xC0000000u);
    gpu.write_reg(0, 511u << 16);
    gpu.write_reg(0, 1u | (2u << 16));
    const u32 wrappedY = gpu.dma_read_vram();
    EXPECT_EQ(wrappedY & 0xFFFFu, 0x9ABCu);
    EXPECT_EQ(wrappedY >> 16, 0x5678u);
}

namespace {

void putLe32(std::vector<u8> &d, size_t off, u32 v) {
    d[off + 0] = static_cast<u8>(v);
    d[off + 1] = static_cast<u8>(v >> 8);
    d[off + 2] = static_cast<u8>(v >> 16);
    d[off + 3] = static_cast<u8>(v >> 24);
}

void addDirRecord(std::vector<u8> &sector, size_t &off, const std::string &name, u32 lba, u32 size, u8 flags) {
    const size_t recLen = 33 + name.size() + ((name.size() & 1) == 0 ? 1 : 0);
    u8 *r = sector.data() + off;
    std::memset(r, 0, recLen);
    r[0] = static_cast<u8>(recLen);
    putLe32(sector, off + 2, lba);
    putLe32(sector, off + 10, size);
    r[25] = flags;
    r[32] = static_cast<u8>(name.size());
    std::memcpy(r + 33, name.data(), name.size());
    off += recLen;
}

std::vector<u8> makeRawMode2PsxDisc() {
    constexpr u32 kSectors = 24;
    std::vector<u8> raw(static_cast<size_t>(kSectors) * 2352, 0);
    auto user = [&](u32 lba) { return raw.data() + static_cast<size_t>(lba) * 2352 + 24; };
    u8 *pvd = user(16);
    pvd[0] = 1;
    std::memcpy(pvd + 1, "CD001", 5);
    pvd[6] = 1;
    std::memcpy(pvd + 8, "PLAYSTATION", 11);
    std::memcpy(pvd + 40, "MULTITRK", 8);
    {
        u8 *r = pvd + 156;
        r[0] = 34;
        putLe32(raw, 16 * 2352 + 24 + 156 + 2, 17);
        putLe32(raw, 16 * 2352 + 24 + 156 + 10, 2048);
        r[25] = 0x02;
        r[32] = 1;
        r[33] = 0;
    }
    std::vector<u8> root(2048, 0);
    size_t off = 0;
    addDirRecord(root, off, std::string(1, '\0'), 17, 2048, 0x02);
    addDirRecord(root, off, std::string(1, '\1'), 17, 2048, 0x02);
    addDirRecord(root, off, "SYSTEM.CNF;1", 18, 32, 0);
    addDirRecord(root, off, "SCUS_949.00;1", 19, 0x800, 0);
    std::memcpy(user(17), root.data(), root.size());
    const char *cnf = "BOOT = cdrom:\\SCUS_949.00;1\r\n";
    std::memcpy(user(18), cnf, std::strlen(cnf));
    u8 *exe = user(19);
    std::memcpy(exe, "PS-X EXE", 8);
    putLe32(raw, 19 * 2352 + 24 + 0x10, 0x8003E018);
    putLe32(raw, 19 * 2352 + 24 + 0x14, 0x8000F800);
    putLe32(raw, 19 * 2352 + 24 + 0x18, 0x80010000);
    putLe32(raw, 19 * 2352 + 24 + 0x1C, 0x800);
    putLe32(raw, 19 * 2352 + 24 + 0x30, 0x801FFFF0);
    return raw;
}

void writeBytes(const std::filesystem::path &path, const std::vector<u8> &bytes) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

} // namespace

TEST(psx_cue_multitrack_parses_and_ignores_audio_pregap_in_data_reads) {
    const auto dir = std::filesystem::temp_directory_path() / "retrorecomp_psx_multitrack_parse";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const auto dataPath = dir / "TestDisc (Track 1).bin";
    const auto audio2Path = dir / "TestDisc (Track 2).bin";
    const auto audio3Path = dir / "TestDisc (Track 3).bin";
    const auto cuePath = dir / "TestDisc.cue";
    const auto dataBytes = makeRawMode2PsxDisc();
    std::vector<u8> audio2(5u * 2352u, 0x22);
    std::vector<u8> audio3(4u * 2352u, 0x33);
    writeBytes(dataPath, dataBytes);
    writeBytes(audio2Path, audio2);
    writeBytes(audio3Path, audio3);
    {
        std::ofstream cue(cuePath, std::ios::binary | std::ios::trunc);
        cue << "FILE \"TestDisc (Track 1).bin\" BINARY\r\n"
            << "  TRACK 01 MODE2/2352\r\n"
            << "    INDEX 01 00:00:00\r\n"
            << "FILE \"TestDisc (Track 2).bin\" BINARY\r\n"
            << "  TRACK 02 AUDIO\r\n"
            << "    INDEX 00 00:00:00\r\n"
            << "    INDEX 01 00:00:02\r\n"
            << "FILE \"TestDisc (Track 3).bin\" BINARY\r\n"
            << "  TRACK 03 AUDIO\r\n"
            << "    INDEX 00 00:00:00\r\n"
            << "    INDEX 01 00:00:01\r\n";
    }

    std::vector<PsxCueTrack> cueTracks;
    std::string error;
    EXPECT_TRUE(parsePsxCue(cuePath.string(), cueTracks, &error));
    EXPECT_EQ(cueTracks.size(), static_cast<size_t>(3));
    EXPECT_TRUE(!cueTracks[0].audio);
    EXPECT_TRUE(cueTracks[1].audio);
    EXPECT_TRUE(cueTracks[2].audio);
    EXPECT_EQ(cueTracks[0].frameCount, 24u);
    EXPECT_EQ(cueTracks[1].pregapFrames, 2u);
    EXPECT_EQ(cueTracks[1].frameCount, 3u);
    EXPECT_EQ(cueTracks[2].pregapFrames, 1u);
    EXPECT_EQ(cueTracks[2].frameCount, 3u);
    EXPECT_EQ(cueTracks[0].startLba, 150u);
    EXPECT_EQ(cueTracks[1].startLba, 176u);
    EXPECT_EQ(cueTracks[2].startLba, 180u);

    std::string resolvedCue;
    EXPECT_TRUE(resolvePsxCuePathForFile(audio2Path.string(), resolvedCue));
    EXPECT_TRUE(std::filesystem::equivalent(resolvedCue, cuePath, ec));
    EXPECT_TRUE(resolvePsxCuePathForFile(dataPath.string(), resolvedCue));
    EXPECT_TRUE(std::filesystem::equivalent(resolvedCue, cuePath, ec));

    PsxDisc disc;
    EXPECT_TRUE(disc.load(cuePath.string()));
    EXPECT_TRUE(disc.info.valid);
    EXPECT_EQ(disc.info.trackCount, 3u);
    EXPECT_EQ(disc.cueTracks.size(), static_cast<size_t>(3));
    EXPECT_EQ(disc.info.fileSize, static_cast<u64>(dataBytes.size() + audio2.size() + audio3.size()));
    EXPECT_TRUE(disc.info.systemId.find("PLAYSTATION") != std::string::npos);
    EXPECT_TRUE(disc.info.bootFile == "SCUS_949.00;1");
    EXPECT_TRUE(disc.sha256 == psxDiscSha256ForPath(cuePath.string()));
    EXPECT_TRUE(disc.sha256.size() == 64u);

    // Hashing must cover audio tracks too, not only the data track.
    audio2[0] = 0x7F;
    writeBytes(audio2Path, audio2);
    const std::string changedHash = psxDiscSha256ForPath(cuePath.string());
    EXPECT_TRUE(changedHash != disc.sha256);
    audio2[0] = 0x22;
    writeBytes(audio2Path, audio2);

    const std::string sourceExe = (dir / "source.exe").string();
    const std::string packedExe = (dir / "packed.exe").string();
    {
        std::ofstream f(sourceExe, std::ios::binary | std::ios::trunc);
        f << "dummy-host";
    }
    std::vector<PsxEmbeddedTrackSource> sources;
    for (const auto &track : disc.cueTracks) {
        PsxEmbeddedTrackSource source;
        source.filePath = track.filePath;
        source.number = track.number;
        source.audio = track.audio;
        source.sectorSize = track.sectorSize;
        source.index01Frames = track.index01Frames;
        source.pregapFrames = track.pregapFrames;
        source.frameCount = track.frameCount;
        sources.push_back(source);
    }
    EXPECT_TRUE(appendEmbeddedPsxDiscTracks(sourceExe, packedExe, sources, disc.sha256, error));
    const PsxEmbeddedDisc embedded = readEmbeddedPsxDisc(packedExe);
    EXPECT_TRUE(embedded.present);
    EXPECT_TRUE(embedded.multiTrack);
    EXPECT_EQ(embedded.tracks.size(), static_cast<size_t>(3));
    EXPECT_TRUE(embedded.sha256 == disc.sha256);
    EXPECT_EQ(embedded.discSize, disc.info.fileSize);
    EXPECT_EQ(embedded.tracks[0].dataSize, static_cast<u64>(dataBytes.size()));
    EXPECT_EQ(embedded.tracks[1].dataSize, static_cast<u64>(audio2.size()));
    EXPECT_EQ(embedded.tracks[2].dataSize, static_cast<u64>(audio3.size()));
    EXPECT_TRUE(std::memcmp(embedded.data.data() + embedded.tracks[1].dataOffset, audio2.data(), audio2.size()) == 0);

    io::CdromDisk disk;
    std::vector<io::CdromMemoryTrack> memoryTracks;
    for (const auto &src : embedded.tracks) {
        io::CdromMemoryTrack track;
        track.type = src.audio ? io::CdromTrack::DataType::Audio : io::CdromTrack::DataType::Data;
        track.number = src.number;
        track.pregap_frames = src.pregapFrames;
        track.index01_frames = src.index01Frames;
        track.frame_count = src.frameCount;
        track.data_offset = src.dataOffset;
        track.data_size = src.dataSize;
        memoryTracks.push_back(track);
    }
    disk.init_from_memory_tracks(embedded.data.data(), embedded.data.size(), memoryTracks);
    EXPECT_EQ(disk.get_track_count(), 3u);
    EXPECT_EQ(disk.get_track_start(1).to_lba(), 150u);
    EXPECT_EQ(disk.get_track_start(2).to_lba(), 176u);
    EXPECT_EQ(disk.get_track_start(3).to_lba(), 180u);

    io::CdromTrack::DataType sectorType = io::CdromTrack::DataType::Invalid;
    const auto dataSector = disk.read(io::CdromPosition::from_lba(150 + 16), sectorType);
    EXPECT_TRUE(sectorType == io::CdromTrack::DataType::Data);
    EXPECT_TRUE(std::memcmp(dataSector.data(), dataBytes.data() + 16 * 2352, 2352) == 0);
    const auto audioSector = disk.read(io::CdromPosition::from_lba(176 + 1), sectorType);
    EXPECT_TRUE(sectorType == io::CdromTrack::DataType::Audio);
    EXPECT_TRUE(std::memcmp(audioSector.data(), audio2.data() + 3 * 2352, 2352) == 0);

    // Release packaging embeds all three tracks as one PSXCD200 archive.
    PsxDisc releaseDisc;
    EXPECT_TRUE(releaseDisc.load(cuePath.string()));
    const std::string releaseDir = (dir / "ReleasePSX").string();
    const std::string cacheDir = (dir / "psx_cache").string();
    std::string cachePath;
    EXPECT_TRUE(writeInitialPsxCache(releaseDisc, cacheDir, cachePath, error));
    EXPECT_TRUE(writePsxReleaseBuild(sourceExe, releaseDir, cuePath.string(), releaseDisc, cachePath, error));
    EXPECT_TRUE(psxReleaseBuildMatches(releaseDir, cuePath.string(), releaseDisc.sha256));
    const std::string releaseExe = psxReleaseExePath(cuePath.string(), releaseDir);
    EXPECT_TRUE(std::filesystem::path(releaseExe).filename().string() == "TestDisc.exe");
    const PsxEmbeddedDisc packaged = readEmbeddedPsxDisc(releaseExe);
    EXPECT_TRUE(packaged.present && packaged.multiTrack);
    EXPECT_EQ(packaged.tracks.size(), static_cast<size_t>(3));
    EXPECT_TRUE(packaged.sha256 == releaseDisc.sha256);
    std::filesystem::remove_all(dir, ec);
}
