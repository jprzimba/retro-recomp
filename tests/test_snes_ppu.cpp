#include "test_framework.h"
#include "core/snes/ppu.h"
#include "core/snes/machine.h"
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

TEST(snes_ppu_equal_priority_sprites_use_lower_oam_index_on_top) {
    // Two sprites at the same coordinates and OBJ priority must resolve in
    // favour of the lower OAM index (Ares/Snes9x behavior). Mega Man X's HUD
    // relies on this: the life-bar fill sprite (OAM 2) sits under an empty
    // overlay sprite (OAM 3) at the same position, and the old renderer let
    // the higher index win, hiding the top half of the gauge.
    SnesPpu ppu;
    ppu.reset();
    ppu.writeReg(0x00, 0x0F); // display on, brightness 15
    ppu.writeReg(0x01, 0x00); // OBSEL: 8x8 small OBJ, base 0
    ppu.writeReg(0x05, 0x00); // BGMODE 0
    // Tile 0: colour index 1 (plane 0 set). Tile 1: colour index 2 (plane 1).
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[py * 2] = 0xFF;
        ppu.vram()[32 + py * 2 + 1] = 0xFF;
    }
    // OAM entry 0: tile 0; entry 1: tile 1, same x/y/priority/palette.
    ppu.oam()[0] = 10; ppu.oam()[1] = 0; ppu.oam()[2] = 0; ppu.oam()[3] = 0;
    ppu.oam()[4] = 10; ppu.oam()[5] = 0; ppu.oam()[6] = 1; ppu.oam()[7] = 0;
    ppu.cgram()[128 + 1] = 0x001F; // OBJ palette 0 colour 1: red
    ppu.cgram()[128 + 2] = 0x03E0; // OBJ palette 0 colour 2: green
    ppu.writeReg(0x2C, 0x10); // TM: OBJ main screen
    SnesFramebuffer fb;
    ppu.render(fb);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 10], 0xFFFF0000u);
}

TEST(snes_ppu_obj_priority0_stays_behind_bg_layers) {
    // SNES mode-0 priority order is OBJ3 > BG1.1 > BG2.1 > OBJ2 > BG1.0 >
    // BG2.0 > OBJ1 > BG3.1 > BG4.1 > OBJ0 > BG3.0 > BG4.0. Mortal Kombat II's
    // select-screen fade uses OBJ priority 0 as a grey subscreen mask that
    // must stay behind the BG1 portrait on the main screen. The old non-mode-1
    // scores put every OBJ priority above every BG layer, replacing the
    // portrait with a flat grey rectangle.
    SnesPpu ppu;
    setupSolidBg1(ppu);
    ppu.cgram()[128 + 1] = 0x001F; // OBJ palette 0 colour 1: red
    ppu.oam()[0] = 10; ppu.oam()[1] = 0; ppu.oam()[2] = 0; ppu.oam()[3] = 0x00; // priority 0
    ppu.oam()[4] = 30; ppu.oam()[5] = 0; ppu.oam()[6] = 0; ppu.oam()[7] = 0x30; // priority 3
    ppu.writeReg(0x2C, 0x11); // TM: BG1 + OBJ main screen
    SnesFramebuffer fb;
    ppu.render(fb);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 10], 0xFF0000FFu); // BG1 blue over OBJ0
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 30], 0xFFFF0000u); // OBJ3 red in front
}

TEST(snes_ppu_negative_oam_x_wraps_at_left_edge) {
    // 9-bit OAM X values 0x100..0x1FF are negative positions. 0x1FC is -4, so
    // columns 0..3 of an 8x8 sprite remain visible at the left edge. Mortal
    // Kombat II's secret-intro Shao Kahn walk-in uses this; treating the raw
    // 9-bit value as positive 508 discarded the partially visible sprite.
    SnesPpu ppu;
    ppu.reset();
    ppu.writeReg(0x00, 0x0F); // display on, brightness 15
    ppu.writeReg(0x01, 0x00); // OBSEL: 8x8 small OBJ, base 0
    ppu.writeReg(0x05, 0x00); // BGMODE 0
    for (int py = 0; py < 8; ++py) ppu.vram()[py * 2] = 0xFF; // tile 0 colour 1
    // Hide every OAM entry, then place sprite 0 at raw X 0x1FC (-4).
    for (int i = 0; i < 128; ++i) ppu.oam()[i * 4 + 1] = 232;
    ppu.oam()[0] = 0xFC; // X low byte 0xFC
    ppu.oam()[1] = 0;    // VPos 0 -> screen Y 1
    ppu.oam()[2] = 0;    // tile 0
    ppu.oam()[3] = 0;    // palette 0, priority 0
    ppu.oam()[512] = 0x01; // sprite 0 X high bit = 1 -> raw 0x1FC (-4)
    ppu.cgram()[128 + 1] = 0x001F; // OBJ palette 0 colour 1: red
    ppu.writeReg(0x2C, 0x10); // TM: OBJ main screen
    SnesFramebuffer fb;
    ppu.render(fb);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 0], 0xFFFF0000u);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 3], 0xFFFF0000u);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 4], 0xFF000000u);
}

TEST(snes_ppu_vmain_9_10bit_address_translation) {
    // VMAIN 9/10-bit rotations rotate the low bits of the VRAM word address.
    // The 9-bit form keeps the bit-plane bit0 (P) and shifts it to bit3; the
    // 10-bit form keeps bits0-1 (PP) and shifts them to bits3-4. Dropping
    // those bits placed tilemap writes in the wrong half of the map (MK1
    // menu highlight palette attributes).
    auto writeWord = [](SnesPpu& ppu, u16 wordAddr, u8 lo, u8 hi) {
        ppu.writeReg(0x16, static_cast<u8>(wordAddr & 0xFF));
        ppu.writeReg(0x17, static_cast<u8>(wordAddr >> 8));
        ppu.writeReg(0x18, lo);
        ppu.writeReg(0x19, hi);
    };
    SnesPpu ppu;
    ppu.reset();
    ppu.writeReg(0x15, 0x88); // 9-bit rotation, increment after high byte
    writeWord(ppu, 0x0001, 0x11, 0x22); // P=1 -> mapped word 0x0008
    EXPECT_EQ(ppu.vram()[0x0010], static_cast<u8>(0x11));
    EXPECT_EQ(ppu.vram()[0x0011], static_cast<u8>(0x22));
    EXPECT_EQ(ppu.vram()[0x0000], static_cast<u8>(0x00));

    ppu.reset();
    ppu.writeReg(0x15, 0x8C); // 10-bit rotation, increment after high byte
    writeWord(ppu, 0x0002, 0x33, 0x44); // PP=2 -> mapped word 0x0010
    EXPECT_EQ(ppu.vram()[0x0020], static_cast<u8>(0x33));
    EXPECT_EQ(ppu.vram()[0x0021], static_cast<u8>(0x44));
    EXPECT_EQ(ppu.vram()[0x0000], static_cast<u8>(0x00));
}

TEST(snes_ppu_mpyl_general_multiply_uses_m7b_high_byte) {
    // Outside Mode7 drawing (e.g. VBlank/forced blank), MPYL/M/H is
    // M7A * (M7B >> 8) with signed operands. MK1's menu setup reads MPYL to
    // compute its tilemap row pointer; using M7B's low byte instead of the
    // signed high byte shifted the selection highlight into the hidden map.
    auto writeTwice = [](SnesPpu& ppu, u8 reg, u16 value) {
        ppu.writeReg(reg, static_cast<u8>(value & 0xFF));
        ppu.writeReg(reg, static_cast<u8>(value >> 8));
    };
    SnesPpu ppu;
    ppu.reset();
    writeTwice(ppu, 0x1B, 5);      // M7A = 5
    writeTwice(ppu, 0x1C, 0x0100); // M7B high byte signed +1, low byte 0
    EXPECT_EQ(ppu.readReg(0x34), static_cast<u8>(0x05));
    EXPECT_EQ(ppu.readReg(0x35), static_cast<u8>(0x00));
    EXPECT_EQ(ppu.readReg(0x36), static_cast<u8>(0x00));
    writeTwice(ppu, 0x1C, 0x01FF); // low byte ignored by the multiply
    EXPECT_EQ(ppu.readReg(0x34), static_cast<u8>(0x05));
    writeTwice(ppu, 0x1B, static_cast<u16>(0xFFFE)); // M7A = -2
    writeTwice(ppu, 0x1C, 0x0100);                   // product = -2
    EXPECT_EQ(ppu.readReg(0x34), static_cast<u8>(0xFE));
    EXPECT_EQ(ppu.readReg(0x35), static_cast<u8>(0xFF));
    EXPECT_EQ(ppu.readReg(0x36), static_cast<u8>(0xFF));
}

TEST(snes_ppu_mode7_center_scroll_transform) {
    // Mode7 uses signed 13-bit M7X/M7Y centers and M7HOFS/M7VOFS offsets with
    // 8.8 fixed-point matrix terms; identity scale with offset=center=8 must
    // sample layer (x+8, y+8). MK1's intro logo matrix relies on this (the old
    // implementation shifted centers/offsets by >>5 and sent the logo flying
    // to the top of the screen).
    auto writeTwice = [](SnesPpu& ppu, u8 reg, u16 value) {
        ppu.writeReg(reg, static_cast<u8>(value & 0xFF));
        ppu.writeReg(reg, static_cast<u8>(value >> 8));
    };
    SnesPpu ppu;
    ppu.reset();
    ppu.writeReg(0x00, 0x0F); // display on, brightness 15
    ppu.writeReg(0x05, 0x07); // Mode 7
    ppu.writeReg(0x2C, 0x01); // TM: BG1 main screen
    ppu.writeReg(0x1A, 0x00); // M7SEL: no flip, wrap
    for (u32 tile = 0; tile < 4; ++tile) {
        for (u32 i = 0; i < 64; ++i) {
            const u32 word = tile * 64 + i;
            ppu.vram()[word * 2 + 1] = static_cast<u8>(tile + 1); // 8bpp pixels
        }
    }
    auto setMapTile = [&](int tx, int ty, u8 tile) {
        ppu.vram()[static_cast<u32>((ty * 128 + tx) * 2)] = tile;
    };
    setMapTile(0, 0, 0);
    setMapTile(1, 0, 1);
    setMapTile(0, 1, 2);
    setMapTile(1, 1, 3);
    ppu.cgram()[1] = 0x001F; // red
    ppu.cgram()[2] = 0x03E0; // green
    ppu.cgram()[3] = 0x7C00; // blue
    ppu.cgram()[4] = 0x03FF; // yellow
    writeTwice(ppu, 0x1B, 0x0100); // M7A = 1.0
    writeTwice(ppu, 0x1C, 0x0000); // M7B = 0
    writeTwice(ppu, 0x1D, 0x0000); // M7C = 0
    writeTwice(ppu, 0x1E, 0x0100); // M7D = 1.0
    writeTwice(ppu, 0x1F, 8);      // M7X = 8
    writeTwice(ppu, 0x20, 8);      // M7Y = 8
    writeTwice(ppu, 0x0D, 8);      // M7HOFS = 8
    writeTwice(ppu, 0x0E, 8);      // M7VOFS = 8
    SnesFramebuffer fb;
    ppu.render(fb);
    // Row 0 samples PPU V=1 -> layer (8, 9), tile (1,1) = tile 3 yellow.
    EXPECT_EQ(fb.pixels[0], 0xFFFFFF00u);
    // x=128 samples layer x=136 -> tile col 17 (default map tile 0 = red).
    EXPECT_EQ(fb.pixels[128], 0xFFFF0000u);
}

TEST(snes_ppu_mode2_offset_per_tile) {
    // Mode 2 repurposes BG3's tilemap as per-column scroll overrides. Row 0
    // holds horizontal entries and row 1 (+32 words) vertical entries; an
    // entry applies to BG1 when bit 13 is set, and the leftmost visible tile
    // column is exempt. Mortal Kombat II's secret-intro Kintaro crushes the
    // Acclaim logo with this effect.
    SnesPpu ppu;
    ppu.reset();
    ppu.writeReg(0x00, 0x0F); // display on, brightness 15
    ppu.writeReg(0x05, 0x02); // BGMODE 2 (BG1/BG2 4bpp, BG3 offset table)
    ppu.writeReg(0x07, 0x04); // BG1SC map base $0800
    ppu.writeReg(0x09, 0x08); // BG3SC offset table base $1000
    ppu.writeReg(0x0B, 0x00); // BG12NBA char base 0
    ppu.writeReg(0x2C, 0x01); // TM: BG1 main screen
    ppu.cgram()[1] = 0x001F;  // red
    ppu.cgram()[2] = 0x03E0;  // green
    ppu.cgram()[3] = 0x7C00;  // blue
    ppu.cgram()[4] = 0x03FF;  // yellow (red+green)

    // 4bpp tiles 0..3 in colour indices 1..4.
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[0 * 32 + py * 2] = 0xFF;      // tile 0: colour 1 (red)
        ppu.vram()[1 * 32 + py * 2 + 1] = 0xFF;  // tile 1: colour 2 (green)
        ppu.vram()[2 * 32 + py * 2] = 0xFF;      // tile 2: colour 3 (blue)
        ppu.vram()[2 * 32 + py * 2 + 1] = 0xFF;
        ppu.vram()[3 * 32 + 16 + py * 2] = 0xFF; // tile 3: colour 4 (yellow)
    }
    auto setMap = [&](u32 base, int tx, int ty, u16 tile) {
        const u32 addr = base + static_cast<u32>((ty * 32 + tx) * 2);
        ppu.vram()[addr] = static_cast<u8>(tile & 0xFF);
        ppu.vram()[addr + 1] = static_cast<u8>(tile >> 8);
    };
    setMap(0x0800, 0, 0, 0); // normal: col 0 red
    setMap(0x0800, 1, 0, 1); // normal col 1 would be green
    setMap(0x0800, 2, 0, 0);
    setMap(0x0800, 3, 0, 2); // blue at layer col 3
    setMap(0x0800, 3, 1, 3); // yellow at layer row 1 col 3
    // BG3 entry 0: H override for BG1 = 16, V override for BG1 = 8.
    ppu.vram()[0x1000] = static_cast<u8>((0x2000 | 16) & 0xFF);
    ppu.vram()[0x1001] = static_cast<u8>((0x2000 | 16) >> 8);
    ppu.vram()[0x1040] = static_cast<u8>((0x2000 | 8) & 0xFF);
    ppu.vram()[0x1041] = static_cast<u8>((0x2000 | 8) >> 8);

    SnesFramebuffer fb;
    ppu.render(fb);
    // Output row 0 samples PPU V=1; V override 8 lands on BG1 map row 1.
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 0], 0xFFFF0000u);  // first column exempt: red
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 8], 0xFFFFFF00u);  // H16+V8 -> row1 col3 yellow
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 16], 0xFFFF0000u); // entry 1 absent -> normal col2 red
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



TEST(snes_machine_midframe_hdma_enable_resumes_preloaded_a2a_ntrl) {
    // Street Fighter II (Fight Again) preloads HDMA channel A2A/NTRL during
    // VBlank with $420C disabled, then writes $420C within the visible frame to
    // enable the channels only for the drawn band. Hardware keeps the preloaded
    // A2A cursor/NTRL counter for channels disabled at V=0; enabling mid-frame
    // must resume that state (first line consumes the preloaded NTRL count and
    // reads the table header, subsequent lines follow its repeat/pause cadence).
    // Here A1T points at a deliberately different table so using A1T or
    // restarting the header immediately would produce the wrong TM sequence.
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 tableA1T[] = {0x01, 0x00, 0x00}; // would set TM=0 (red)
    const u8 tableA2A[] = {
        0x84,             // repeat 4 lines, one 1-byte unit per line
        0x00, 0x01, 0x00, 0x01, // TM red, blue, red, blue
        0x00,             // terminate
    };
    std::memcpy(rom.data() + 0x1100, tableA1T, sizeof tableA1T); // $00:9100
    std::memcpy(rom.data() + 0x1200, tableA2A, sizeof tableA2A); // $00:9200
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xE2, 0x30,                   // SEP #$30
        0xA9, 0x00, 0x8D, 0x00, 0x43, // DMAP0 = direct mode 0 (1 byte)
        0xA9, 0x2C, 0x8D, 0x01, 0x43, // BBAD0 = TM ($212C)
        0xA9, 0x00, 0x8D, 0x02, 0x43, // A1T0L = $00
        0xA9, 0x91, 0x8D, 0x03, 0x43, // A1T0H = $91
        0xA9, 0x00, 0x8D, 0x04, 0x43, // A1B0 = $00
        0xA9, 0x00, 0x8D, 0x08, 0x43, // A2A0L = $00
        0xA9, 0x92, 0x8D, 0x09, 0x43, // A2A0H = $92 (preloaded table)
        0xA9, 0x01, 0x8D, 0x0A, 0x43, // NTRL0 = 1 line (pause flag)
        0xA2, 0xC0,                   // LDX #$C0: delay enable into the frame
        0xCA,                         // DEX
        0xD0, 0xFD,                   // BNE DEX
        0xA9, 0x01, 0x8D, 0x0C, 0x42, // HDMAEN = ch0 (mid-frame)
        0x80, 0xFE,                   // BRA $ (idle)
    };
    std::memcpy(rom.data(), code, sizeof code);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    SnesPpu& ppu = machine.ppu();
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[py * 2] = 0xFF;
        ppu.vram()[py * 2 + 1] = 0x00;
    }
    ppu.writeReg(0x00, 0x0F);
    ppu.writeReg(0x05, 0x00);
    ppu.writeReg(0x07, 0x04); // BG1SC map base $0800
    ppu.writeReg(0x0B, 0x00);
    ppu.writeReg(0x2C, 0x01); // TM: BG1 main screen (blue)
    ppu.cgram()[0] = 0x001F; // backdrop red
    ppu.cgram()[1] = 0x7C00; // BG1 colour 1 blue
    machine.runFrame(0);
    const SnesFramebuffer& fb = machine.framebuffer();
    const int redRow = [&]() {
        for (int y = 0; y < SnesFramebuffer::kHeight; ++y) {
            if (fb.pixels[y * SnesFramebuffer::kWidth] == 0xFFFF0000u) return y;
        }
        return -1;
    }();
    EXPECT_TRUE(redRow >= 5);          // enable happened inside the visible frame
    EXPECT_TRUE(redRow <= 40);         // ... and before the first transfer line
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth], 0xFF0000FFu); // A1T not used
    if (redRow >= 5) {
        EXPECT_EQ(fb.pixels[(redRow - 1) * SnesFramebuffer::kWidth], 0xFF0000FFu);
        EXPECT_EQ(fb.pixels[redRow * SnesFramebuffer::kWidth], 0xFFFF0000u);       // TM=0
        EXPECT_EQ(fb.pixels[(redRow + 1) * SnesFramebuffer::kWidth], 0xFF0000FFu); // TM=1
        EXPECT_EQ(fb.pixels[(redRow + 2) * SnesFramebuffer::kWidth], 0xFFFF0000u); // TM=0
        EXPECT_EQ(fb.pixels[(redRow + 3) * SnesFramebuffer::kWidth], 0xFF0000FFu); // TM=1
        // 00h terminator must stop the channel; otherwise stray table bytes
        // would keep clearing TM below the entry.
        EXPECT_EQ(fb.pixels[(redRow + 4) * SnesFramebuffer::kWidth], 0xFF0000FFu);
        EXPECT_EQ(fb.pixels[(redRow + 40) * SnesFramebuffer::kWidth], 0xFF0000FFu);
    }
}

TEST(snes_machine_hdma_direct_mode2_writes_scroll_register_twice) {
    // SF2's vertical HDMA channels use DMAP mode 2 (two bytes to the same
    // B-bus address): the two data bytes are two writes to BG1VOFS/BG2VOFS, so
    // a table unit F0h,FFh programs scroll 0xFFF0 (effective vertical offset
    // 240). The second byte must go through the write-twice scroll latch, not a
    // plain byte store.
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 table[] = {0x04, 0xF0, 0xFF, 0x00};
    std::memcpy(rom.data() + 0x1000, table, sizeof table); // $00:9000
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xE2, 0x30,                   // SEP #$30
        0xA9, 0x02, 0x8D, 0x00, 0x43, // DMAP0 = direct mode 2 (2 bytes same addr)
        0xA9, 0x0E, 0x8D, 0x01, 0x43, // BBAD0 = BG1VOFS ($210E)
        0xA9, 0x00, 0x8D, 0x02, 0x43, // A1T0L = $00
        0xA9, 0x90, 0x8D, 0x03, 0x43, // A1T0H = $90
        0xA9, 0x00, 0x8D, 0x04, 0x43, // A1B0 = $00
        0xA9, 0x01, 0x8D, 0x0C, 0x42, // HDMAEN = ch0
        0x80, 0xFE,                   // BRA $ (idle)
    };
    std::memcpy(rom.data(), code, sizeof code);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    SnesPpu& ppu = machine.ppu();
    // BG1 tile 0 = colour 1 (blue), tile 1 = colour 2 (red).
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[py * 2] = 0xFF;
        ppu.vram()[py * 2 + 1] = 0x00;
        ppu.vram()[16 + py * 2] = 0x00;
        ppu.vram()[16 + py * 2 + 1] = 0xFF;
    }
    // Map row 0 uses tile 1 (red); all other rows default to tile 0 (blue).
    for (int tx = 0; tx < 32; ++tx) {
        ppu.vram()[0x0800 + tx * 2] = 0x01;
        ppu.vram()[0x0800 + tx * 2 + 1] = 0x00;
    }
    ppu.writeReg(0x00, 0x0F);
    ppu.writeReg(0x05, 0x00); // mode 0
    ppu.writeReg(0x07, 0x04); // BG1SC map base $0800, 32x32
    ppu.writeReg(0x0B, 0x00);
    ppu.writeReg(0x2C, 0x01); // BG1 main screen
    ppu.cgram()[0] = 0x03E0;  // backdrop green
    ppu.cgram()[1] = 0x7C00;  // blue
    ppu.cgram()[2] = 0x001F;  // red
    machine.runFrame(0);
    const SnesFramebuffer& fb = machine.framebuffer();
    // Scroll 0xFFF0 has effective low 8 bits 0xF0: pattern row y+1+240 wraps
    // map row 0 into output rows 15..22.
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    EXPECT_EQ(fb.pixels[14 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    EXPECT_EQ(fb.pixels[15 * SnesFramebuffer::kWidth], 0xFFFF0000u);
    EXPECT_EQ(fb.pixels[22 * SnesFramebuffer::kWidth], 0xFFFF0000u);
    EXPECT_EQ(fb.pixels[23 * SnesFramebuffer::kWidth], 0xFF0000FFu);
}

TEST(snes_machine_hdma_cgram_palette_changes_per_scanline) {
    // Synthetic LoROM: HDMA channel 4 in direct mode 3 with BBAD=$21 writes
    // [$2121,$2121,$2122,$2122] per line (CGRAM address followed by a 16-bit
    // colour). Mortal Kombat II uses this to rotate OBJ palette entries on its
    // tower / Battle Plan portraits. The HDMA replay must allow CGRAM data
    // ($2122) and preserve a per-scanline CGRAM snapshot for the renderer.
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 table[] = {
        0x84,                         // repeat 4 lines, one 4-byte unit per line
        0x01, 0x01, 0x1F, 0x00,       // line 0: CGRAM[1] = red   (0x001F)
        0x01, 0x01, 0xE0, 0x03,       // line 1: CGRAM[1] = green (0x03E0)
        0x01, 0x01, 0x00, 0x7C,       // line 2: CGRAM[1] = blue  (0x7C00)
        0x01, 0x01, 0xFF, 0x7F,       // line 3: CGRAM[1] = white (0x7FFF)
        0x00,                         // terminate
    };
    std::memcpy(rom.data() + 0x1000, table, sizeof table);
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xE2, 0x30,                   // SEP #$30
        0xA9, 0x03, 0x8D, 0x40, 0x43, // DMAP4 = direct mode 3 (4 bytes/line)
        0xA9, 0x21, 0x8D, 0x41, 0x43, // BBAD4 = $21 -> $2121/$2122 pattern
        0xA9, 0x00, 0x8D, 0x42, 0x43, // A1TL4 = $00
        0xA9, 0x90, 0x8D, 0x43, 0x43, // A1TH4 = $90
        0xA9, 0x00, 0x8D, 0x44, 0x43, // A1B4 = $00
        0xA9, 0x10, 0x8D, 0x0C, 0x42, // HDMAEN = channel 4
        0x80, 0xFE,                   // BRA $ (idle)
    };
    std::memcpy(rom.data(), code, sizeof code);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    SnesPpu& ppu = machine.ppu();
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[py * 2] = 0xFF;     // tile 0 colour index 1
        ppu.vram()[py * 2 + 1] = 0x00;
    }
    ppu.writeReg(0x00, 0x0F); // display on, brightness 15
    ppu.writeReg(0x05, 0x00); // mode 0
    ppu.writeReg(0x07, 0x04); // BG1 tilemap base $0800
    ppu.writeReg(0x0B, 0x00); // BG1 char base 0
    ppu.writeReg(0x2C, 0x01); // TM: BG1
    ppu.cgram()[1] = 0x7C00;  // baseline blue before HDMA replay
    machine.runFrame(0);
    const SnesFramebuffer& fb = machine.framebuffer();
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth], 0xFFFF0000u); // red
    EXPECT_EQ(fb.pixels[1 * SnesFramebuffer::kWidth], 0xFF00FF00u); // green
    EXPECT_EQ(fb.pixels[2 * SnesFramebuffer::kWidth], 0xFF0000FFu); // blue
    EXPECT_EQ(fb.pixels[3 * SnesFramebuffer::kWidth], 0xFFFFFFFFu); // white
}

TEST(snes_machine_midframe_hdma_enable_uses_a2ax_and_starts_next_scanline) {
    // Street Fighter II: The World Warrior enables HDMA channels during the
    // visible period (around scanline 21) after preloading the live A2Ax/NTRL
    // table pointer registers in the previous VBlank. The replay must
    // initialize channels enabled by a mid-frame $420C write from A2Ax (not
    // only channels active at frame start) and start transferring on the
    // following scanline. Here a V-IRQ at V=10 writes $420C=01; A1T points to
    // a decoy table (TM=0) while A2A1 points to the real table (TM=1). Rows
    // 0..10 stay on the backdrop and row 11 onwards enable BG1.
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 table[] = {0x80, 0x01, 0x01, 0x00, 0x00};
    std::memcpy(rom.data() + 0x1000, table, sizeof table); // $00:9000 (A2A1)
    const u8 decoy[] = {0x80, 0x00, 0x00};
    std::memcpy(rom.data() + 0x1100, decoy, sizeof decoy); // $00:9100 (A1T)
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xC2, 0x30,                   // REP #$30
        0xE2, 0x20,                   // SEP #$20
        0xA9, 0x00, 0x8D, 0x00, 0x43, // DMAP0 = direct 1-byte
        0xA9, 0x2C, 0x8D, 0x01, 0x43, // BBAD0 = TM ($212C)
        0xA9, 0x00, 0x8D, 0x02, 0x43, // A1TL = $00
        0xA9, 0x91, 0x8D, 0x03, 0x43, // A1TH = $91 (decoy table)
        0xA9, 0x00, 0x8D, 0x04, 0x43, // A1B = $00
        0xA9, 0x00, 0x8D, 0x08, 0x43, // A2A1L = $00
        0xA9, 0x90, 0x8D, 0x09, 0x43, // A2A1H = $90 (real table)
        0xA9, 0x01, 0x8D, 0x0A, 0x43, // NTRL1 = 1 line (pause flag)
        0xA9, 0x0A,                   // VTIME = 10
        0x8D, 0x09, 0x42,
        0x9C, 0x0A, 0x42,
        0x9C, 0x07, 0x42,
        0x9C, 0x08, 0x42,
        0xA9, 0x21,                   // V-IRQ mode 2 + joypad
        0x8D, 0x00, 0x42,
        0xC2, 0x20,                   // REP #$20
        0x58,                         // CLI
        0x80, 0xFE,                   // BRA $
    };
    std::memcpy(rom.data(), code, sizeof code);
    rom[0x7FEE] = 0x00; // native IRQ vector -> $00:A000
    rom[0x7FEF] = 0xA0;
    const u8 handler[] = {
        0x48,                         // PHA (16-bit A)
        0xA9, 0x01, 0x00,             // LDA #$0001
        0x8D, 0x0C, 0x42,             // STA $420C (enable HDMA ch0)
        0xAD, 0x11, 0x42,             // LDA $4211 (ack)
        0x68,                         // PLA
        0x40,                         // RTI
    };
    std::memcpy(rom.data() + 0x2000, handler, sizeof handler);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    SnesPpu& ppu = machine.ppu();
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[py * 2] = 0xFF;
        ppu.vram()[py * 2 + 1] = 0x00;
    }
    ppu.writeReg(0x00, 0x0F);
    ppu.writeReg(0x05, 0x00);
    ppu.writeReg(0x07, 0x04);
    ppu.writeReg(0x0B, 0x00);
    ppu.cgram()[0] = 0x001F; // backdrop red
    ppu.cgram()[1] = 0x7C00; // BG1 blue
    machine.runFrame(0);
    const SnesFramebuffer& fb = machine.framebuffer();
    EXPECT_EQ(fb.pixels[10 * SnesFramebuffer::kWidth], 0xFFFF0000u);  // old TM=0
    EXPECT_EQ(fb.pixels[11 * SnesFramebuffer::kWidth], 0xFF0000FFu);  // TM=1 from next row
    EXPECT_EQ(fb.pixels[138 * SnesFramebuffer::kWidth], 0xFF0000FFu); // 128 lines from row 11
    EXPECT_EQ(fb.pixels[139 * SnesFramebuffer::kWidth], 0xFFFF0000u); // 1-line TM=0 entry
    EXPECT_EQ(machine.hdmaEn(), static_cast<u8>(0x01));
    EXPECT_EQ(machine.jitStats().compileFailures, 0ull);
}

TEST(snes_machine_hdma_enable_after_scanline_start_applies_next_line) {
    // HDMA transfers occur near H-counter 1106 (dot ~276) of each scanline.
    // Yoshi's Island enables HDMA late in a line after that point; the
    // enable must apply to the following scanline's HDMA transfer, not the
    // current one. A V+H timer IRQ at V=10, H=295 writes $420C after the
    // HDMA start point of line 10, so with the preloaded NTRL/A2A state the
    // first table write must land on row 12 (row 11 only reads the header).
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 table[] = {0x80, 0x01, 0x01, 0x00, 0x00};
    std::memcpy(rom.data() + 0x1000, table, sizeof table); // $00:9000 (A2A1)
    const u8 decoy[] = {0x80, 0x00, 0x00};
    std::memcpy(rom.data() + 0x1100, decoy, sizeof decoy); // $00:9100 (A1T)
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xC2, 0x30,                   // REP #$30
        0xE2, 0x20,                   // SEP #$20
        0xA9, 0x00, 0x8D, 0x00, 0x43, // DMAP0 = direct 1-byte
        0xA9, 0x2C, 0x8D, 0x01, 0x43, // BBAD0 = TM ($212C)
        0xA9, 0x00, 0x8D, 0x02, 0x43, // A1TL = $00
        0xA9, 0x91, 0x8D, 0x03, 0x43, // A1TH = $91 (decoy table)
        0xA9, 0x00, 0x8D, 0x04, 0x43, // A1B = $00
        0xA9, 0x00, 0x8D, 0x08, 0x43, // A2A1L = $00
        0xA9, 0x90, 0x8D, 0x09, 0x43, // A2A1H = $90 (real table)
        0xA9, 0x01, 0x8D, 0x0A, 0x43, // NTRL1 = 1 line (pause flag)
        0xA9, 0x27, 0x8D, 0x07, 0x42, // HTIME = 295
        0xA9, 0x01, 0x8D, 0x08, 0x42, // HTIMEH bit0
        0xA9, 0x0A, 0x8D, 0x09, 0x42, // VTIME = 10
        0x9C, 0x0A, 0x42,             // VTIMEH = 0
        0xA9, 0x31, 0x8D, 0x00, 0x42, // NMITIMEN = V+H IRQ mode 3
        0x58,                         // CLI
        0x80, 0xFE,                   // BRA $
    };
    std::memcpy(rom.data(), code, sizeof code);
    rom[0x7FEE] = 0x00; // native IRQ vector -> $00:A000
    rom[0x7FEF] = 0xA0;
    const u8 handler[] = {
        0xE2, 0x20,                   // SEP #$20
        0xA9, 0x01,                   // LDA #$01
        0x8D, 0x0C, 0x42,             // STA $420C (enable HDMA ch0 late)
        0xAD, 0x11, 0x42,             // LDA $4211 (acknowledge TIMEUP)
        0x40,                         // RTI
    };
    std::memcpy(rom.data() + 0x2000, handler, sizeof handler);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    SnesPpu& ppu = machine.ppu();
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[py * 2] = 0xFF;
        ppu.vram()[py * 2 + 1] = 0x00;
    }
    ppu.writeReg(0x00, 0x0F);
    ppu.writeReg(0x05, 0x00);
    ppu.writeReg(0x07, 0x04);
    ppu.writeReg(0x0B, 0x00);
    ppu.cgram()[0] = 0x001F; // backdrop red
    ppu.cgram()[1] = 0x7C00; // BG1 blue
    machine.runFrame(0);
    const SnesFramebuffer& fb = machine.framebuffer();
    EXPECT_EQ(fb.pixels[10 * SnesFramebuffer::kWidth], 0xFFFF0000u);
    EXPECT_EQ(fb.pixels[11 * SnesFramebuffer::kWidth], 0xFFFF0000u);
    EXPECT_EQ(fb.pixels[12 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    EXPECT_EQ(fb.pixels[139 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    EXPECT_EQ(fb.pixels[140 * SnesFramebuffer::kWidth], 0xFFFF0000u);
    EXPECT_EQ(machine.jitStats().compileFailures, 0ull);
}

TEST(snes_machine_auto_joypad_registers_match_snes9x_layout) {
    // Snes9x 1.63 libretro reference (synthetic 65C816 ROM reading $4218 and
    // $4219 as bytes): $4218 low byte carries A/X/L/R in bits 7..4 with
    // bits 3..0 zero; $4219 high byte carries B/Y/Select/Start/Up/Down/Left/
    // Right in bits 7..0; idle reads 0x0000. This is the little-endian word
    // formed by the kSnesPad* mask (Start=0x1000, B=0x8000, A=0x0080).
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xC2, 0x30,                   // REP #$30
        0xA9, 0x01, 0x00,             // LDA #$0001 (auto joypad)
        0x8D, 0x00, 0x42,             // STA $4200
        0xE2, 0x20,                   // SEP #$20 (8-bit reads)
        0xAD, 0x18, 0x42,             // loop: LDA $4218
        0x8D, 0x00, 0x03,             // STA $0300
        0xAD, 0x19, 0x42,             // LDA $4219
        0x8D, 0x01, 0x03,             // STA $0301
        0x80, 0xF2,                   // BRA loop
    };
    std::memcpy(rom.data(), code, sizeof code);
    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    machine.runFrame(0);
    machine.runFrame(kSnesPadStart);
    EXPECT_EQ(machine.bus().wram()[0x300], static_cast<u8>(0x00));
    EXPECT_EQ(machine.bus().wram()[0x301], static_cast<u8>(0x10));
    machine.runFrame(static_cast<u16>(kSnesPadB | kSnesPadA | kSnesPadL | kSnesPadR | kSnesPadUp));
    EXPECT_EQ(machine.bus().wram()[0x300], static_cast<u8>(0xB0)); // A|L|R
    EXPECT_EQ(machine.bus().wram()[0x301], static_cast<u8>(0x88)); // B|Up
    machine.runFrame(0);
    EXPECT_EQ(machine.bus().wram()[0x300], static_cast<u8>(0x00));
    EXPECT_EQ(machine.bus().wram()[0x301], static_cast<u8>(0x00));
}

TEST(snes_ppu_scene_metadata_layers_depth_and_motion) {
    SnesPpu ppu;
    setupSolidBg1(ppu);
    ppu.writeReg(0x2C, 0x01); // TM: BG1 main screen
    SnesFramebuffer fb;
    ppu.render(fb);

    const ScenePixel &bg1 = fb.scene.at(4, 4);
    EXPECT_EQ(bg1.layer, static_cast<u8>(SceneLayer::Layer0));
    EXPECT_EQ(bg1.layers, static_cast<u8>(sceneLayerBit(SceneLayer::Layer0)));
    EXPECT_TRUE(bg1.depth < 255);
    EXPECT_TRUE((bg1.flags & SceneFlags::Opaque) != 0);
    EXPECT_EQ(bg1.motionX, static_cast<s16>(0));

    // Scroll BG1 right by 5 source pixels: the content moves left by 5.
    ppu.writeReg(0x0D, 0x05);
    ppu.writeReg(0x0D, 0x00);
    ppu.render(fb);
    const ScenePixel &moved = fb.scene.at(4, 4);
    EXPECT_EQ(moved.layer, static_cast<u8>(SceneLayer::Layer0));
    EXPECT_EQ(moved.motionX, static_cast<s16>(-5));

    // Disabling the layer leaves the backdrop in the metadata.
    ppu.writeReg(0x2C, 0x00);
    ppu.render(fb);
    const ScenePixel &backdrop = fb.scene.at(4, 4);
    EXPECT_EQ(backdrop.layer, static_cast<u8>(SceneLayer::Backdrop));
    EXPECT_EQ(backdrop.layers, static_cast<u8>(sceneLayerBit(SceneLayer::Backdrop)));
    EXPECT_EQ(backdrop.depth, static_cast<u8>(255));
    EXPECT_EQ(backdrop.flags, static_cast<u8>(0));
}

TEST(snes_machine_serial_joypad_after_auto_joypad_matches_snes9x) {
    // Snes9x 1.63/hardware auto-joypad leaves both serial shift registers at
    // bit 16, so a manual $4016/$4017 read returns bit0=1 until software
    // strobes $4016 high->low. Super Mario All-Stars reads $4016/$4017 once
    // at game start (with auto-joypad enabled) to decide which JOY half each
    // player uses. If those reads return 0 instead, player 1 is mapped to
    // JOY2: the compilation menu still works but every game gets no input.
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    rom[0x7FEA] = 0x00; // native NMI vector -> $00:A000
    rom[0x7FEB] = 0xA0;
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xE2, 0x30,                   // SEP #$30 (8-bit A/X)
        0xA9, 0x81,                   // LDA #$81 (NMI + auto joypad)
        0x8D, 0x00, 0x42,             // STA $4200
        0x80, 0xFE,                   // BRA $
    };
    std::memcpy(rom.data(), code, sizeof code);
    const u8 handler[] = {
        0xE2, 0x30,                   // SEP #$30
        0xAD, 0x16, 0x40,             // LDA $4016
        0x8D, 0x00, 0x03,             // STA $0300
        0xAD, 0x17, 0x40,             // LDA $4017
        0x8D, 0x01, 0x03,             // STA $0301
        0xA9, 0x01,                   // LDA #$01
        0x8D, 0x16, 0x40,             // STA $4016 (latch high)
        0xA9, 0x00,                   // LDA #$00
        0x8D, 0x16, 0x40,             // STA $4016 (latch low)
        0xAD, 0x16, 0x40,             // LDA $4016 (first manual bit = B)
        0x8D, 0x02, 0x03,             // STA $0302
        0x40,                         // RTI
    };
    std::memcpy(rom.data() + 0x2000, handler, sizeof handler);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    machine.runFrame(0);
    machine.runFrame(kSnesPadRight);
    EXPECT_EQ(machine.bus().wram()[0x300], static_cast<u8>(0x01));
    EXPECT_EQ(machine.bus().wram()[0x301], static_cast<u8>(0x1D)); // 0x1C | 1
    EXPECT_EQ(machine.bus().wram()[0x302], static_cast<u8>(0x00)); // Right, not B
    machine.runFrame(kSnesPadB);
    EXPECT_EQ(machine.bus().wram()[0x300], static_cast<u8>(0x01));
    EXPECT_EQ(machine.bus().wram()[0x301], static_cast<u8>(0x1D));
    EXPECT_EQ(machine.bus().wram()[0x302], static_cast<u8>(0x01)); // B pressed
    EXPECT_EQ(machine.jitStats().compileFailures, 0ull);
}

TEST(snes_machine_hdma_setup_within_visible_frame_replays_after_late_disable) {
    // Games such as Mortal Kombat II enable HDMA during VBlank for the next
    // frame and disable $420C after the visible period (or during it). HDMA
    // setup must therefore be captured with the frame state, not sampled from
    // the live $420C/$43xx registers after the visible CPU slice; otherwise a
    // late disable drops all HDMA writes for the frame. Here the CPU enables
    // HDMA in the first scanline, waits ~11 scanlines, then disables it.
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 table[] = {0x80, 0x01, 0x01, 0x00, 0x00};
    std::memcpy(rom.data() + 0x1000, table, sizeof table);
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xE2, 0x30,                   // SEP #$30
        0xA9, 0x00, 0x8D, 0x00, 0x43, // DMAP0 = direct 1-byte
        0xA9, 0x2C, 0x8D, 0x01, 0x43, // BBAD0 = TM ($212C)
        0xA9, 0x00, 0x8D, 0x02, 0x43, // A1TL = $00
        0xA9, 0x90, 0x8D, 0x03, 0x43, // A1TH = $90
        0xA9, 0x00, 0x8D, 0x04, 0x43, // A1B = $00
        0xA9, 0x01, 0x8D, 0x0C, 0x42, // HDMAEN = ch0 (during scanline 0)
        0xA2, 0x00,                   // LDX #$00 (8-bit X => 256 iterations, ~6 scanlines)
        0xCA,                         // DEX
        0xD0, 0xFD,                   // BNE DEX
        0x9C, 0x0C, 0x42,             // STZ $420C (disable HDMA late)
        0x80, 0xFE,                   // BRA $ (idle)
    };
    std::memcpy(rom.data(), code, sizeof code);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    SnesPpu& ppu = machine.ppu();
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[py * 2] = 0xFF;
        ppu.vram()[py * 2 + 1] = 0x00;
    }
    ppu.writeReg(0x00, 0x0F);
    ppu.writeReg(0x05, 0x00);
    ppu.writeReg(0x07, 0x04);
    ppu.writeReg(0x0B, 0x00);
    ppu.cgram()[0] = 0x001F;
    ppu.cgram()[1] = 0x7C00;
    machine.runFrame(0);
    const SnesFramebuffer& fb = machine.framebuffer();
    // The row-0 HDMA write sets TM=1 and it stays latched after $420C is
    // disabled; dropping the whole frame's HDMA would leave TM=0 (red).
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    EXPECT_EQ(fb.pixels[200 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    EXPECT_EQ(machine.hdmaEn(), static_cast<u8>(0x00));
}

TEST(snes_machine_hdma_enabled_mid_visible_after_frame_start_drives_lines) {
    // Super Street Fighter II configures its HDMA channels during VBlank but
    // writes $420C=06 only after the top black border (around scanline 22),
    // then disables HDMA again above the bottom border. The frame-start $420C
    // snapshot is therefore zero even though the visible play area relies on
    // per-scanline HDMA (BG1/BG2 vertical bob and parallax). A channel enabled
    // after the frame-start snapshot must be initialized from the $43xx setup
    // present at its enable point instead of staying inactive for the frame.
    // Here the CPU preloads channel 0 A2A/NTRL for TM ($212C) then delays
    // several scanlines before enabling it.
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 table[] = {0x80, 0x01, 0x00};
    std::memcpy(rom.data() + 0x1000, table, sizeof table);
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xE2, 0x30,                   // SEP #$30
        0xA9, 0x00, 0x8D, 0x00, 0x43, // DMAP0 = direct 1-byte
        0xA9, 0x2C, 0x8D, 0x01, 0x43, // BBAD0 = TM ($212C)
        0xA9, 0x00, 0x8D, 0x02, 0x43, // A1TL = $00
        0xA9, 0x90, 0x8D, 0x03, 0x43, // A1TH = $90
        0xA9, 0x00, 0x8D, 0x04, 0x43, // A1B = $00
        0xA9, 0x00, 0x8D, 0x08, 0x43, // A2A0L = $00 (preloaded table)
        0xA9, 0x90, 0x8D, 0x09, 0x43, // A2A0H = $90
        0xA9, 0x01, 0x8D, 0x0A, 0x43, // NTRL0 = 1 line (pause flag)
        0xA2, 0x00,                   // LDX #$00 (8-bit X => 256 iterations)
        0xCA,                         // DEX
        0xD0, 0xFD,                   // BNE DEX
        0xA9, 0x01, 0x8D, 0x0C, 0x42, // HDMAEN = ch0 (after several scanlines)
        0x80, 0xFE,                   // BRA $ (idle)
    };
    std::memcpy(rom.data(), code, sizeof code);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    SnesPpu& ppu = machine.ppu();
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[py * 2] = 0xFF;
        ppu.vram()[py * 2 + 1] = 0x00;
    }
    ppu.writeReg(0x00, 0x0F);
    ppu.writeReg(0x05, 0x00);
    ppu.writeReg(0x07, 0x04);
    ppu.writeReg(0x0B, 0x00);
    ppu.cgram()[0] = 0x001F; // red backdrop
    ppu.cgram()[1] = 0x7C00; // blue BG1
    machine.runFrame(0);
    const SnesFramebuffer& fb = machine.framebuffer();
    // Before the delayed enable the main screen is backdrop-only (red); the
    // HDMA transfer turned on after scanline 0 must switch TM to BG1 (blue)
    // and latch for the remaining lines of the frame.
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth], 0xFFFF0000u);
    EXPECT_EQ(fb.pixels[3 * SnesFramebuffer::kWidth], 0xFFFF0000u);
    EXPECT_EQ(fb.pixels[30 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    // The 128-line non-repeat table ends later in the frame, but the last HDMA
    // write to TM remains latched (blue) for the rest of the scanlines.
    EXPECT_EQ(fb.pixels[200 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    EXPECT_EQ(machine.hdmaEn(), static_cast<u8>(0x01));
}

TEST(snes_machine_vertical_irq_delivers_once_per_frame) {
    // V-IRQ mode 2 (V=VTIME, H=0): $4200 bits 5-4 = 2, VTIME=10. The native
    // IRQ handler increments $0300 and acknowledges via $4211. Midway titles
    // (MKII/MK3/UMK3) keep NMI disabled and sync their frame loop this way;
    // without the H/V timer they froze after boot.
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xC2, 0x30,                   // REP #$30
        0xE2, 0x20,                   // SEP #$20 (8-bit A so STZ is one byte)
        0xA9, 0x0A,                   // LDA #$0A
        0x8D, 0x09, 0x42,             // STA $4209 (VTIMEL)
        0x9C, 0x0A, 0x42,             // STZ $420A (VTIMEH)
        0x9C, 0x07, 0x42,             // STZ $4207 (HTIMEL)
        0x9C, 0x08, 0x42,             // STZ $4208 (HTIMEH)
        0xA9, 0x21,                   // LDA #$21 (V-IRQ mode 2 + joypad)
        0x8D, 0x00, 0x42,             // STA $4200
        0xC2, 0x20,                   // REP #$20 (handler uses 16-bit A)
        0x58,                         // CLI
        0x80, 0xFE,                   // BRA $ (idle)
    };
    std::memcpy(rom.data(), code, sizeof code);
    // Native IRQ vector at $00FFEE -> $00A000 (file offset $2000 for LoROM).
    rom[0x7FEE] = 0x00;
    rom[0x7FEF] = 0xA0;
    const u8 handler[] = {
        0x48,                         // PHA
        0xEE, 0x00, 0x03,             // INC $0300
        0xAD, 0x11, 0x42,             // LDA $4211 (ack)
        0x68,                         // PLA
        0x40,                         // RTI
    };
    std::memcpy(rom.data() + 0x2000, handler, sizeof handler);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    machine.runFrame(0);
    EXPECT_EQ(machine.bus().wram()[0x300], static_cast<u8>(1));
    EXPECT_EQ(machine.bus().wram()[0x301], static_cast<u8>(0));
    machine.runFrame(0);
    EXPECT_EQ(machine.bus().wram()[0x300], static_cast<u8>(2));
    EXPECT_EQ(machine.jitStats().compileFailures, 0);
}

TEST(snes_machine_last_hblank_oam_update_waits_for_next_frame) {
    // Midway titles run the next frame's OAM DMA during the last visible
    // HBlank (after V=224 active pixels) before VBlank uploads the matching
    // VRAM/CGRAM. A V-IRQ at V=224 writes OAMDATA in that HBlank: the current
    // frame must still render the old OAM, and the write must persist into
    // the next frame (UMK3's menu icon, mode selector and select preview).
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xC2, 0x30,                   // REP #$30
        0xE2, 0x20,                   // SEP #$20 (8-bit A)
        0xA9, 0xE0,                   // LDA #$E0 (VTIME=224)
        0x8D, 0x09, 0x42,             // STA $4209
        0x9C, 0x0A, 0x42,             // STZ $420A
        0x9C, 0x07, 0x42,             // STZ $4207
        0x9C, 0x08, 0x42,             // STZ $4208
        0xA9, 0x21,                   // LDA #$21 (V-IRQ mode 2 + joypad)
        0x8D, 0x00, 0x42,             // STA $4200
        0xC2, 0x20,                   // REP #$20
        0x58,                         // CLI
        0x80, 0xFE,                   // BRA $
    };
    std::memcpy(rom.data(), code, sizeof code);
    rom[0x7FEE] = 0x00;
    rom[0x7FEF] = 0xA0;
    const u8 handler[] = {
        0xE2, 0x20,                   // SEP #$20 (8-bit A)
        0xA9, 0x00,                   // LDA #$00
        0x8D, 0x02, 0x21,             // STA $2102 (OAMADDL = 0)
        0x8D, 0x03, 0x21,             // STA $2103 (OAMADDH = 0)
        0xA9, 0x1E,                   // LDA #$1E (new X = 30)
        0x8D, 0x04, 0x21,             // STA $2104
        0xA9, 0x00,                   // LDA #$00 (Y = 0)
        0x8D, 0x04, 0x21,             // STA $2104
        0x8D, 0x04, 0x21,             // STA $2104 (tile 0)
        0x8D, 0x04, 0x21,             // STA $2104 (attr 0)
        0xAD, 0x11, 0x42,             // LDA $4211 (ack)
        0x40,                         // RTI
    };
    std::memcpy(rom.data() + 0x2000, handler, sizeof handler);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    SnesPpu& ppu = machine.ppu();
    for (int py = 0; py < 8; ++py) ppu.vram()[py * 2] = 0xFF; // tile 0 colour 1
    ppu.writeReg(0x00, 0x0F); // display on, brightness 15
    ppu.writeReg(0x01, 0x00); // OBSEL: 8x8 OBJ, base 0
    ppu.writeReg(0x05, 0x00); // mode 0
    ppu.writeReg(0x2C, 0x10); // TM: OBJ
    ppu.cgram()[0] = 0x0000;  // black backdrop
    ppu.cgram()[128 + 1] = 0x001F; // OBJ palette 0 colour 1: red
    for (int i = 0; i < 128; ++i) ppu.oam()[i * 4 + 1] = 0xE8; // hide sprites
    ppu.oam()[0] = 10; // X=10
    ppu.oam()[1] = 0;  // VPos 0 -> screen Y 1
    ppu.oam()[2] = 0;  // tile 0
    ppu.oam()[3] = 0;  // palette 0, priority 0
    ppu.oam()[512] = 0;

    machine.runFrame(0);
    const SnesFramebuffer& fb = machine.framebuffer();
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 10], 0xFFFF0000u);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 30], 0xFF000000u);
    EXPECT_EQ(ppu.oam()[0], static_cast<u8>(30)); // persisted for next frame

    machine.runFrame(0);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 10], 0xFF000000u);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 30], 0xFFFF0000u);
    EXPECT_EQ(machine.jitStats().compileFailures, 0);
}

TEST(snes_machine_cpu_register_write_replays_on_scanline) {
    // Mid-frame CPU writes must land on their visible scanline: the V-IRQ at
    // line 112 disables BG1 (TM=0), so rows above stay blue and lower rows
    // show the red backdrop (the MKII raster split/blank pattern).
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 code[] = {
        0x78, 0x18, 0xFB,
        0xC2, 0x30,
        0xE2, 0x20,                   // SEP #$20
        0xA9, 0x70,                   // LDA #$70 (VTIME=112)
        0x8D, 0x09, 0x42,
        0x9C, 0x0A, 0x42,
        0x9C, 0x07, 0x42,
        0x9C, 0x08, 0x42,
        0xA9, 0x21,
        0x8D, 0x00, 0x42,
        0xC2, 0x20,
        0x58,
        0x80, 0xFE,
    };
    std::memcpy(rom.data(), code, sizeof code);
    rom[0x7FEE] = 0x00;
    rom[0x7FEF] = 0xA0;
    const u8 handler[] = {
        0xE2, 0x20,                   // SEP #$20
        0xA9, 0x00,                   // LDA #$00
        0x8D, 0x2C, 0x21,             // STA $212C (TM = 0)
        0xAD, 0x11, 0x42,             // LDA $4211
        0x40,                         // RTI
    };
    std::memcpy(rom.data() + 0x2000, handler, sizeof handler);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    SnesPpu& ppu = machine.ppu();
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[py * 2] = 0xFF;
        ppu.vram()[py * 2 + 1] = 0x00;
    }
    ppu.writeReg(0x00, 0x0F); // display on
    ppu.writeReg(0x05, 0x00); // mode 0
    ppu.writeReg(0x07, 0x04); // BG1 tilemap base $0800
    ppu.writeReg(0x0B, 0x00);
    ppu.cgram()[0] = 0x001F; // red backdrop
    ppu.cgram()[1] = 0x7C00; // blue BG1 colour 1
    ppu.writeReg(0x2C, 0x01); // TM: BG1
    machine.runFrame(0);
    const SnesFramebuffer& fb = machine.framebuffer();
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    EXPECT_EQ(fb.pixels[100 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    // The IRQ fires at the start of V=112; the handler's TM write lands
    // before that line's HBlank (dot 274) and therefore on output row 111
    // (output row y samples PPU line V=y+1). Row 110 must still be the old
    // state; an end-of-line cutoff placed the write one row late on row 112.
    EXPECT_EQ(fb.pixels[110 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    EXPECT_EQ(fb.pixels[111 * SnesFramebuffer::kWidth], 0xFFFF0000u);
    EXPECT_EQ(fb.pixels[120 * SnesFramebuffer::kWidth], 0xFFFF0000u);
    EXPECT_EQ(fb.pixels[223 * SnesFramebuffer::kWidth], 0xFFFF0000u);
    EXPECT_EQ(ppu.tm(), static_cast<u8>(0x00));
}

TEST(snes_ppu_colour_math_submode_half_without_subscreen_pixel) {
    // CGWSEL.1 selects subscreen mode. With half math, hardware halves
    // (Main +/- Sub) only where a subscreen pixel exists; when the subscreen
    // is transparent it falls back to Main +/- FixedColour unhalved
    // (Snes9x MATHS1_2; Mega Man X spec pages were dimmed 50% without this).
    SnesPpu ppu;
    setupSolidBg1(ppu); // main BG1 blue, backdrop red, fixed colour 0
    ppu.writeReg(0x32, 0x40u | 0x1Fu); // fixed green = 31
    ppu.writeReg(0x30, 0x02);           // CGWSEL: subscreen mode
    ppu.writeReg(0x31, 0x41);           // BG1 + half
    ppu.writeReg(0x2C, 0x01);           // TM: BG1
    ppu.writeReg(0x2D, 0x00);           // TS: no subscreen layer
    SnesFramebuffer fb;
    ppu.render(fb);
    EXPECT_EQ(fb.pixels[0], 0xFF00FFFFu); // blue + fixed green, unhalved

    ppu.writeReg(0x2D, 0x01); // BG1 also on subscreen -> real sub pixel
    ppu.render(fb);
    EXPECT_EQ(fb.pixels[0], 0xFF0000FFu); // (blue + blue) / 2

    ppu.writeReg(0x2C, 0x00); // main screen backdrop red
    ppu.writeReg(0x31, 0x60); // backdrop + half
    ppu.render(fb);
    EXPECT_EQ(fb.pixels[0], 0xFF7B007Bu); // (red + blue) / 2

    ppu.writeReg(0x2D, 0x00); // subscreen transparent again
    ppu.render(fb);
    EXPECT_EQ(fb.pixels[0], 0xFFFFFF00u); // red + fixed green, unhalved
}

TEST(snes_ppu_per_line_fixed_colour_coldata_gradient) {
    // HDMA to COLDATA ($2132) changes fixedR/G/B per scanline. The renderer
    // must recompute fixedBgr from each row snapshot; the old code computed it
    // once before the loop, flattening the title red gradient (MK1).
    SnesPpu ppu;
    setupSolidBg1(ppu);
    ppu.cgram()[0] = 0x0000; // black backdrop
    ppu.writeReg(0x2C, 0x00); // TM: none -> backdrop
    ppu.writeReg(0x30, 0x00); // CGWSEL: math always
    ppu.writeReg(0x31, 0x20); // CGADSUB: backdrop add
    ppu.writeReg(0x32, 0x40u); // fixed G = 0
    SnesPpuRegSnapshot base{};
    ppu.saveRegSnapshot(base);
    SnesPpuRegSnapshot lines[SnesFramebuffer::kHeight];
    for (int y = 0; y < SnesFramebuffer::kHeight; ++y) lines[y] = base;
    lines[0].fixedR = 0;
    lines[1].fixedR = 31;
    SnesFramebuffer fb;
    ppu.render(fb, lines);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth], 0xFF000000u);
    EXPECT_EQ(fb.pixels[1 * SnesFramebuffer::kWidth], 0xFFFF0000u);
    EXPECT_EQ(ppu.fixedRed(), static_cast<u8>(0)); // live state restored
}

TEST(snes_machine_hv_counter_latch_reports_vblank_scanline) {
    // Wait for HVBJOY.VBlank then SLHV ($2137) + STAT78 ($213F) + OPVCT
    // ($213D low/high). The game sound queue gates on V-counter VBlank
    // (MK1 stalls before FIGHT! without it). At the visible split V must be
    // 225 (NTSC) and the latched value must not read 0.
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xE2, 0x30,                   // SEP #$30
        0xAD, 0x12, 0x42,             // wait: LDA $4212
        0x10, 0xFB,                   // BPL wait
        0xAD, 0x37, 0x21,             // LDA $2137 (SLHV latch)
        0xAD, 0x3F, 0x21,             // LDA $213F (STAT78 reset latch)
        0xAD, 0x3D, 0x21,             // LDA $213D (OPVCT low)
        0x8D, 0x00, 0x03,             // STA $0300
        0xAD, 0x3D, 0x21,             // LDA $213D (OPVCT high)
        0x8D, 0x01, 0x03,             // STA $0301
        0x80, 0xFE,                   // BRA $ (idle)
    };
    std::memcpy(rom.data(), code, sizeof code);
    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    machine.runFrame(0);
    const u32 v = machine.bus().wram()[0x300] | (machine.bus().wram()[0x301] << 8);
    EXPECT_TRUE(v >= 225u && v < 262u);
}

TEST(snes_machine_hvbjoy_hblank_flag_pulses_after_vblank) {
    // HVBJOY ($4212) bit6 is the HBlank flag. Midway V-IRQ code waits for
    // VBlank then HBlank before forcing blank on the last visible scanlines
    // (MK3/UMK3 arena); without bit6 it never blanks until VBlank (row 223).
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xE2, 0x30,                   // SEP #$30
        0xAD, 0x12, 0x42,             // waitV: LDA $4212
        0x10, 0xFB,                   // BPL waitV
        0xAD, 0x12, 0x42,             // waitH: LDA $4212
        0x29, 0x40,                   // AND #$40 (HBlank)
        0xF0, 0xF9,                   // BEQ waitH
        0xA9, 0x01,                   // LDA #$01
        0x8D, 0x00, 0x03,             // STA $0300
        0x80, 0xFE,                   // BRA $ (idle)
    };
    std::memcpy(rom.data(), code, sizeof code);
    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    machine.runFrame(0);
    EXPECT_EQ(machine.bus().wram()[0x300], static_cast<u8>(0x01));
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

TEST(snes_machine_dma_wrap_preserves_a1b_and_charges_cpu_cycles) {
    // F-Zero title uploads OBJ tiles with a DMA ending exactly at $0C:10000.
    // A1T wraps within the fixed A1B bank; carrying into A1B changed the
    // next upload's source bank from $0C to $0D (garbled title sprites).
    // DMA also halts the CPU for 8 master clocks per byte (4/3 CPU cycles);
    // omitting that stall shifted F-Zero's raster IRQ timing and desynced
    // its camera scrolling after the first race frames.
    std::vector<u8> rom(0x80000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    for (int i = 0; i < 0x100; ++i)
        rom[0x67F00 + i] = static_cast<u8>(i * 7 + 3); // $0C:FF00..$0C:FFFF
    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    // WMADDL/H = $2000 so B-bus $2180 writes land at WRAM $7E:2000.
    machine.write(0x2181, 0x00);
    machine.write(0x2182, 0x20);
    machine.write(0x4300, 0x00); // DMAP0: 1 byte/unit, increment
    machine.write(0x4301, 0x80); // BBAD0 = $2180 (WMDATA)
    machine.write(0x4302, 0x00); // A1T0 = $FF00
    machine.write(0x4303, 0xFF);
    machine.write(0x4304, 0x0C); // A1B0 = $0C
    machine.write(0x4305, 0x00); // DAS0 = $0100 (ends at $10000)
    machine.write(0x4306, 0x01);
    machine.cpu().cycles = 0;
    machine.cpu().totalCycles = 0;
    machine.write(0x420B, 0x01);
    EXPECT_EQ(machine.dmaReg(0, 2), static_cast<u8>(0x00));
    EXPECT_EQ(machine.dmaReg(0, 3), static_cast<u8>(0x00));
    EXPECT_EQ(machine.dmaReg(0, 4), static_cast<u8>(0x0C)); // bank stays fixed
    auto& wram = machine.bus().wram();
    for (int i = 0; i < 0x100; ++i)
        EXPECT_EQ(wram[0x2000 + i], rom[0x67F00 + i]);
    // 256 bytes * 8 master clocks / 6 = 341.33 -> 342 CPU cycles.
    EXPECT_EQ(machine.cpu().cycles, static_cast<u32>(342));
    EXPECT_EQ(machine.cpu().totalCycles, static_cast<u64>(342));
}

TEST(snes_ppu_oam_byte_address_and_vblank_reload) {
    // Donkey Kong Country writes OAMADDL/H once at boot and then issues a
    // 544-byte OAM DMA every VBlank without rewriting the address register.
    // Hardware reloads the internal 10-bit byte address from the OAMADDL/H
    // reload value at the start of VBlank; without the reload every frame
    // after the first wrote into the mirrored high-table alias and left the
    // main 512-byte table stale (stale garbage sprites plus missing DK and
    // bananas).
    SnesPpu ppu;
    ppu.reset();
    ppu.writeReg(0x00, 0x0F); // display on (not forced blank) so VBlank reload applies
    for (int i = 0; i < 544; ++i) {
        ppu.writeReg(0x04, static_cast<u8>((i * 37 + 5) & 0xFF));
    }
    for (int i = 0; i < 544; ++i) {
        EXPECT_EQ(ppu.oam()[i], static_cast<u8>((i * 37 + 5) & 0xFF));
    }
    // Start another VBlank: OAMADDR reloads from OAMADDL/H (still zero), so a
    // second full 544-byte upload must overwrite the main table again.
    ppu.setVBlank(false);
    ppu.setVBlank(true);
    for (int i = 0; i < 544; ++i) {
        ppu.writeReg(0x04, static_cast<u8>((i * 53 + 9) & 0xFF));
    }
    for (int i = 0; i < 544; ++i) {
        EXPECT_EQ(ppu.oam()[i], static_cast<u8>((i * 53 + 9) & 0xFF));
    }
    // A 545th byte stays in the high-table mirror (byte address $220 mirrors
    // $200) instead of touching the main table.
    ppu.writeReg(0x04, 0x5A);
    EXPECT_EQ(ppu.oam()[512], static_cast<u8>(0x5A));
    EXPECT_EQ(ppu.oam()[0], static_cast<u8>(9));
}

TEST(snes_ppu_subtract_half_clamps_negative_channels) {
    // DKC's jungle background enables subtract-half colour math on BG2 with a
    // small fixed colour (4/4/4). Dark green BG2 channels below 4 must clamp
    // to 0; the old code right-shifted the negative channel and packed it into
    // the BGR word, wrapping dark leaves into white/blue pixels.
    SnesPpu ppu;
    setupSolidBg1(ppu);
    ppu.cgram()[1] = 0x0002; // BG1 colour 1: red 5-bit value 2 (< fixed 4)
    ppu.writeReg(0x32, 0x20u | 4u); // fixed red = 4
    ppu.writeReg(0x32, 0x40u | 4u); // fixed green = 4
    ppu.writeReg(0x32, 0x80u | 4u); // fixed blue = 4
    ppu.writeReg(0x30, 0x00);       // math always, fixed colour
    ppu.writeReg(0x31, 0xC1);       // subtract + half, BG1 enabled
    ppu.writeReg(0x2C, 0x01);       // TM: BG1
    SnesFramebuffer fb;
    ppu.render(fb);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 10], 0xFF000000u);

    // A bright channel still subtracts and halves normally: red 30 -> 13.
    ppu.cgram()[1] = 0x001E;
    ppu.render(fb);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 10], 0xFF6B0000u);
}

TEST(snes_ppu_vram_read_prefetch_matches_hardware_sequence) {
    // DKC copies its BG2 tilemap with a dummy 16-bit read of $2139 followed
    // by a 16-bit LDA $2139/STA $7E2000,X loop. Hardware prefetches the word
    // at the current address before incrementing on the high read, so the
    // dummy read leaves the first loop iteration returning word 0 instead of
    // shifting the map copy by one word.
    SnesPpu ppu;
    ppu.reset();
    ppu.writeReg(0x15, 0x80); // VMAIN: increment after high byte, step 1
    ppu.writeReg(0x16, 0x00);
    ppu.writeReg(0x17, 0x01); // VMADD = $0100
    ppu.writeReg(0x18, 0x34); ppu.writeReg(0x19, 0x12);
    ppu.writeReg(0x18, 0x78); ppu.writeReg(0x19, 0x56);
    ppu.writeReg(0x18, 0xBC); ppu.writeReg(0x19, 0x9A);
    ppu.writeReg(0x16, 0x00);
    ppu.writeReg(0x17, 0x01); // reset read pointer to $0100 (prefetch word 0)
    auto readWord = [&ppu]() -> u16 {
        const u8 lo = ppu.readReg(0x39);
        const u8 hi = ppu.readReg(0x3A);
        return static_cast<u16>(lo | (static_cast<u16>(hi) << 8));
    };
    EXPECT_EQ(readWord(), static_cast<u16>(0x1234)); // dummy prime
    EXPECT_EQ(readWord(), static_cast<u16>(0x1234)); // first loop iteration
    EXPECT_EQ(readWord(), static_cast<u16>(0x5678));
    EXPECT_EQ(readWord(), static_cast<u16>(0x9ABC));
}

TEST(snes_ppu_oam_address_reset_reloads_latched_address) {
    // Fullsnes/Anomie OAM address reset: the internal OAM pointer reloads from
    // the last values written to $2102/$2103. A full 544-byte OAM stream ends
    // parked in the high table, so a reset must bring it back to the latched
    // word address (Donkey Kong Country 2 streams 544 bytes per VBlank without
    // rewriting OAMADDL/H and otherwise only refreshes the 32-byte high table).
    SnesPpu ppu;
    ppu.reset();
    ppu.writeReg(0x02, 0x00);
    ppu.writeReg(0x03, 0x00);
    for (int i = 0; i < 544; ++i) {
        ppu.writeReg(0x04, static_cast<u8>(i * 3 + 1));
    }
    EXPECT_EQ(ppu.oam()[0], static_cast<u8>(1));
    EXPECT_EQ(ppu.oam()[511], static_cast<u8>((511 * 3 + 1) & 0xFF));
    EXPECT_EQ(ppu.oam()[512], static_cast<u8>((512 * 3 + 1) & 0xFF));

    ppu.reloadOamAddress();
    ppu.writeReg(0x04, 0xAA);
    ppu.writeReg(0x04, 0xBB);
    ppu.writeReg(0x04, 0xCC);
    ppu.writeReg(0x04, 0xDD);
    EXPECT_EQ(ppu.oam()[0], static_cast<u8>(0xAA));
    EXPECT_EQ(ppu.oam()[1], static_cast<u8>(0xBB));
    EXPECT_EQ(ppu.oam()[2], static_cast<u8>(0xCC));
    EXPECT_EQ(ppu.oam()[3], static_cast<u8>(0xDD));

    // A non-zero latched word address must be restored as well: word 4 is
    // sprite 1's record at OAM[8..11].
    ppu.writeReg(0x02, 0x04);
    ppu.writeReg(0x03, 0x00);
    ppu.reloadOamAddress();
    ppu.writeReg(0x04, 0x11);
    ppu.writeReg(0x04, 0x22);
    ppu.writeReg(0x04, 0x33);
    ppu.writeReg(0x04, 0x44);
    EXPECT_EQ(ppu.oam()[8], static_cast<u8>(0x11));
    EXPECT_EQ(ppu.oam()[9], static_cast<u8>(0x22));
    EXPECT_EQ(ppu.oam()[10], static_cast<u8>(0x33));
    EXPECT_EQ(ppu.oam()[11], static_cast<u8>(0x44));

    // Clearing force-blank ($2100 bit7 1->0) also performs the reload.
    ppu.writeReg(0x02, 0x00);
    ppu.writeReg(0x03, 0x00);
    ppu.writeReg(0x00, 0x80);
    for (int i = 0; i < 544; ++i) {
        ppu.writeReg(0x04, static_cast<u8>(i * 5 + 7));
    }
    ppu.writeReg(0x00, 0x0F);
    ppu.writeReg(0x04, 0x5A);
    ppu.writeReg(0x04, 0xA5);
    EXPECT_EQ(ppu.oam()[0], static_cast<u8>(0x5A));
    EXPECT_EQ(ppu.oam()[1], static_cast<u8>(0xA5));
}

TEST(snes_machine_vblank_oam_address_reset_supports_544_byte_dma_stream) {
    // DKC2-style NMI handler DMAs a 544-byte OAM shadow buffer from WRAM to
    // $2104 every VBlank and sets $2102/$2103 to 0 only once at boot. The
    // start-of-VBlank OAM address reset must return the pointer to word 0 so
    // every frame's full low+high OAM tables are refreshed.
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 code[] = {
        0x78,                         // SEI
        0x18, 0xFB,                   // CLC; XCE (native mode)
        0xC2, 0x30,                   // REP #$30
        0xE2, 0x20,                   // SEP #$20 (8-bit A)
        0xA9, 0x00,                   // LDA #$00
        0x8D, 0x02, 0x21,             // STA $2102 (OAMADDL = 0)
        0x8D, 0x03, 0x21,             // STA $2103 (OAMADDH = 0)
        0xA9, 0x0F,                   // LDA #$0F
        0x8D, 0x00, 0x21,             // STA $2100 (display on, force-blank off)
        0xA9, 0x00,                   // LDA #$00
        0x8D, 0x00, 0x43,             // STA $4300 (DMAP0: A->B, mode 0, inc)
        0xA9, 0x04,                   // LDA #$04
        0x8D, 0x01, 0x43,             // STA $4301 (BBAD0 = $2104 OAMDATA)
        0xC2, 0x20,                   // REP #$20 (16-bit A)
        0xA9, 0x00, 0x02,             // LDA #$0200
        0x8D, 0x02, 0x43,             // STA $4302 (A1T0 = WRAM $0200)
        0xA9, 0x20, 0x02,             // LDA #$0220 (544 bytes)
        0x8D, 0x05, 0x43,             // STA $4305 (DAS0)
        0xE2, 0x20,                   // SEP #$20 (8-bit A)
        0xA9, 0x7E,                   // LDA #$7E
        0x8D, 0x04, 0x43,             // STA $4304 (A1B0 = $7E)
        0xA9, 0x80,                   // LDA #$80 (NMI enable)
        0x8D, 0x00, 0x42,             // STA $4200
        0x80, 0xFE,                   // BRA $
    };
    std::memcpy(rom.data(), code, sizeof code);
    rom[0x7FEA] = 0x00; // native NMI vector -> $00:A000
    rom[0x7FEB] = 0xA0;
    const u8 handler[] = {
        0xE2, 0x20,                   // SEP #$20 (8-bit A)
        0xA9, 0x00,                   // LDA #$00
        0x8D, 0x02, 0x43,             // STA $4302 (A1T0 low = $00)
        0xA9, 0x02,                   // LDA #$02
        0x8D, 0x03, 0x43,             // STA $4303 (A1T0 high = $02)
        0xA9, 0x7E,                   // LDA #$7E
        0x8D, 0x04, 0x43,             // STA $4304 (A1B0)
        0xA9, 0x20,                   // LDA #$20
        0x8D, 0x05, 0x43,             // STA $4305 (DAS0 low = $20)
        0xA9, 0x02,                   // LDA #$02
        0x8D, 0x06, 0x43,             // STA $4306 (DAS0 high = $02 -> 544 bytes)
        0xA9, 0x01,                   // LDA #$01
        0x8D, 0x0B, 0x42,             // STA $420B (start DMA channel 0)
        0x40,                         // RTI
    };
    std::memcpy(rom.data() + 0x2000, handler, sizeof handler);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    auto& wram = machine.bus().wram();
    for (int i = 0; i < 544; ++i) {
        wram[0x200 + i] = static_cast<u8>(i * 7 + 3);
    }
    machine.runFrame(0);
    for (int i = 0; i < 544; ++i) {
        EXPECT_EQ(machine.ppu().oam()[static_cast<size_t>(i)], static_cast<u8>(i * 7 + 3));
    }

    // Next frame: the game only updates the WRAM shadow buffer. Without the
    // VBlank OAM address reload this second stream lands in the high table and
    // the low 512 bytes stay stale.
    for (int i = 0; i < 544; ++i) {
        wram[0x200 + i] = static_cast<u8>(i * 11 + 0x5A);
    }
    machine.runFrame(0);
    for (int i = 0; i < 544; ++i) {
        EXPECT_EQ(machine.ppu().oam()[static_cast<size_t>(i)], static_cast<u8>(i * 11 + 0x5A));
    }
    EXPECT_EQ(machine.jitStats().compileFailures, 0);
}

TEST(snes_ppu_sprite_y_wraps_across_top_edge) {
    // OAM VPos is 8-bit and wraps across the top: VPos 255 places the sprite's
    // top at the hidden line 0 so rows 1..7 appear in output rows 0..6, and
    // VPos 251 starts at line 252 (-4) so only rows 1..3 appear. DKC2's
    // top-row banana sprites use Y=251..255.
    SnesPpu ppu;
    ppu.reset();
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[py * 2] = 0xFF;
        ppu.vram()[py * 2 + 1] = 0x00;
    }
    ppu.writeReg(0x00, 0x0F); // display on, brightness 15
    ppu.writeReg(0x05, 0x00); // BG mode 0
    ppu.writeReg(0x01, 0x00); // OBSEL: 8x8 OBJ, base 0
    ppu.writeReg(0x2C, 0x10); // TM: OBJ
    ppu.cgram()[0] = 0x0000;
    ppu.cgram()[128 + 1] = 0x001F; // OBJ palette 0 colour 1: red
    for (int i = 0; i < 128; ++i) {
        ppu.oam()[i * 4 + 1] = 0xE8; // off-screen bottom
    }
    ppu.oam()[512] = 0x00;
    ppu.oam()[0] = 10;
    ppu.oam()[1] = 255;
    ppu.oam()[2] = 0;
    ppu.oam()[3] = 0;

    SnesFramebuffer fb;
    ppu.render(fb);
    for (int y = 0; y < 7; ++y) {
        EXPECT_EQ(fb.pixels[static_cast<size_t>(y * SnesFramebuffer::kWidth + 10)], 0xFFFF0000u);
    }
    EXPECT_EQ(fb.pixels[static_cast<size_t>(7 * SnesFramebuffer::kWidth + 10)], 0xFF000000u);

    ppu.oam()[1] = 251;
    ppu.render(fb);
    for (int y = 0; y < 3; ++y) {
        EXPECT_EQ(fb.pixels[static_cast<size_t>(y * SnesFramebuffer::kWidth + 10)], 0xFFFF0000u);
    }
    for (int y = 3; y < 8; ++y) {
        EXPECT_EQ(fb.pixels[static_cast<size_t>(y * SnesFramebuffer::kWidth + 10)], 0xFF000000u);
    }
}


TEST(snes_ppu_tracks_active_display_rows_for_forced_blank_bands) {
    // Street Fighter titles force blank on the top/bottom overscan rows. The
    // renderer still produces a 256x224 framebuffer, but records the active
    // display band (display on and brightness > 0) so the host can crop the
    // black bars without touching unrelated full-height screens.
    SnesPpu ppu;
    setupSolidBg1(ppu);
    ppu.writeReg(0x2C, 0x01); // TM: BG1
    SnesPpuRegSnapshot base{};
    ppu.saveRegSnapshot(base);
    SnesPpuRegSnapshot lines[SnesFramebuffer::kHeight];
    for (int y = 0; y < SnesFramebuffer::kHeight; ++y) {
        lines[y] = base;
        lines[y].inidisp = (y >= 24 && y <= 214) ? 0x0F : 0x80;
    }
    SnesFramebuffer fb;
    ppu.render(fb, lines);
    EXPECT_EQ(fb.activeTop, 24);
    EXPECT_EQ(fb.activeBottom, 215);
    EXPECT_EQ(fb.activeHeight(), 191);
    EXPECT_EQ(fb.pixels[23 * SnesFramebuffer::kWidth], 0xFF000000u);
    EXPECT_EQ(fb.pixels[24 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    EXPECT_EQ(fb.pixels[214 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    EXPECT_EQ(fb.pixels[215 * SnesFramebuffer::kWidth], 0xFF000000u);

    // Brightness 0 (INIDISP bit 7 clear) is also blanked by the renderer and
    // counts as a display-off row; it crops away the same way as forced blank.
    for (int y = 0; y < SnesFramebuffer::kHeight; ++y) {
        lines[y].inidisp = (y >= 10 && y <= 209) ? 0x0F : 0x00;
    }
    ppu.render(fb, lines);
    EXPECT_EQ(fb.activeTop, 10);
    EXPECT_EQ(fb.activeBottom, 210);

    // A full-height display-enabled picture keeps all 224 rows.
    for (int y = 0; y < SnesFramebuffer::kHeight; ++y) {
        lines[y].inidisp = 0x0F;
    }
    ppu.render(fb, lines);
    EXPECT_EQ(fb.activeTop, 0);
    EXPECT_EQ(fb.activeBottom, SnesFramebuffer::kHeight);

    // A completely blank frame falls back to the full extent rather than an
    // empty/zero-height source rectangle.
    for (int y = 0; y < SnesFramebuffer::kHeight; ++y) {
        lines[y].inidisp = 0x80;
    }
    ppu.render(fb, lines);
    EXPECT_EQ(fb.activeTop, 0);
    EXPECT_EQ(fb.activeBottom, SnesFramebuffer::kHeight);
    EXPECT_EQ(fb.activeHeight(), SnesFramebuffer::kHeight);
    EXPECT_EQ(fb.pixels[0], 0xFF000000u);
}

TEST(snes_machine_cpu_ppu_write_replay_respects_hblank_boundary) {
    // Output row y samples PPU line V=y+1. A CPU write during the active
    // portion of line V=112 affects output row 111; a write at HBlank of that
    // same line takes effect on line V=113, i.e. output row 112. The SFA2
    // letterbox (INIDISP on/off bars) relies on this one-line distinction.
    auto buildRom = [](u8 htimeLow, u8 htimeHigh, u8 modeBits) {
        std::vector<u8> rom(0x8000, 0);
        rom[0x7FFC] = 0x00;
        rom[0x7FFD] = 0x80;
        rom[0x7FEE] = 0x00; // native IRQ vector -> $A000
        rom[0x7FEF] = 0xA0;
        const u8 code[] = {
            0x78, 0x18, 0xFB,             // SEI; CLC; XCE
            0xC2, 0x30,                   // REP #$30
            0xE2, 0x20,                   // SEP #$20
            0xA9, 0x70, 0x8D, 0x09, 0x42, // VTIME low = 112
            0x9C, 0x0A, 0x42,             // VTIME high = 0
            0xA9, htimeLow, 0x8D, 0x07, 0x42,
            0xA9, htimeHigh, 0x8D, 0x08, 0x42,
            0xA9, modeBits, 0x8D, 0x00, 0x42,
            0xC2, 0x20,                   // REP #$20
            0x58,                         // CLI
            0x80, 0xFE,                   // BRA $ (idle)
        };
        std::memcpy(rom.data(), code, sizeof code);
        const u8 handler[] = {
            0xE2, 0x20,                   // SEP #$20
            0xA9, 0x00,                   // LDA #$00
            0x8D, 0x2C, 0x21,             // STA $212C (TM = 0)
            0xAD, 0x11, 0x42,             // LDA $4211
            0x40,                         // RTI
        };
        std::memcpy(rom.data() + 0x2000, handler, sizeof handler);
        return rom;
    };
    auto runCase = [&](const std::vector<u8>& rom) {
        SnesMachine machine;
        EXPECT_TRUE(machine.loadRomData(rom, false, 0));
        SnesPpu& ppu = machine.ppu();
        for (int py = 0; py < 8; ++py) {
            ppu.vram()[py * 2] = 0xFF;
            ppu.vram()[py * 2 + 1] = 0x00;
        }
        ppu.writeReg(0x00, 0x0F);
        ppu.writeReg(0x05, 0x00);
        ppu.writeReg(0x07, 0x04);
        ppu.writeReg(0x0B, 0x00);
        ppu.cgram()[0] = 0x001F; // backdrop red
        ppu.cgram()[1] = 0x7C00; // BG1 blue
        ppu.writeReg(0x2C, 0x01);
        machine.runFrame(0);
        return machine.framebuffer().pixels;
    };

    // V-IRQ mode 2 (V=112, H=0): write lands in active display -> row 111.
    const std::vector<u32> active = runCase(buildRom(0x00, 0x00, 0x21));
    EXPECT_EQ(active[110 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    EXPECT_EQ(active[111 * SnesFramebuffer::kWidth], 0xFFFF0000u);
    EXPECT_EQ(active[112 * SnesFramebuffer::kWidth], 0xFFFF0000u);

    // H+V IRQ mode 3 (V=112, H=280 = HBlank): same handler lands in HBlank
    // -> write applies to the next line, output row 112.
    const std::vector<u32> hblank = runCase(buildRom(0x18, 0x01, 0x31));
    EXPECT_EQ(hblank[111 * SnesFramebuffer::kWidth], 0xFF0000FFu);
    EXPECT_EQ(hblank[112 * SnesFramebuffer::kWidth], 0xFFFF0000u);
    EXPECT_EQ(hblank[113 * SnesFramebuffer::kWidth], 0xFFFF0000u);
}

TEST(snes_machine_vblank_nmi_delay_lets_rdnmi_poll_win_over_ack) {
    // Street Fighter Alpha 2's WaitVBlank first clears a stale RDNMI bit and
    // then polls $4210 bit7 for the next VBlank while its NMI handler also
    // reads $4210 to acknowledge. If NMI is taken before the CPU gets to run
    // its in-flight poll after the flag rises, the handler clears bit7 first
    // and the main thread spins forever. Hardware asserts NMI a few master
    // clocks after the flag becomes visible, letting the poll observe bit7.
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    rom[0x7FEA] = 0x00; // native NMI vector -> $A000
    rom[0x7FEB] = 0xA0;
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xE2, 0x30,                   // SEP #$30
        0xA9, 0x80, 0x8D, 0x00, 0x42, // NMITIMEN = $80 (NMI enable)
        0xAD, 0x10, 0x42,             // poll1: LDA $4210 (clear stale bit7)
        0x29, 0x80,                   // AND #$80
        0xD0, 0xF9,                   // BNE poll1
        0xAD, 0x10, 0x42,             // poll2: LDA $4210
        0x29, 0x80,                   // AND #$80
        0xF0, 0xF9,                   // BEQ poll2 (wait for bit7 set)
        0xA9, 0x01,                   // LDA #$01
        0x8D, 0x00, 0x03,             // STA $0300 (mark success)
        0x80, 0xFE,                   // BRA $ (idle)
    };
    std::memcpy(rom.data(), code, sizeof code);
    const u8 handler[] = {
        0x48,                         // PHA
        0xAD, 0x10, 0x42,             // LDA $4210 (ack clears bit7)
        0x68,                         // PLA
        0x40,                         // RTI
    };
    std::memcpy(rom.data() + 0x2000, handler, sizeof handler);
    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    machine.runFrame(0);
    machine.runFrame(1);
    EXPECT_EQ(machine.bus().wram()[0x0300], static_cast<u8>(0x01));
}


TEST(snes_machine_hdma_enabled_mid_frame_by_irq_activates_channel) {
    // Street Fighter II Turbo's raster IRQ handler sets up DMA channels and
    // writes $420C after line 21 to scroll the stage background, then disables
    // HDMA again at the bottom letterbox split. HDMAEN is therefore zero at
    // frame start; channels must resume their preloaded A2A/NTRL setup when
    // $420C turns them on during the visible frame, not only from the
    // frame-start value.
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 table[] = {0x80, 0x01, 0x00}; // non-repeat 128 lines, TM=1 once
    std::memcpy(rom.data() + 0x1000, table, sizeof table);
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xC2, 0x30,                   // REP #$30
        0xE2, 0x20,                   // SEP #$20 (8-bit A)
        0xA9, 0x00, 0x8D, 0x00, 0x43, // DMAP0 = direct 1-byte
        0xA9, 0x2C, 0x8D, 0x01, 0x43, // BBAD0 = TM ($212C)
        0xA9, 0x00, 0x8D, 0x02, 0x43, // A1TL = $00
        0xA9, 0x90, 0x8D, 0x03, 0x43, // A1TH = $90
        0xA9, 0x00, 0x8D, 0x04, 0x43, // A1B = $00
        0xA9, 0x00, 0x8D, 0x08, 0x43, // A2A0L = $00 (preloaded table)
        0xA9, 0x90, 0x8D, 0x09, 0x43, // A2A0H = $90
        0xA9, 0x01, 0x8D, 0x0A, 0x43, // NTRL0 = 1 line (pause flag)
        0xA9, 0x70, 0x8D, 0x09, 0x42, // VTIME = 112
        0x9C, 0x0A, 0x42,             // VTIMEH = 0
        0x9C, 0x07, 0x42,             // HTIME = 0
        0x9C, 0x08, 0x42,             // HTIMEH = 0
        0xA9, 0x21, 0x8D, 0x00, 0x42, // NMITIMEN = V-IRQ enabled
        0x58,                         // CLI
        0x80, 0xFE,                   // BRA $
    };
    std::memcpy(rom.data(), code, sizeof code);
    rom[0x7FEE] = 0x00;
    rom[0x7FEF] = 0xA0;
    const u8 handler[] = {
        0xE2, 0x20,                   // SEP #$20
        0xA9, 0x01,                   // LDA #$01 (enable HDMA ch0)
        0x8D, 0x0C, 0x42,             // STA $420C
        0xAD, 0x11, 0x42,             // LDA $4211 (acknowledge TIMEUP)
        0x40,                         // RTI
    };
    std::memcpy(rom.data() + 0x2000, handler, sizeof handler);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    SnesPpu& ppu = machine.ppu();
    for (int py = 0; py < 8; ++py) {
        ppu.vram()[py * 2] = 0xFF;
        ppu.vram()[py * 2 + 1] = 0x00;
    }
    ppu.writeReg(0x00, 0x0F);
    ppu.writeReg(0x05, 0x00);
    ppu.writeReg(0x07, 0x04);
    ppu.writeReg(0x0B, 0x00);
    ppu.cgram()[0] = 0x001F; // red backdrop
    ppu.cgram()[1] = 0x7C00; // blue BG1
    machine.runFrame(0);
    const SnesFramebuffer& fb = machine.framebuffer();
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth], 0xFFFF0000u);   // before enable
    EXPECT_EQ(fb.pixels[100 * SnesFramebuffer::kWidth], 0xFFFF0000u); // before enable
    EXPECT_EQ(fb.pixels[150 * SnesFramebuffer::kWidth], 0xFF0000FFu); // HDMA enabled TM=1
    EXPECT_EQ(fb.pixels[223 * SnesFramebuffer::kWidth], 0xFF0000FFu);
}

TEST(snes_machine_visible_period_oam_cgram_writes_replay_per_scanline) {
    // Street Fighter titles upload OAM/CGRAM in the bottom forced-blank border
    // during the visible period. A scanline renderer must keep the old sprites
    // and palette for earlier rows of that frame, then show the new OAM/CGRAM
    // on the following frame (replaying visible memory-port writes by cycle).
    std::vector<u8> rom(0x8000, 0);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE
        0xC2, 0x30,                   // REP #$30
        0xE2, 0x20,                   // SEP #$20
        0xA9, 0xD8,                   // LDA #$D8 (VTIME=216)
        0x8D, 0x09, 0x42,             // STA $4209
        0x9C, 0x0A, 0x42,             // STZ $420A
        0x9C, 0x07, 0x42,             // STZ $4207
        0x9C, 0x08, 0x42,             // STZ $4208
        0xA9, 0x21,                   // LDA #$21 (V-IRQ mode 2 + joypad)
        0x8D, 0x00, 0x42,             // STA $4200
        0xC2, 0x20,                   // REP #$20
        0x58,                         // CLI
        0x80, 0xFE,                   // BRA $
    };
    std::memcpy(rom.data(), code, sizeof code);
    rom[0x7FEE] = 0x00; // native IRQ vector -> $00:A000
    rom[0x7FEF] = 0xA0;
    const u8 handler[] = {
        0xE2, 0x20,                   // SEP #$20
        0xA9, 0x00,                   // OAMADDL/H = 0
        0x8D, 0x02, 0x21,
        0x8D, 0x03, 0x21,
        0xA9, 0x1E,                   // new sprite X = 30
        0x8D, 0x04, 0x21,
        0xA9, 0x00,                   // Y = 0, tile = 0, attr = 0
        0x8D, 0x04, 0x21,
        0x8D, 0x04, 0x21,
        0x8D, 0x04, 0x21,
        0xA9, 0x81,                   // CGADD = OBJ palette 0 colour 1
        0x8D, 0x21, 0x21,
        0xA9, 0x00,                   // CGDATA low = 0
        0x8D, 0x22, 0x21,
        0xA9, 0x7C,                   // CGDATA high = $7C -> blue $7C00
        0x8D, 0x22, 0x21,
        0xAD, 0x11, 0x42,             // acknowledge TIMEUP
        0x40,                         // RTI
    };
    std::memcpy(rom.data() + 0x2000, handler, sizeof handler);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(rom, false, 0));
    SnesPpu& ppu = machine.ppu();
    for (int py = 0; py < 8; ++py) ppu.vram()[py * 2] = 0xFF; // tile 0 colour 1
    ppu.writeReg(0x00, 0x0F); // display on
    ppu.writeReg(0x01, 0x00); // OBSEL 8x8 OBJ base 0
    ppu.writeReg(0x05, 0x00); // mode 0
    ppu.writeReg(0x2C, 0x10); // TM: OBJ
    ppu.cgram()[0] = 0x0000;
    ppu.cgram()[128 + 1] = 0x001F; // OBJ palette 0 colour 1: red
    for (int i = 0; i < 128; ++i) ppu.oam()[i * 4 + 1] = 0xE8;
    ppu.oam()[0] = 10;
    ppu.oam()[1] = 0;
    ppu.oam()[2] = 0;
    ppu.oam()[3] = 0;
    ppu.oam()[512] = 0;

    machine.runFrame(0);
    const SnesFramebuffer& fb = machine.framebuffer();
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 10], 0xFFFF0000u); // old red
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 30], 0xFF000000u); // no new sprite yet
    EXPECT_EQ(ppu.oam()[0], static_cast<u8>(30)); // persisted for next frame
    EXPECT_EQ(ppu.cgram()[128 + 1], static_cast<u16>(0x7C00));

    machine.runFrame(0);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 10], 0xFF000000u);
    EXPECT_EQ(fb.pixels[0 * SnesFramebuffer::kWidth + 30], 0xFF0000FFu); // new blue sprite
    EXPECT_EQ(machine.jitStats().compileFailures, 0ull);
}
