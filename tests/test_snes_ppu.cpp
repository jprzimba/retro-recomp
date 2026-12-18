#include "test_framework.h"
#include "snes/ppu.h"
#include "snes/machine.h"
#include <cstring>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;

namespace {

// Mode 0 BG1 at character base 0 and tilemap base $0800. Tile 0 is filled
// with colour index 1; the map defaults to tile 0.
void setupSolidBg1(SnesPpu& ppu) {
    ppu.reset();
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[py * 2] = 0xFF;     // plane 0 bits -> colour index 1
        ppu.vram()[py * 2 + 1] = 0x00; // plane 1 clear
    }
    ppu.writeReg(0x00, 0x0F); // INIDISP brightness 15, display enabled
    ppu.writeReg(0x05, 0x00); // BGMODE 0
    ppu.writeReg(0x07, 0x04); // BG1SC tilemap base $0800
    ppu.writeReg(0x0B, 0x00); // BG12NBA character base 0
    ppu.cgram()[0] = 0x001F;  // backdrop red
    ppu.cgram()[1] = 0x7C00;  // BG1 colour 1 blue
}

} // namespace

TEST(snes_ppu_window_layer_mask_and_colour_math) {
    SnesPpu ppu;
    setupSolidBg1(ppu);
    ppu.cgram()[2] = 0x03E0; // fixed colour green
    // COLDATA selects and writes one 5-bit channel per write (bit7=B,
    // bit6=G, bit5=R with the value in bits4-0).
    ppu.writeReg(0x32, 0xC0u); // clear-ish: B/G selected with 0
    ppu.writeReg(0x32, 0x80u);
    ppu.writeReg(0x32, 0x40u | 0x1Fu); // fixed green = 31
    ppu.writeReg(0x26, 10);   // WH0 window 1 left
    ppu.writeReg(0x27, 20);   // WH1 window 1 right
    ppu.writeReg(0x30, 0x10); // CGWSEL: colour math only in math window
    ppu.writeReg(0x31, 0x20); // CGADSUB: math on backdrop, add
    ppu.writeReg(0x25, 0x20); // WOBJSEL: MATH window 1 enabled inside
    ppu.writeReg(0x2C, 0x00); // TM: no BG layers -> main screen backdrop

    SnesFramebuffer fb;
    ppu.render(fb);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 15], 0xFFFFFF00u); // inside: red + green
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 5], 0xFFFF0000u);  // outside: backdrop red

    // Window layer mask: W12SEL field 3 hides BG1 outside the window, and
    // TMW enables the clip for the main screen.
    ppu.writeReg(0x30, 0x00);
    ppu.writeReg(0x31, 0x00);
    ppu.writeReg(0x25, 0x00);
    ppu.writeReg(0x23, 0x03); // BG1 window 1 enabled outside
    ppu.writeReg(0x2C, 0x01); // TM: BG1 main screen
    ppu.writeReg(0x2E, 0x01); // TMW: BG1 window enabled
    ppu.render(fb);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 15], 0xFF0000FFu); // inside: BG1 blue
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 5], 0xFFFF0000u);  // outside: BG1 clipped
}

TEST(snes_ppu_scanline_zero_is_hidden) {
    SnesPpu ppu;
    setupSolidBg1(ppu);
    // Tile pixel row 0 = colour 1 (blue), row 1 = colour 2 (green).
    ppu.vram()[0] = 0xFF;
    ppu.vram()[1] = 0x00;
    ppu.vram()[2] = 0x00;
    ppu.vram()[3] = 0xFF;
    for (int py = 2; py < 8; ++py) {
        ppu.vram()[py * 2] = 0x00;
        ppu.vram()[py * 2 + 1] = 0x00;
    }
    ppu.cgram()[2] = 0x03E0;
    ppu.writeReg(0x2C, 0x01); // TM: BG1 only
    SnesFramebuffer fb;
    ppu.render(fb);
    // SNES scanline 0 is hidden; the first output row samples V=1, i.e.
    // tile pixel row 1 (green), not row 0 (blue).
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth], 0xFF00FF00u);
    // Output row 1 samples tile pixel row 2, which is transparent -> red backdrop.
    EXPECT_EQ(fb.pixels[1 * SnesFramebuffer::kWidth], 0xFFFF0000u);
}


TEST(snes_ppu_obj_tile_high_bit_uses_second_pattern_table) {
    SnesPpu ppu;
    ppu.reset();
    ppu.writeReg(0x00, 0x0F); // display on, brightness 15
    ppu.writeReg(0x01, 0x03); // OBSEL: 8x8/16x16, base $C000, gap 0
    ppu.writeReg(0x05, 0x00); // BGMODE 0
    // OBJ tile 0x180 (tile low $80 + name-select bit 8) lives at
    // $C000 + $180*32 = $F000; the old formula wrongly read tile $80 at
    // $D000 and garbled large SMW objects. Put red at the real slot and
    // green at the bogus address so the regression fails visibly.
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[0xF000 + py * 2] = 0xFF;     // plane 0 -> red
        ppu.vram()[0xD000 + py * 2 + 1] = 0xFF; // plane 1 -> green
    }
    ppu.oam()[0] = 10;
    ppu.oam()[1] = 0;    // VPos 0 -> screen Y 1
    ppu.oam()[2] = 0x80; // tile low 8 bits
    ppu.oam()[3] = 0x01; // name-select bit 8, palette 0, priority 0
    ppu.cgram()[128 + 1] = 0x001F; // OBJ palette 0 colour 1: red
    ppu.cgram()[128 + 2] = 0x03E0; // OBJ palette 0 colour 2: green
    ppu.writeReg(0x2C, 0x10);      // TM: OBJ main screen
    SnesFramebuffer fb;
    ppu.render(fb);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 10], 0xFFFF0000u);
}

TEST(snes_ppu_obj_palette_0_3_skips_colour_math) {
    SnesPpu ppu;
    ppu.reset();
    ppu.writeReg(0x00, 0x0F); // display on, brightness 15
    ppu.writeReg(0x01, 0x00); // OBSEL: 8x8 small OBJ, base 0
    ppu.writeReg(0x05, 0x00); // BGMODE 0 (mode does not affect 4bpp OBJ)
    // OBJ tile 0: pixel colour index 1 on every row (plane 0 set).
    for (int py = 0; py < 8; ++py) ppu.vram()[py * 2] = 0xFF;
    // OAM entries 0 and 1: palette 0 at x=10, palette 4 at x=20 on row 0.
    ppu.oam()[0] = 10; ppu.oam()[1] = 0; ppu.oam()[2] = 0; ppu.oam()[3] = 0;
    ppu.oam()[4] = 20; ppu.oam()[5] = 0; ppu.oam()[6] = 0; ppu.oam()[7] = 8;
    ppu.cgram()[128 + 0 * 16 + 1] = 0x001F; // OBJ palette 0 colour 1: red
    ppu.cgram()[128 + 4 * 16 + 1] = 0x03E0; // OBJ palette 4 colour 1: green
    ppu.writeReg(0x32, 0x80u | 0x1Fu); // COLDATA: fixed blue = 31
    ppu.writeReg(0x30, 0x00); // CGWSEL: math always, fixed colour
    ppu.writeReg(0x31, 0x10); // CGADSUB: OBJ math
    ppu.writeReg(0x2C, 0x10); // TM: OBJ main screen
    SnesFramebuffer fb;
    ppu.render(fb);
    // Palette 0-3 OBJ pixels ignore CGADSUB bit 4 (raw red); palette 4-7
    // pixels receive the fixed-colour addition (red? green + blue = cyan).
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 10], 0xFFFF0000u);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 20], 0xFF00FFFFu);
}

TEST(snes_ppu_per_scanline_register_snapshots) {
    // HDMA can change a PPU register between rows (Contra III switches TM
    // and BGMODE on its title screen). Rendering consumes one snapshot per
    // visible row and leaves the live register file unchanged afterwards.
    SnesPpu ppu;
    setupSolidBg1(ppu);
    ppu.writeReg(0x2C, 0x01); // BG1 main screen
    SnesPpuRegSnapshot lines[SnesFramebuffer::kHeight];
    SnesPpuRegSnapshot base{};
    ppu.saveRegSnapshot(base);
    for (int y = 0; y < SnesFramebuffer::kHeight; ++y) {
        lines[y] = base;
        if (y >= 112) lines[y].tm = 0x00; // lower half shows backdrop only
    }
    SnesFramebuffer fb;
    ppu.render(fb, lines);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth], 0xFF0000FFu);      // BG1 blue
    EXPECT_EQ(fb.pixels[112 * SnesFramebuffer::kWidth], 0xFFFF0000u);    // backdrop red
    EXPECT_EQ(ppu.tm(), static_cast<u8>(0x01)); // live state restored
}

TEST(snes_machine_general_hdma_updates_non_window_register_per_line) {
    // Synthetic LoROM: CPU enables HDMA channel 0 on TM ($212C) with a table
    // at $00:9000 (file offset $1000): 80h non-repeat 128 lines with TM=1,
    // then 01h single line with TM=0, then 00h terminate. The 80h header is
    // non-repeat 128 (Contra III uses this layout for its title screen), not
    // repeat 128; a regression here would consume data/graphics bytes.
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 table[] = {0x80, 0x01, 0x01, 0x00, 0x00};
    std::memcpy(rom.data() + 0x1000, table, sizeof table);
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE (emulation -> native)
        0xE2, 0x30,                   // SEP #$30 (8-bit A/X/Y)
        0xA9, 0x00, 0x8D, 0x00, 0x43, // LDA #$00 ; STA $4300 (1-byte direct)
        0xA9, 0x2C, 0x8D, 0x01, 0x43, // LDA #$2C ; STA $4301 (BBAD = TM)
        0xA9, 0x00, 0x8D, 0x02, 0x43, // A1TL = $00
        0xA9, 0x90, 0x8D, 0x03, 0x43, // A1TH = $90
        0xA9, 0x00, 0x8D, 0x04, 0x43, // A1B = $00
        0xA9, 0x01, 0x8D, 0x0C, 0x42, // HDMAEN = ch0
        0x80, 0xFE,                   // BRA $ (idle loop)
    };
    std::memcpy(rom.data(), code, sizeof code);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    SnesPpu& ppu = machine.ppu();
    // Solid blue BG1 tile 0 / BG1 map at $0800, red backdrop.
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[py * 2] = 0xFF;
        ppu.vram()[py * 2 + 1] = 0x00;
    }
    ppu.writeReg(0x00, 0x0F);
    ppu.writeReg(0x05, 0x00); // mode 0
    ppu.writeReg(0x07, 0x04); // BG1SC map base $0800
    ppu.writeReg(0x0B, 0x00);
    ppu.cgram()[0] = 0x001F; // backdrop red
    ppu.cgram()[1] = 0x7C00; // BG1 colour 1 blue
    machine.runFrame(0);
    const SnesFramebuffer& fb = machine.framebuffer();
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth], 0xFF0000FFu);   // TM=1: BG1 blue
    EXPECT_EQ(fb.pixels[127 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    EXPECT_EQ(fb.pixels[128 * SnesFramebuffer::kWidth], 0xFFFF0000u); // TM=0: backdrop red
    EXPECT_EQ(fb.pixels[223 * SnesFramebuffer::kWidth], 0xFFFF0000u);
}

TEST(snes_ppu_stat78_reports_pal_frame_rate_strap) {
    SnesPpu ppu;
    ppu.reset();
    EXPECT_EQ(ppu.stat78() & 0x10, 0x00);
    ppu.setPal(true);
    EXPECT_EQ(ppu.stat78() & 0x10, 0x10);
    ppu.setPal(false);
    EXPECT_EQ(ppu.stat78() & 0x10, 0x00);
}

TEST(snes_machine_reverse_dma_zero_fill_from_mpyl) {
    // DMAP bit7 selects B-bus -> CPU memory. Chrono Trigger's Dma_ZeroFill
    // reads MPYL ($2134, zero with M7A=M7B=0) into WRAM to clear state; an
    // A->B-only implementation left the field work block untouched.
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    auto& wram = machine.bus().wram();
    for (size_t i = 0x2000; i < 0x2010; ++i) wram[i] = 0xAA;
    // M7A = 0, M7B = 0 -> MPYL = 0.
    machine.write(0x211B, 0x00);
    machine.write(0x211B, 0x00);
    machine.write(0x211C, 0x00);
    machine.write(0x211C, 0x00);
    machine.write(0x4370, 0x80); // DMAP7: B->A, mode 0, increment
    machine.write(0x4371, 0x34); // BBAD7 = MPYL
    machine.write(0x4372, 0x00); // A1T7 = $7E:2000 (destination)
    machine.write(0x4373, 0x20);
    machine.write(0x4374, 0x7E);
    machine.write(0x4375, 0x10); // DAS7 = 16 bytes
    machine.write(0x4376, 0x00);
    machine.write(0x420B, 0x80); // start channel 7
    for (size_t i = 0x2000; i < 0x2010; ++i) EXPECT_EQ(wram[i], static_cast<u8>(0));
    // A1T must advance past the transferred bytes.
    EXPECT_EQ(machine.dmaReg(7, 2), static_cast<u8>(0x10));
    EXPECT_EQ(machine.dmaReg(7, 3), static_cast<u8>(0x20));
}
