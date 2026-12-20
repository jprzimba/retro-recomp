#include "test_framework.h"
#include "test_util.h"
#include "core/megadrive/hardware/vdp/vdp.h"
#include <cstring>

using namespace RetroRecomp;

namespace {
void writeReg(Vdp& v, u8 reg, u8 value) {
    v.writeControl(static_cast<u16>(0x8000 | (reg << 8) | value));
}
void setVramAddress(Vdp& v, u16 addr) {
    v.writeControl(static_cast<u16>(0x4000 | (addr & 0x3FFF)));
    v.writeControl(static_cast<u16>((addr >> 14) & 3));
}
void setCramAddress(Vdp& v, u16 addr) {
    // CRAM command words carry the full 14-bit address field; CRAM itself only
    // decodes A6-A1, so entries 32..63 need bit 6 to survive the command word.
    v.writeControl(static_cast<u16>(0xC000 | (addr & 0x3FFF)));
    v.writeControl(0x0000);
}
void setVsramAddress(Vdp& v, u16 addr) {
    v.writeControl(static_cast<u16>(0x4000 | (addr & 0x3FFF)));
    v.writeControl(static_cast<u16>(0x0010 | ((addr >> 14) & 3)));
}
}

TEST(vdp_vram_autoincrement) {
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 15, 2);
    setVramAddress(v, 0xC000);
    v.writeData(0x1234);
    EXPECT_EQ(v.peekVram(0xC000), 0x12);
    EXPECT_EQ(v.peekVram(0xC001), 0x34);
    EXPECT_EQ(v.peekVram(0xC002), 0x00);
}

TEST(vdp_autoincrement_is_unsigned) {
    // Register 15 is an unsigned auto-increment: $80 adds +128 (one
    // 64-cell nametable row), as Sonic 2's loader uses when filling
    // empty cells down a column from the plane base. Treating $80 as
    // -128 filled upwards out of the nametable and corrupted the tile
    // graphics below it (level-card letter tiles). Verified against
    // Kega Fusion VRAM dumps.
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 15, 0x80); // +128
    setVramAddress(v, 0xC000);
    v.writeData(0xAAAA);
    v.writeData(0xBBBB);
    EXPECT_EQ(v.peekVram(0xC000), 0xAA);
    EXPECT_EQ(v.peekVram(0xC080), 0xBB); // next row (64 cells down)
    EXPECT_EQ(v.peekVram(0xC002), 0x00);

    // DMA dest with +$80 stride (one 64-cell row per step).
    writeReg(v, 1, 0x74);  // display on + DMA enable
    writeReg(v, 19, 3);    // length = 3 words
    writeReg(v, 20, 0);
    // Source: RAM $FF0000 (word address $7F8000 -> regs 21=00 22=80 23=7F).
    writeReg(v, 21, 0x00);
    writeReg(v, 22, 0x80);
    writeReg(v, 23, 0x7F);
    bus.write16(0xFF0000, 0x1111);
    bus.write16(0xFF0002, 0x2222);
    bus.write16(0xFF0004, 0x3333);
    v.writeControl(0x6100); // VRAM dest 0xE100 (low word)
    v.writeControl(0x0083); // trigger: dest high bits + DMA + VRAM write
    EXPECT_EQ(v.peekVram(0xE100), 0x11);
    EXPECT_EQ(v.peekVram(0xE180), 0x22); // 0xE100 + 0x80
    EXPECT_EQ(v.peekVram(0xE200), 0x33); // 0xE180 + 0x80
}

TEST(vdp_cram_write_and_backdrop) {
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    setCramAddress(v, 0);
    v.writeData(0x0EEE);
    EXPECT_EQ(v.peekCram(0), 0x1FF);
    setCramAddress(v, 0x1E);
    v.writeData(0x000E); // red
    EXPECT_EQ(v.peekCram(15), 0x007);
}

TEST(vdp_status_and_vint) {
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 1, 0x60); // display on + VInt enable
    v.beginFrame();
    v.beginLine(224);
    u16 st = v.readStatus();
    EXPECT_TRUE((st & 0x08) != 0);
    EXPECT_TRUE((st & 0x80) != 0);
    v.beginLine(0);
    EXPECT_TRUE((v.readStatus() & 0x08) == 0);
}

TEST(vdp_vblank_flag_asserts_with_vint_disabled) {
    // The status bit 7 flag asserts at VBlank even when register 1
    // bit 5 (VInt enable) is clear; the enable bit only gates the
    // interrupt. Mega-Lo-Mania writes reg1=$14 during init and polls
    // bit 7 for its first VBlank, hanging forever if the flag is
    // gated on the enable bit.
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 1, 0x14); // display on, VInt DISABLED
    v.beginFrame();
    v.beginLine(224);
    EXPECT_TRUE((v.readStatus() & 0x80) != 0);
    EXPECT_FALSE(v.vintPending());
    // The Z80 /INT line follows the VBlank edge regardless of the 68000
    // VInt enable: Championship Pro-Am's sound driver clears its mailbox
    // in the Z80 VBlank handler while reg1 has bit 5 clear.
    EXPECT_TRUE(v.z80VintPending());
}

TEST(vdp_z80_vint_edge_is_independent_of_68k_acceptance) {
    // The Z80 INT pin follows the VBlank edge even while the 68k
    // has not accepted (or has masked) IRQ6, and is a one-shot
    // per VBlank: Uncharted Waters' 68k waits for a sound-command
    // reply with interrupts masked, so coupling the Z80 interrupt
    // to m68k acceptance deadlocked its boot.
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 1, 0x60); // display on + VInt enable
    v.beginFrame();
    v.beginLine(224); // VBlank edge
    EXPECT_TRUE(v.z80VintPending());
    EXPECT_TRUE(v.takeZ80Vint());
    EXPECT_FALSE(v.takeZ80Vint()); // one-shot, not per-line
    EXPECT_TRUE(v.vintPending());  // 68k line untouched by the Z80 edge
    v.beginLine(225);
    EXPECT_FALSE(v.z80VintPending());
    EXPECT_TRUE(v.takeVint());
}

TEST(vdp_status_register_constant_bits) {
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 1, 0x40); // display on, no VInt
    v.beginFrame();
    v.beginLine(0);
    const u16 st = v.readStatus();
    // d13, d12 and d10 read as 1 on hardware, and the FIFO-empty flag is kept
    // asserted because the FIFO is not modelled.
    EXPECT_TRUE((st & 0x3400) == 0x3400);
    EXPECT_TRUE((st & 0x0200) != 0);
    EXPECT_TRUE((st & 0x0800) == 0); // d11 always 0
}

TEST(vdp_plane_render) {
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 0, 0x04);
    writeReg(v, 1, 0x44);      // display on, mode 5, no VInt
    writeReg(v, 2, 0x00);      // plane A at 0
    writeReg(v, 4, 0x07);      // plane B at 0xE000
    writeReg(v, 5, 0x00);      // sprite table at 0
    writeReg(v, 7, 0x00);
    writeReg(v, 12, 0x81);     // H40
    writeReg(v, 13, 0x3F);     // hscroll at 0xFC00
    writeReg(v, 15, 2);
    writeReg(v, 16, 0x11);     // 64x64

    // Clear hscroll entries for A and B.
    setVramAddress(v, 0xFC00);
    for (int i = 0; i < 8; ++i) v.writeData(0);
    // Plane B cell 0 transparent.
    setVramAddress(v, 0xE000);
    v.writeData(0);
    // Plane A cell 0: tile 1, palette 0.
    setVramAddress(v, 0x0000);
    v.writeData(0x0001);
    // Tile 1 pattern: first pixel color 15.
    setVramAddress(v, 0x0020);
    v.writeData(0xF000);
    for (int i = 1; i < 16; ++i) v.writeData(0);
    // CRAM entry 15 = white.
    setCramAddress(v, 0x1E);
    v.writeData(0x0EEE);

    u32 line[320]{};
    v.renderLine(0, line);
    EXPECT_EQ(line[0], 0xFFFFFFFFu);}

TEST(vdp_scene_metadata_layers_depth_and_motion) {
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 0, 0x04);
    writeReg(v, 1, 0x44);      // display on, mode 5, no VInt
    writeReg(v, 2, 0x00);      // plane A at 0
    writeReg(v, 4, 0x07);      // plane B at 0xE000
    writeReg(v, 5, 0x00);      // sprite table at 0
    writeReg(v, 7, 0x00);
    writeReg(v, 12, 0x81);     // H40 (320px, no x offset)
    writeReg(v, 13, 0x3F);     // hscroll at 0xFC00
    writeReg(v, 15, 2);
    writeReg(v, 16, 0x11);     // 64x64 planes
    setVramAddress(v, 0xFC00);
    for (int i = 0; i < 8; ++i) v.writeData(0);
    setVramAddress(v, 0xE000);
    v.writeData(0);            // plane B cell 0 transparent
    setVramAddress(v, 0x0000);
    v.writeData(0x0001);       // plane A cell 0: tile 1 palette 0
    setVramAddress(v, 0x0020);
    v.writeData(0xF000);       // tile 1 pixel (0,0) = colour 15
    for (int i = 1; i < 16; ++i) v.writeData(0);
    setCramAddress(v, 0x1E);
    v.writeData(0x0EEE);       // CRAM 15 = white

    u32 line[320] {};
    ScenePixel scene[320] {};
    v.renderLine(0, line, scene);
    EXPECT_EQ(scene[0].layer, static_cast<u8>(SceneLayer::Layer0));
    EXPECT_EQ(scene[0].layers, static_cast<u8>(sceneLayerBit(SceneLayer::Layer0)));
    EXPECT_EQ(scene[0].depth, static_cast<u8>(255 - 32)); // priority 1
    EXPECT_TRUE((scene[0].flags & SceneFlags::Opaque) != 0);
    EXPECT_EQ(scene[0].motionX, static_cast<s16>(0));
    EXPECT_EQ(scene[100].layer, static_cast<u8>(SceneLayer::Backdrop));
    EXPECT_EQ(scene[100].depth, static_cast<u8>(255));
    EXPECT_TRUE((scene[100].layers & sceneLayerBit(SceneLayer::Backdrop)) != 0);

    // Shift plane A horizontally by +2 pixels: pixel 0 wraps in at x=2 and
    // the scene motion hint is -2 source pixels.
    setVramAddress(v, 0xFC00);
    v.writeData(0x0002);
    ScenePixel moved[320] {};
    v.renderLine(0, line, moved);
    EXPECT_EQ(moved[2].layer, static_cast<u8>(SceneLayer::Layer0));
    EXPECT_EQ(moved[2].motionX, static_cast<s16>(-2));
}

TEST(vdp_shadow_highlight_operator_sense) {
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 0, 0x04);
    writeReg(v, 1, 0x44);      // display on, mode 5, no VInt
    writeReg(v, 2, 0x00);      // plane A at 0 (all transparent, low priority)
    writeReg(v, 4, 0x07);      // plane B at 0xE000
    writeReg(v, 5, 0x60);      // sprite table at 0xC000
    writeReg(v, 7, 0x00);
    writeReg(v, 12, 0x89);     // H40 + shadow/highlight enable
    writeReg(v, 13, 0x3F);     // hscroll at 0xFC00
    writeReg(v, 15, 2);
    writeReg(v, 16, 0x11);     // 64x64

    // Clear hscroll entries for A and B.
    setVramAddress(v, 0xFC00);
    for (int i = 0; i < 8; ++i) v.writeData(0);

    // Backdrop color 0 = (2,2,2): normal 0x484848, shadowed 0x242424.
    setCramAddress(v, 0);
    v.writeData(0x0444);

    // Two 1x1 operator sprites: palette 3 color 14 (0x3E) at x=0 and
    // palette 3 color 15 (0x3F) at x=8. SAT coordinates are offset by 128.
    setVramAddress(v, 0xC000);
    v.writeData(0x0080);       // Y = 128 -> screen y 0
    v.writeData(0x0001);       // size 1x1, link to sprite 1
    v.writeData(0x6040);       // palette 3, tile 0x40, low priority
    v.writeData(0x0080);       // X = 128 -> screen x 0
    v.writeData(0x0080);       // Y = 128
    v.writeData(0x0000);       // size 1x1, end of chain
    v.writeData(0x6041);       // palette 3, tile 0x41, low priority
    v.writeData(0x0088);       // X = 136 -> screen x 8

    // Tile 0x40 = all 0xE (highlight operator), tile 0x41 = all 0xF
    // (shadow operator).
    setVramAddress(v, 0x40 * 32);
    for (int i = 0; i < 16; ++i) v.writeData(0xEEEE);
    setVramAddress(v, 0x41 * 32);
    for (int i = 0; i < 16; ++i) v.writeData(0xFFFF);

    u32 line[320]{};
    v.renderLine(0, line);
    EXPECT_EQ(line[0], 0xFF484848u);  // 3Eh highlights the shadowed backdrop
    EXPECT_EQ(line[8], 0xFF242424u);  // 3Fh shadows; shadow + shadow stays shadow
    EXPECT_EQ(line[16], 0xFF242424u); // plain backdrop is shadowed by default
}

TEST(vdp_palette3_colors_draw_when_shadow_highlight_disabled) {
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 0, 0x04);
    writeReg(v, 1, 0x44);      // display on, mode 5, no VInt
    writeReg(v, 2, 0x00);      // plane A at 0 (transparent)
    writeReg(v, 4, 0x07);      // plane B at 0xE000 (transparent)
    writeReg(v, 5, 0x60);      // sprite table at 0xC000
    writeReg(v, 7, 0x00);      // backdrop = palette 0 color 0
    writeReg(v, 12, 0x81);     // H40, shadow/highlight DISABLED
    writeReg(v, 13, 0x3F);     // hscroll at 0xFC00
    writeReg(v, 15, 2);
    writeReg(v, 16, 0x11);     // 64x64

    setVramAddress(v, 0xFC00);
    for (int i = 0; i < 8; ++i) v.writeData(0);

    // One 2x1 sprite using palette 3 colours 14 and 15.
    setVramAddress(v, 0xC000);
    v.writeData(0x0080);       // Y = 128 -> screen y 0
    v.writeData(0x0400);       // 2 tiles wide, 1 high, end of chain
    v.writeData(0x6040);       // palette 3, tile 0x40, low priority
    v.writeData(0x0080);       // X = 128 -> screen x 0

    // Tile 0x40 = all colour 14, tile 0x41 = all colour 15.
    setVramAddress(v, 0x40 * 32);
    for (int i = 0; i < 16; ++i) v.writeData(0xEEEE);
    setVramAddress(v, 0x41 * 32);
    for (int i = 0; i < 16; ++i) v.writeData(0xFFFF);

    // Palette 3, colour 14 = red, colour 15 = white.
    setCramAddress(v, 3 * 32 + 14 * 2);
    v.writeData(0x00E);
    setCramAddress(v, 3 * 32 + 15 * 2);
    v.writeData(0xEEE);

    u32 line[320]{};
    v.renderLine(0, line);
    // Without shadow/highlight 3Eh and 3Fh are plain colours, not operators.
    EXPECT_EQ(line[0], 0xFFFF0000u);
    EXPECT_EQ(line[8], 0xFFFFFFFFu);
}

TEST(vdp_sprite_column_major_and_y_offset) {
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 0, 0x04);
    writeReg(v, 1, 0x44);      // display on, V28
    writeReg(v, 2, 0x00);      // plane A table at 0 (all blank cells)
    writeReg(v, 4, 0x07);      // plane B at 0xE000
    writeReg(v, 5, 0x60);      // sprite table at 0xC000
    writeReg(v, 7, 0x00);
    writeReg(v, 12, 0x81);     // H40
    writeReg(v, 13, 0x3F);     // hscroll at 0xFC00
    writeReg(v, 15, 2);
    writeReg(v, 16, 0x11);     // 64x64

    // One 2x2 sprite at (0,0): SAT y/x are offset by 128, size byte 0x05
    // (2 tiles wide, 2 tiles high), link 0.
    setVramAddress(v, 0xC000);
    v.writeData(0x0080);       // Y = 128 -> screen y 0
    v.writeData(0x0500);       // size 0x05, link 0x00
    v.writeData(0x0010);       // pattern 0x10
    v.writeData(0x0080);       // X = 128 -> screen x 0

    // Tiles are stored first vertically, then horizontally:
    // 0x10 = column 0 top, 0x11 = column 0 bottom,
    // 0x12 = column 1 top, 0x13 = column 1 bottom.
    for (int t = 0; t < 4; ++t) {
        setVramAddress(v, static_cast<u16>((0x10 + t) * 32));
        v.writeData(static_cast<u16>(0x1111u * static_cast<u32>(t + 1)));
        for (int i = 1; i < 16; ++i) v.writeData(0);
    }
    // CRAM entries 1..4: red, green, blue, white.
    setCramAddress(v, 1 * 2); v.writeData(0x00E);
    setCramAddress(v, 2 * 2); v.writeData(0x0E0);
    setCramAddress(v, 3 * 2); v.writeData(0xE00);
    setCramAddress(v, 4 * 2); v.writeData(0xEEE);

    u32 row0[320]{};
    u32 row8[320]{};
    v.renderLine(0, row0);
    v.renderLine(8, row8);
    EXPECT_EQ(row0[0], 0xFFFF0000u); // column 0, top => tile 0x10
    EXPECT_EQ(row0[8], 0xFF0000FFu); // column 1, top => tile 0x12
    EXPECT_EQ(row8[0], 0xFF00FF00u); // column 0, bottom => tile 0x11
    EXPECT_EQ(row8[8], 0xFFFFFFFFu); // column 1, bottom => tile 0x13
}

TEST(vdp_sprite_flags_live_in_tile_word) {
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 0, 0x04);
    writeReg(v, 1, 0x44);      // display on, V28
    writeReg(v, 2, 0x20);      // plane A table at 0x8000
    writeReg(v, 4, 0x07);      // plane B at 0xE000
    writeReg(v, 5, 0x60);      // sprite table at 0xC000
    writeReg(v, 7, 0x00);
    writeReg(v, 12, 0x81);     // H40
    writeReg(v, 13, 0x3F);     // hscroll at 0xFC00
    writeReg(v, 15, 2);
    writeReg(v, 16, 0x11);     // 64x64

    // Plane A cell (0,0): tile 0x20, palette 0, low priority. Solid pixel 1.
    setVramAddress(v, 0x8000);
    v.writeData(0x0020);
    setVramAddress(v, static_cast<u16>(0x0020 * 32));
    for (int i = 0; i < 16; ++i) v.writeData(0x1111);

    // Sprite tile 0x30: pixel 1 in column 0, pixel 2 in column 7.
    setVramAddress(v, static_cast<u16>(0x0030 * 32));
    for (int i = 0; i < 8; ++i) {
        v.writeData(0x1000);   // pixel 0 = colour 1
        v.writeData(0x0002);   // pixel 7 = colour 2
    }
    // One 1x1 sprite at (0,0). Palette/priority/flip belong to the +4 word.
    setVramAddress(v, 0xC000);
    v.writeData(0x0080);       // Y
    v.writeData(0x0000);       // 1x1, link 0
    v.writeData(0x2030);       // tile 0x30, palette 1, low priority, no flip
    v.writeData(0x0080);       // X

    // CRAM: palette 0 entry 1 = red, palette 1 entries 1/2 = green/blue.
    setCramAddress(v, 1 * 2); v.writeData(0x00E);
    setCramAddress(v, (16 + 1) * 2); v.writeData(0x0E0);
    setCramAddress(v, (16 + 2) * 2); v.writeData(0xE00);

    u32 row0[320]{};
    v.renderLine(0, row0);
    // Low-priority sprite (2) beats low-priority plane A (1).
    EXPECT_EQ(row0[0], 0xFF00FF00u); // palette 1, pixel 1 = green

    // Flip flags also live in the +4 word: H-flip mirrors pixel 2 to x=0.
    setVramAddress(v, 0xC004);
    v.writeData(0x2830);       // tile 0x30 | HF | palette 1
    v.renderLine(0, row0);
    EXPECT_EQ(row0[0], 0xFF0000FFu); // palette 1, pixel 2 = blue

    // High-priority plane A (4) now covers the low-priority sprite (2).
    setVramAddress(v, 0x8000);
    v.writeData(0x8020);
    setVramAddress(v, 0xC004);
    v.writeData(0x2030);
    v.renderLine(0, row0);
    EXPECT_EQ(row0[0], 0xFFFF0000u); // palette 0, pixel 1 = red

    // A high-priority sprite (5) is drawn above high-priority plane A (4).
    setVramAddress(v, 0xC004);
    v.writeData(0xA030);       // tile 0x30 | HIPRI | palette 1
    v.renderLine(0, row0);
    EXPECT_EQ(row0[0], 0xFF00FF00u); // palette 1, pixel 1 = green
}

TEST(vdp_sprite_table_at_fc00_renders) {
    // Art of Fighting keeps its sprite table at $FC00 (reg5=$7E);
    // a `satBase < 0xFC00` guard excluded it and no sprite drew.
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 0, 0x04);
    writeReg(v, 1, 0x44);      // display on, V28
    writeReg(v, 2, 0x20);      // plane A table at 0x8000 (empty)
    writeReg(v, 4, 0x07);      // plane B at 0xE000
    writeReg(v, 5, 0x7E);      // sprite table at 0xFC00
    writeReg(v, 7, 0x00);
    writeReg(v, 12, 0x81);     // H40
    writeReg(v, 13, 0x3F);     // hscroll at 0xFC00
    writeReg(v, 15, 2);
    writeReg(v, 16, 0x11);     // 64x64

    // Sprite tile 0x30: solid pixel 1.
    setVramAddress(v, static_cast<u16>(0x0030 * 32));
    for (int i = 0; i < 16; ++i) v.writeData(0x1111);
    // One 1x1 sprite at (0,0) in the $FC00 table.
    setVramAddress(v, 0xFC00);
    v.writeData(0x0080);       // Y
    v.writeData(0x0000);       // 1x1, link 0
    v.writeData(0x2030);       // tile 0x30, palette 1, low priority
    v.writeData(0x0080);       // X

    setCramAddress(v, (16 + 1) * 2); v.writeData(0x0E0); // pal1[1] green

    u32 row0[320]{};
    v.renderLine(0, row0);
    EXPECT_EQ(row0[0], 0xFF00FF00u);
}

TEST(vdp_vsram_is_interleaved_per_plane) {
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 0, 0x04);
    writeReg(v, 1, 0x44);      // display on, V28
    writeReg(v, 2, 0x00);      // plane A at 0 (all cells transparent)
    writeReg(v, 4, 0x07);      // plane B at 0xE000
    writeReg(v, 5, 0x00);      // no sprites
    writeReg(v, 7, 0x00);
    writeReg(v, 12, 0x81);     // H40
    writeReg(v, 13, 0x3F);     // hscroll at 0xFC00
    writeReg(v, 15, 2);
    writeReg(v, 16, 0x00);     // 32x32 planes

    // Plane B row 0 uses tile 0x20 (red) and row 1 uses tile 0x21 (green).
    setVramAddress(v, 0xE000);
    v.writeData(0x0020);
    setVramAddress(v, static_cast<u16>(0xE000 + 32 * 2));
    v.writeData(0x0021);
    setVramAddress(v, static_cast<u16>(0x20 * 32));
    for (int i = 0; i < 2; ++i) v.writeData(0x1111); // tile 0x20 row 0 = colour 1
    for (int i = 0; i < 14; ++i) v.writeData(0x0000);
    setVramAddress(v, static_cast<u16>(0x21 * 32));
    for (int i = 0; i < 2; ++i) v.writeData(0x2222); // tile 0x21 row 0 = colour 2
    for (int i = 0; i < 14; ++i) v.writeData(0x0000);

    setCramAddress(v, 1 * 2); v.writeData(0x00E); // red
    setCramAddress(v, 2 * 2); v.writeData(0x0E0); // green

    // VSRAM word 0 is plane A and word 1 is plane B. Scroll plane B by one
    // name-table row (8 pixels): line 0 must sample row 1 (tile 0x21, green).
    setVsramAddress(v, 0);
    v.writeData(0);   // A
    v.writeData(8);   // B

    u32 row0[320]{};
    v.renderLine(0, row0);
    EXPECT_EQ(row0[0], 0xFF00FF00u); // green: plane B used its own VSRAM word
}

TEST(vdp_dma_fill_byte_written_after_trigger) {
    // Sonic the Hedgehog's ClearVRAM triggers a fill DMA and only then
    // writes the fill byte (0) to the data port: on hardware the byte is
    // taken from the data register during the transfer, so the fill must
    // use the byte written after the trigger, not the previous one.
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 1, 0x54);   // display off, DMA on
    writeReg(v, 15, 1);     // address increment 1 (ClearVRAM style)
    // Preset the fill region and leave 0xAB as the stale fill byte.
    setVramAddress(v, 0x3000);
    v.writeData(0xFFFF);
    v.writeData(0xFFFF);
    v.writeData(0x12AB);
    writeReg(v, 19, 4);     // length 4 words
    writeReg(v, 20, 0);
    writeReg(v, 21, 0);
    writeReg(v, 22, 0);
    writeReg(v, 23, 0x80);  // DMA fill
    v.writeControl(0x7000); // destination low bits: 0x3000, VRAM write code
    v.writeControl(0x0080); // trigger: destination 0x3000, VRAM write + DMA
    v.writeData(0x0000);    // the byte ClearVRAM writes after triggering
    EXPECT_EQ(v.peekVram(0x3000), 0x00);
    EXPECT_EQ(v.peekVram(0x3001), 0x00);
    EXPECT_EQ(v.peekVram(0x3002), 0x00);
    EXPECT_EQ(v.peekVram(0x3003), 0x00);
    EXPECT_EQ(v.peekVram(0x3004), 0x00);

    // The classic order (byte preset before the trigger) still works: the
    // pending fill is flushed by the next access with the preset byte.
    setVramAddress(v, 0x3100);
    v.writeData(0x125A);
    writeReg(v, 19, 2);
    writeReg(v, 20, 0);
    writeReg(v, 23, 0x80);
    v.writeControl(0x7100); // destination 0x3100, VRAM write code
    v.writeControl(0x0080); // trigger DMA fill
    (void)v.readStatus();   // polling flushes the pending fill
    EXPECT_EQ(v.peekVram(0x3100), 0x5A);
    EXPECT_EQ(v.peekVram(0x3101), 0x5A);
    EXPECT_EQ(v.peekVram(0x3102), 0x00); // length was 2 words at increment 1
}

TEST(vdp_dma_fill_byte_written_as_byte_after_trigger) {
    // Golden Axe's plane clear triggers DMA fill and writes the fill byte
    // with a byte store to the data port. For an even-address byte write the
    // byte lands in the high half of the merged word, so the fill must use
    // the byte actually written, not the stale low byte of the data latch
    // (which filled plane A with $EE and hid the whole stage).
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 1, 0x54);   // display off, DMA on
    writeReg(v, 15, 1);     // address increment 1
    setVramAddress(v, 0x3000);
    v.writeData(0xFFEE);    // stale latch low byte 0xEE must not become the fill
    writeReg(v, 19, 4);
    writeReg(v, 20, 0);
    writeReg(v, 21, 0);
    writeReg(v, 22, 0);
    writeReg(v, 23, 0x80);  // DMA fill
    v.writeControl(0x7000);
    v.writeControl(0x0080); // trigger
    v.writeDataByte(0x00, false); // even-address byte write supplies the fill byte
    EXPECT_EQ(v.peekVram(0x3000), 0x00);
    EXPECT_EQ(v.peekVram(0x3001), 0x00);
    EXPECT_EQ(v.peekVram(0x3002), 0x00);
    EXPECT_EQ(v.peekVram(0x3003), 0x00);

    // Odd-address byte writes supply the fill byte from the low half.
    setVramAddress(v, 0x3100);
    v.writeData(0xFFFF);
    writeReg(v, 19, 2);
    writeReg(v, 20, 0);
    writeReg(v, 23, 0x80);
    v.writeControl(0x7100);
    v.writeControl(0x0080); // trigger
    v.writeDataByte(0x5A, true);
    EXPECT_EQ(v.peekVram(0x3100), 0x5A);
    EXPECT_EQ(v.peekVram(0x3101), 0x5A);
}

TEST(vdp_register_write_clears_code_register) {
    // Hardware behaviour (verified on real hardware): writing a VDP
    // register clears the code register, so data-port writes afterwards
    // are reads (code 0) and are ignored. Golden Axe II relies on this:
    // its loader streams data-port writes after register writes during
    // the SEGA-logo/story load, and honouring them filled tile 0 with
    // stream garbage that plane A then drew over the whole screen.
    // A data-port access also clears the control write-pending flag.
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 15, 2);
    setVramAddress(v, 0x2000);
    v.writeData(0x1234);
    EXPECT_EQ(v.peekVram(0x2000), 0x12);
    EXPECT_EQ(v.peekVram(0x2001), 0x34);
    writeReg(v, 1, 0x54); // clears the code register
    v.writeData(0xBEEF);  // ignored: code is now a read code
    EXPECT_EQ(v.peekVram(0x2002), 0x00);
    EXPECT_EQ(v.peekVram(0x2003), 0x00);
    setVramAddress(v, 0x2004);
    v.writeData(0xCAFE);
    EXPECT_EQ(v.peekVram(0x2004), 0xCA);
    EXPECT_EQ(v.peekVram(0x2005), 0xFE);

    // Pending flag: a data-port access after the first command half makes
    // the next control write a fresh register write, not the second half.
    v.reset();
    writeReg(v, 15, 2);
    v.writeControl(0x4100); // first half only: address low bits $0100, pending
    v.writeData(0x7777);    // writes at $0100 and clears the pending flag
    EXPECT_EQ(v.peekVram(0x0100), 0x77);
    writeReg(v, 15, 4);     // register write (increment 4), not a command half
    setVramAddress(v, 0x3000);
    v.writeData(0xAABB);
    v.writeData(0xCCDD);
    EXPECT_EQ(v.peekVram(0x3000), 0xAA);
    EXPECT_EQ(v.peekVram(0x3004), 0xCC);
}

TEST(vdp_dma_from_ram) {
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 1, 0x54);   // display off, DMA on
    writeReg(v, 15, 2);
    writeReg(v, 19, 2);     // length 2 words
    writeReg(v, 20, 0);
    writeReg(v, 21, 0x00);  // source register holds byte address >> 1
    writeReg(v, 22, 0x88);
    writeReg(v, 23, 0x7F);  // -> byte address 0xFF1000 (work RAM offset 0x1000)
    bus.write16(0xFF1000, 0xCAFE);
    bus.write16(0xFF1002, 0xBEEF);
    // DMA command: destination 0x2000, second word with CD5 set.
    v.writeControl(0x6000);
    v.writeControl(0x0080);
    EXPECT_EQ(v.peekVram(0x2000), 0xCA);
    EXPECT_EQ(v.peekVram(0x2001), 0xFE);
    EXPECT_EQ(v.peekVram(0x2002), 0xBE);
}

TEST(vdp_vram_copy_dma_is_byte_granular) {
    // VRAM copy DMA transfers bytes: the length register counts bytes, the
    // source advances one byte per step and the destination advances by the
    // auto-increment register (1 for a contiguous block). F-15 Strike Eagle
    // II copies 0xE00 bytes from $E400 to $F200 with inc=1; the old
    // word-based copy advanced the destination 1 byte per word, overlapped
    // the source and left page B corrupt.
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 15, 2);
    setVramAddress(v, 0xE400);
    v.writeData(0x1122);
    v.writeData(0x3344);
    v.writeData(0x5566);
    writeReg(v, 1, 0x54);   // display off, DMA on
    writeReg(v, 15, 1);     // byte copy stride
    writeReg(v, 19, 6);     // 6 bytes = three words
    writeReg(v, 20, 0);
    writeReg(v, 21, 0x00);  // source $E400
    writeReg(v, 22, 0xE4);
    writeReg(v, 23, 0xC0);  // VRAM copy DMA
    v.writeControl(0x7200); // destination $F200 low bits
    v.writeControl(0x0083); // high bits + DMA trigger
    EXPECT_EQ(v.peekVram(0xF200), 0x11);
    EXPECT_EQ(v.peekVram(0xF201), 0x22);
    EXPECT_EQ(v.peekVram(0xF202), 0x33);
    EXPECT_EQ(v.peekVram(0xF203), 0x44);
    EXPECT_EQ(v.peekVram(0xF204), 0x55);
    EXPECT_EQ(v.peekVram(0xF205), 0x66);
}

TEST(vdp_68k_dma_halts_cpu_cycles) {
    // 68k-to-VDP DMA owns the bus on hardware: the 68000 is halted for the
    // transfer (one bus read plus the VDP write per word, ~4 cycles/word).
    // The halt is charged to the CPU clock so frame/slice budgets and
    // VBlank phase advance like the real bus arbitration. (Golden Axe I's
    // stage loader depends on this phase: with free DMAs its
    // tile-streaming chunk straddled a VBlank and the handler's palette
    // DMA hijacked the data port, tinting the load screen brown instead
    // of black. Kega Fusion charges effectively nothing here — measured
    // with an HInt-counting test ROM at 1-2 lines for a 1024-word DMA —
    // but a small halt is what both Golden Axe loaders' phases converge
    // to, and it keeps DMA-heavy VBlank budgets honest.)
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    M68KState state{};
    state.bus = &bus;
    bus.setCpuState(&state);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 1, 0x54);   // display off, DMA on
    writeReg(v, 15, 2);
    writeReg(v, 19, 100);   // length 100 words
    writeReg(v, 20, 0);
    writeReg(v, 21, 0x00);
    writeReg(v, 22, 0x88);
    writeReg(v, 23, 0x7F);  // source byte address 0xFF1000
    bus.write16(0xFF1000, 0xCAFE);
    const u32 cyclesBefore = state.cycles;
    v.writeControl(0x6000);
    v.writeControl(0x0080); // trigger the DMA
    EXPECT_EQ(state.cycles - cyclesBefore, 100u * 4u);
    EXPECT_EQ(v.peekVram(0x2000), 0xCA);
}

TEST(vdp_fill_dma_busy_window) {
    // Fill DMA runs in the background on hardware and asserts the
    // DMA-busy status bit for the transfer duration (~12 68000 cycles
    // per word = one word per 8 VDP cycles). Loaders poll the bit
    // (Golden Axe's chunk fills); clearing it at the first poll lets
    // them race ahead by thousands of cycles per fill and drift their
    // VBlank phase (Golden Axe I's stage-load chunk then straddles the
    // VBlank palette DMA). Kega Fusion applies fill instantly (poll
    // count zero on the test ROM), but the window is the hardware rate
    // the loaders' phase converges to.
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    M68KState state{};
    state.bus = &bus;
    bus.setCpuState(&state);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 1, 0x54);
    writeReg(v, 15, 2);
    writeReg(v, 19, 64);
    writeReg(v, 20, 0);
    writeReg(v, 21, 0);
    writeReg(v, 22, 0);
    writeReg(v, 23, 0x80);  // DMA fill
    v.writeControl(0x6000);
    v.writeControl(0x0080); // trigger
    v.writeData(0x00AB);    // supplies the fill byte and flushes the fill
    EXPECT_EQ(v.peekVram(0x2000), 0xAB);
    EXPECT_EQ(v.peekVram(0x2001), 0xAB);
    // Busy bit asserted for len*12 cycles from the flush, then clear.
    EXPECT_EQ(v.readStatus() & 0x02, 0x02);
    state.totalCycles += 64 * 12;
    EXPECT_EQ(v.readStatus() & 0x02, 0);
}

TEST(vdp_interlace_double_res_tiles_and_sprite_y) {
    // Register $0C bits 2-1 == 3 selects double-resolution interlace
    // (Sonic 2 two-player/attract split screen): tiles are 8x16 (64
    // bytes), logical line = 2 * output line, and the sprite Y offset
    // is +256 logical pixels instead of +128.
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 0, 0x04);
    writeReg(v, 1, 0x44);      // display on, mode 5, no VInt
    writeReg(v, 2, 0x00);      // plane A at 0
    writeReg(v, 4, 0x07);      // plane B at 0xE000
    writeReg(v, 5, 0x7C);      // sprite table at 0xF800
    writeReg(v, 7, 0x00);
    writeReg(v, 12, 0x87);     // H40 + interlace double-res
    writeReg(v, 13, 0x3F);     // hscroll at 0xFC00
    writeReg(v, 15, 2);
    writeReg(v, 16, 0x01);     // 64x32 (shared by both planes)

    setVramAddress(v, 0xFC00);
    for (int i = 0; i < 8; ++i) v.writeData(0);
    // Plane A cell (0,0) = tile 1.
    setVramAddress(v, 0x0000);
    v.writeData(0x0001);
    // Tile 1 in interlace mode is 64 bytes at 0x40: make it all colour 15.
    setVramAddress(v, 0x0040);
    for (int i = 0; i < 32; ++i) v.writeData(0xFFFF);
    // Tile 2 (sprite) likewise at 0x80.
    setVramAddress(v, 0x0080);
    for (int i = 0; i < 32; ++i) v.writeData(0xFFFF);
    // Sprite 0: Y raw 272 (logical top 16 with the +256 offset -> output
    // line 8), 1x1, tile 2 palette 0, X raw 144 (left 16), link end.
    setVramAddress(v, 0xF800);
    v.writeData(272);
    v.writeData(0x0000);
    v.writeData(0x0002);
    v.writeData(144);
    // CRAM entry 15 = white; backdrop (entry 0) stays black.
    setCramAddress(v, 0x1E);
    v.writeData(0x0EEE);

    u32 row0[320]{};
    u32 row8[320]{};
    v.renderLine(0, row0);
    v.renderLine(8, row8);
    EXPECT_EQ(row0[0], 0xFFFFFFFFu); // tile row 0 pixel row 0 (logical 0)
    EXPECT_EQ(row0[16], 0xFF000000u); // sprite starts at output line 8
    EXPECT_EQ(row8[16], 0xFFFFFFFFu); // sprite pixel row 0 at output line 8
    EXPECT_EQ(row8[0], 0xFF000000u); // plane row 1 is transparent (backdrop)
}

TEST(vdp_window_replaces_plane_a_with_transparent_window) {
    // The window plane replaces plane A inside its region (MacDonald:
    // "the window plane acts as a replacement for plane A"). A transparent
    // window pixel therefore does not reveal the scrolled plane-A tile
    // underneath: it falls through to plane B/sprite/backdrop. Dick Tracy's
    // window nametable shares VRAM with plane-A rows at vscroll $0100, and
    // showing plane A through transparent window cells painted a duplicate
    // HUD shifted by hscroll when the level scrolled. Here column 1 has a
    // transparent window cell over plane-A tile 1, and plane B is empty, so
    // the pixel must be backdrop black rather than plane A red.
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 15, 2); // auto-increment 2 for the VRAM/CRAM streams below
    // Palette entries 1 (red) and 2 (green) in bus format
    // (0000BBB0GGG0RRR0); backdrop entry 0 stays black.
    setCramAddress(v, 0x0002);
    v.writeData(0x000E);
    setCramAddress(v, 0x0004);
    v.writeData(0x00E0);
    // Tile 1 = colour 1 everywhere, tile 2 = colour 2 everywhere.
    setVramAddress(v, 0x20);
    for (int i = 0; i < 16; ++i) v.writeData(0x1111);
    setVramAddress(v, 0x40);
    for (int i = 0; i < 16; ++i) v.writeData(0x2222);
    writeReg(v, 16, 0x01);  // planes 64x32
    writeReg(v, 2, 0x30);   // plane A nametable at $C000
    writeReg(v, 3, 0x34);   // window nametable at $D000
    writeReg(v, 4, 0x38);   // plane B at $8000 (zero tiles: transparent)
    writeReg(v, 17, 0x00);  // window from the left edge...
    writeReg(v, 18, 0x01);  // ...over the top 8 lines
    writeReg(v, 1, 0x40);   // display on
    writeReg(v, 12, 0x01);  // H32 (320px wide, no border offset)
    // Plane A row 0: tile 1 in both columns.
    setVramAddress(v, 0xC000);
    v.writeData(0x0001);
    v.writeData(0x0001);
    // Window row 0: tile 2 (drawn) over column 0, empty over column 1.
    setVramAddress(v, 0xD000);
    v.writeData(0x0002);
    v.writeData(0x0000);

    u32 row[320]{};
    v.renderLine(0, row);
    EXPECT_EQ(row[0], 0xFF00FF00u); // window tile 2 replaces plane A tile 1
    EXPECT_EQ(row[8], 0xFF000000u); // transparent window: plane A is replaced, backdrop shows
}

TEST(vdp_window_h32_nametable_stride_is_32_cells) {
    // The window nametable is fixed-size by display width: 32x32
    // cells in H32 mode, 64x32 in H40. Fetching it with a 64-cell
    // stride in H32 (3 Ninjas Kick Back's HUD, verified against a
    // Kega Fusion 3.64 savestate: window rows 1-4 hold the portrait,
    // globe/counter icons and the timer digits, row 5 is empty)
    // shifted every row below the first and landed rows 3-4 on the
    // tile-pattern data stored after the table, clipping the HUD
    // icons and erasing the timer digits.
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 15, 2);
    setCramAddress(v, 0x0002);
    v.writeData(0x000E); // entry 1 red
    setCramAddress(v, 0x0004);
    v.writeData(0x00E0); // entry 2 green
    setCramAddress(v, 0x0006);
    v.writeData(0x0E00); // entry 3 blue
    setVramAddress(v, 0x20);
    for (int i = 0; i < 16; ++i) v.writeData(0x1111); // tile 1 red
    setVramAddress(v, 0x40);
    for (int i = 0; i < 16; ++i) v.writeData(0x2222); // tile 2 green
    setVramAddress(v, 0x60);
    for (int i = 0; i < 16; ++i) v.writeData(0x3333); // tile 3 blue
    writeReg(v, 16, 0x01);  // planes 64x32
    writeReg(v, 2, 0x30);   // plane A at $C000 (64-cell rows)
    writeReg(v, 3, 0x34);   // window at $D000
    writeReg(v, 17, 0x00);  // no horizontal window component
    writeReg(v, 18, 0x05);  // window over the top 40 lines (as in 3 Ninjas)
    writeReg(v, 1, 0x40);   // display on
    writeReg(v, 12, 0x00);  // H32: 256px wide, output offset by 32
    // Plane A rows 1 and 2 (64-cell stride): tile 1 in column 0.
    setVramAddress(v, 0xC080);
    v.writeData(0x0001);
    setVramAddress(v, 0xC100);
    v.writeData(0x0001);
    // Window rows at the hardware 32-cell stride: row 1 (line 8) is
    // tile 2, row 2 (line 16) is tile 3. A 64-cell stride would read
    // the row-2 tile at line 8 instead.
    setVramAddress(v, 0xD040);
    v.writeData(0x0002);
    setVramAddress(v, 0xD080);
    v.writeData(0x0003);

    u32 row8[320]{};
    u32 row16[320]{};
    v.renderLine(8, row8);
    v.renderLine(16, row16);
    EXPECT_EQ(row8[32], 0xFF00FF00u);  // window row 1 tile 2 over plane A
    EXPECT_EQ(row16[32], 0xFF0000FFu); // window row 2 tile 3 over plane A
}

TEST(vdp_window_right_down_and_zero_field_boundaries) {
    // Register 17/18 direction bits select which side of the
    // boundary the window occupies (MacDonald: RIGHT=1 shows
    // [WHP*16, width), DOWN=1 shows [WVP*8, bottom)); a zero field
    // with the direction bit set selects the whole axis. Measuring
    // the window back from the far edge instead placed every
    // right/bottom window at the wrong position.
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 15, 2);
    setCramAddress(v, 0x0002);
    v.writeData(0x000E); // entry 1 red
    setCramAddress(v, 0x0004);
    v.writeData(0x00E0); // entry 2 green
    setVramAddress(v, 0x20);
    for (int i = 0; i < 16; ++i) v.writeData(0x1111); // tile 1 red
    setVramAddress(v, 0x40);
    for (int i = 0; i < 16; ++i) v.writeData(0x2222); // tile 2 green
    writeReg(v, 16, 0x01);  // planes 64x32
    writeReg(v, 2, 0x30);   // plane A at $C000
    writeReg(v, 3, 0x34);   // window at $D000 (64-cell rows, H40)
    writeReg(v, 1, 0x40);   // display on
    writeReg(v, 12, 0x01);  // H40: 320px wide, no offset
    // Plane A rows 0-1 tile 1 across the first columns.
    setVramAddress(v, 0xC000);
    for (int i = 0; i < 8; ++i) v.writeData(0x0001);
    setVramAddress(v, 0xC080);
    for (int i = 0; i < 8; ++i) v.writeData(0x0001);
    // Window rows 0-1 tile 2.
    setVramAddress(v, 0xD000);
    for (int i = 0; i < 8; ++i) v.writeData(0x0002);
    setVramAddress(v, 0xD080);
    for (int i = 0; i < 8; ++i) v.writeData(0x0002);

    u32 row[320]{};
    // DOWN=1, WVP=1: window from line 8 to the bottom, full width.
    writeReg(v, 17, 0x00);
    writeReg(v, 18, 0x81);
    v.renderLine(0, row);
    EXPECT_EQ(row[0], 0xFFFF0000u); // plane A above the window
    v.renderLine(8, row);
    EXPECT_EQ(row[0], 0xFF00FF00u); // window row 1 from line 8 down
    // RIGHT=1, WHP=2: window from pixel 32 to the right edge, all lines.
    writeReg(v, 18, 0x00);
    writeReg(v, 17, 0x82);
    v.renderLine(0, row);
    EXPECT_EQ(row[0], 0xFFFF0000u);  // plane A left of the window
    EXPECT_EQ(row[32], 0xFF00FF00u); // window from pixel 32
    // RIGHT=1, WHP=0: whole width is window.
    writeReg(v, 17, 0x80);
    v.renderLine(0, row);
    EXPECT_EQ(row[0], 0xFF00FF00u);
    // DOWN=1, WVP=0: whole height is window.
    writeReg(v, 17, 0x00);
    writeReg(v, 18, 0x80);
    v.renderLine(0, row);
    EXPECT_EQ(row[0], 0xFF00FF00u);
}

TEST(vdp_window_high_priority_above_high_sprite) {
    // The priority ladder interleaves the window with the sprites:
    // high-priority window tiles sit above high-priority sprites
    // (and low window above low sprites). Treating the window as
    // plane A let high sprites punch through HUD icons drawn with
    // the priority bit set.
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 15, 2);
    setCramAddress(v, 0x0002);
    v.writeData(0x000E); // entry 1 red
    setCramAddress(v, 0x0004);
    v.writeData(0x00E0); // entry 2 green
    setCramAddress(v, 0x0006);
    v.writeData(0x0E00); // entry 3 blue
    setVramAddress(v, 0x40);
    for (int i = 0; i < 16; ++i) v.writeData(0x2222); // tile 2 green
    setVramAddress(v, 0x60);
    for (int i = 0; i < 16; ++i) v.writeData(0x3333); // tile 3 blue (sprite)
    writeReg(v, 16, 0x01);
    writeReg(v, 3, 0x34);   // window at $D000
    writeReg(v, 5, 0x7C);   // sprite table at $F800
    writeReg(v, 17, 0x80);  // window over the whole width
    writeReg(v, 18, 0x00);
    writeReg(v, 1, 0x40);   // display on
    writeReg(v, 12, 0x01);  // H40
    // Window row 0, column 2 (pixels 16-23): high-priority tile 2.
    setVramAddress(v, 0xD004);
    v.writeData(0x8002);
    // Sprite 0: top at line 0 (Y raw 128), 1x1, high priority tile 3,
    // left at pixel 16 (X raw 144), end of the list.
    setVramAddress(v, 0xF800);
    v.writeData(128);
    v.writeData(0x0000);
    v.writeData(0x8003);
    v.writeData(144);

    u32 row[320]{};
    v.renderLine(0, row);
    EXPECT_EQ(row[16], 0xFF00FF00u); // window tile, not the sprite's blue
}

TEST(bus_z80_bus_status_bit) {
    // $A11100 bit 8 reads 1 while the Z80 owns the bus and 0 once the 68k
    // request has been granted. Returning a constant 0 broke 3 Ninjas
    // Kick Back: its HInt handler only runs the sound update when the
    // steady-state (released) bit reads 1. (Super Off Road / Shadow of
    // the Beast poll for nonzero after requesting and hang on this
    // polarity — documented known issue in COMPATIBILITY.md.)
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    bus.vdp().reset();
    EXPECT_EQ(bus.read16(0xA11100), 0x0100);
    EXPECT_EQ(bus.read8(0xA11100), 0x01);
    bus.write16(0xA11100, 0x0100); // request the bus
    EXPECT_EQ(bus.read16(0xA11100), 0x0000);
    EXPECT_EQ(bus.read8(0xA11100), 0x00);
    EXPECT_TRUE(bus.z80BusGranted());
    bus.write16(0xA11100, 0x0000); // release the bus
    EXPECT_EQ(bus.read16(0xA11100), 0x0100);
    EXPECT_FALSE(bus.z80BusGranted());
    // The low byte of the register is not the request control.
    bus.write8(0xA11101, 0x01);
    EXPECT_EQ(bus.read16(0xA11100), 0x0100);
    // The status read must not alias the version register at $A10001.
    EXPECT_EQ(bus.read8(0xA10001), 0x80);
}

TEST(vdp_hint_runs_blanked_and_reg10_reload_is_deferred) {
    // The H-counter keeps running with the display blanked (reg1 bit 6
    // off), and writing the reg10 reload value does not reset the running
    // counter: the new period applies at the next expiry. 3 Ninjas Kick
    // Back relies on both: its HInt handler writes reg10=$FF on entry and
    // expects the already-reloaded period to elapse once more (the
    // handler runs its sound update on the second HInt of the frame).
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 1, 0x00);   // display blanked
    writeReg(v, 10, 2);     // reload period 2
    writeReg(v, 0, 0x10);   // HInt enable (also loads the counter from reg10)
    v.beginLine(0);
    EXPECT_FALSE(v.takeHint());
    v.beginLine(1);
    EXPECT_FALSE(v.takeHint());
    v.beginLine(2);         // expiry: interrupt, counter reloads 2
    EXPECT_TRUE(v.takeHint());
    writeReg(v, 10, 0xFF);  // handler-style write; period 2 still running
    v.beginLine(3);
    EXPECT_FALSE(v.takeHint());
    v.beginLine(4);
    EXPECT_FALSE(v.takeHint());
    v.beginLine(5);         // next expiry on the old period, reloads $FF
    EXPECT_TRUE(v.takeHint());
    for (int line = 6; line <= 130; ++line) {
        v.beginLine(line);
        EXPECT_FALSE(v.takeHint());
    }
}

TEST(vdp_hint_counter_held_through_inactive_lines) {
    // On inactive (VBlank/border) lines the counter is reloaded from
    // register 10 on every line instead of decrementing (MacDonald;
    // BlastEM's model), so the first expiry of the next frame lands
    // at a stable active line. 3 Ninjas Kick Back arms reg10=$0D in
    // its VBlank handler and its HInt handler stores $FF on entry;
    // letting the counter run through VBlank drifted that first
    // expiry by the frame-length remainder every frame, blanking a
    // varying number of top lines (visible as stage scenery where
    // Kega Fusion shows the backdrop band above the HUD).
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 10, 13);
    writeReg(v, 0, 0x10); // HInt enable (also loads the counter)
    for (int line = 0; line < 13; ++line) {
        v.beginLine(line);
        EXPECT_FALSE(v.takeHint());
    }
    v.beginLine(13); // expiry on the armed $0D period
    EXPECT_TRUE(v.takeHint());
    writeReg(v, 10, 0xFF); // handler entry write, as in the game
    // Rest of the active picture: one more expiry on the loaded $0D
    // at line 27, then the $FF period runs without expiring.
    int hints = 0;
    for (int line = 14; line < 224; ++line) {
        v.beginLine(line);
        if (v.takeHint()) ++hints;
    }
    EXPECT_EQ(hints, 1);
    // Inactive lines: no expiry, and a VBlank-style write re-arms
    // the counter from the next inactive line on.
    v.beginLine(224);
    EXPECT_FALSE(v.takeHint());
    writeReg(v, 10, 13);
    for (int line = 225; line < 262; ++line) {
        v.beginLine(line);
        EXPECT_FALSE(v.takeHint());
    }
    // Next frame: first expiry at line 13 again.
    for (int line = 0; line < 13; ++line) {
        v.beginLine(line);
        EXPECT_FALSE(v.takeHint());
    }
    v.beginLine(13);
    EXPECT_TRUE(v.takeHint());
}

TEST(bus_vdp_byte_lanes) {
    // Mortal Kombat II's boot palette-sync loop polls the VBlank bit
    // with a byte test on the status low byte at $C00005 (BTST #3,
    // 1(A6)). The bus used to dispatch VDP byte reads on even
    // addresses only, returning 0 for the odd control lane, so the
    // loop never exited and the game hung on a black screen. Both
    // lanes of every port group must return their byte of the same
    // 16-bit register a word read returns.
    Rom rom;
    rom.data.assign(0x1000, 0);
    Bus bus;
    bus.init(&rom);
    Vdp& v = bus.vdp();
    v.reset();
    writeReg(v, 15, 2); // auto-increment per word access

    const u16 status = bus.read16(0xC00004);
    EXPECT_EQ(bus.read8(0xC00004), static_cast<u16>(status >> 8));
    EXPECT_EQ(bus.read8(0xC00005), static_cast<u16>(status & 0xFF));
    EXPECT_TRUE((bus.read8(0xC00005) & 0x08) != 0); // display-off/VBlank-side bit set at reset

    const u16 hv = bus.read16(0xC00008);
    EXPECT_EQ(bus.read8(0xC00008), static_cast<u16>(hv >> 8));
    EXPECT_EQ(bus.read8(0xC00009), static_cast<u16>(hv & 0xFF));

    setVramAddress(v, 0x1000);
    v.writeData(0x1234);
    // VRAM read setup (code 00), then the data port byte lanes.
    auto setVramRead = [&v](u16 addr) {
        v.writeControl(static_cast<u16>(addr & 0x3FFF));
        v.writeControl(static_cast<u16>((addr >> 14) & 3));
    };
    setVramRead(0x1000);
    EXPECT_EQ(bus.read8(0xC00000), static_cast<u16>(0x12));
    setVramRead(0x1000);
    EXPECT_EQ(bus.read8(0xC00001), static_cast<u16>(0x34));

    // Byte writes to the control port drive the addressed lane of the
    // control word: an even-address write presents the high byte, so
    // $8F at $C00004 is the register-write word $8F00 (reg 15 := 0),
    // not the address-set word $008F.
    bus.write8(0xC00004, 0x8F);
    EXPECT_EQ(v.registers()[15], 0);

    // Odd data-port byte writes land in the low byte of the word
    // (merged into the data latch, reset to 0 by the dummy write).
    writeReg(v, 15, 2);
    setVramAddress(v, 0x3000);
    v.writeData(0x0000);
    setVramAddress(v, 0x2000);
    bus.write8(0xC00001, 0xAB);
    EXPECT_EQ(v.peekVram(0x2000), 0x00);
    EXPECT_EQ(v.peekVram(0x2001), 0xAB);
}

TEST(bus_rom_bankswitching) {
    // Super Street Fighter II (5 MiB) bank-switches its top 1 MiB into
    // the 4 MiB window: 512 KB windows 1-7 are selected by byte writes
    // to $A130F3-$A130FF. The entry stub verifies this by summing
    // banks 8/9 through windows 6/7 and spins on a red fail screen
    // when the writes are dropped (the previous behaviour).
    Rom rom;
    rom.data.assign(0x500000, 0);
    rom.header.valid = true;
    rom.sha256 = std::string(64, '0');
    for (int bank = 0; bank < 10; ++bank)
        rom.data[bank * 0x80000] = static_cast<u8>(0xA0 + bank);
    Bus bus;
    bus.init(&rom);
    EXPECT_TRUE(bus.romBanking());
    // Identity mapping at reset.
    EXPECT_EQ(bus.read8(0x300000), static_cast<u16>(0xA6));
    EXPECT_EQ(bus.read8(0x380000), static_cast<u16>(0xA7));
    EXPECT_EQ(bus.read8(0x000000), static_cast<u16>(0xA0));
    // Map file banks 8/9 into windows 6/7, as the entry stub does.
    bus.write8(0xA130FD, 8);
    bus.write8(0xA130FF, 9);
    EXPECT_EQ(bus.read8(0x300000), static_cast<u16>(0xA8));
    EXPECT_EQ(bus.read8(0x380000), static_cast<u16>(0xA9));
    // Window 0 stays fixed; word accesses compose through the mapper.
    EXPECT_EQ(bus.read8(0x000000), static_cast<u16>(0xA0));
    rom.data[0x400002] = 0x5A;
    EXPECT_EQ(bus.read8(0x300002), static_cast<u16>(0x5A));
    EXPECT_EQ(bus.read16(0x300002), static_cast<u16>(0x5A00));

    // ROMs of 4 MiB or less ignore the bank registers entirely.
    Rom small;
    small.data.assign(0x100000, 0);
    small.header.valid = true;
    small.sha256 = std::string(64, '0');
    small.data[0x80000] = 0x77;
    Bus smallBus;
    smallBus.init(&small);
    EXPECT_FALSE(smallBus.romBanking());
    smallBus.write8(0xA130FF, 9);
    EXPECT_EQ(smallBus.read8(0x080000), static_cast<u16>(0x77));
}
