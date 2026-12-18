#include "test_framework.h"
#include "snes/ppu.h"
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
