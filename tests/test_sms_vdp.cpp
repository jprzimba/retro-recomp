#include "test_framework.h"
#include "core/mastersystem/hardware/vdp.h"

using namespace RetroRecomp;
using namespace RetroRecomp::mastersystem;

namespace {

void setAddress(SmsVdp &vdp, u16 address, u8 code) {
    vdp.writeControl(static_cast<u8>(address & 0xFF));
    vdp.writeControl(static_cast<u8>(((address >> 8) & 0x3F) | (code << 6)));
}

} // namespace

TEST(sms_vdp_vram_write_and_buffered_read) {
    SmsVdp vdp;
    vdp.reset();
    setAddress(vdp, 0x0100, 1); // VRAM write
    vdp.writeData(0xAB);
    vdp.writeData(0xCD);
    EXPECT_EQ(vdp.vram()[0x100], 0xABu);
    EXPECT_EQ(vdp.vram()[0x101], 0xCDu);

    // Setting a VRAM read address primes the buffer with that byte; the
    // following reads return the primed value and then the incremented ones.
    setAddress(vdp, 0x0100, 0);
    EXPECT_EQ(vdp.readData(), 0xABu);
    EXPECT_EQ(vdp.readData(), 0xCDu);
    EXPECT_EQ(vdp.readData(), 0x00u);
}

TEST(sms_vdp_cram_write_and_register_write) {
    SmsVdp vdp;
    vdp.reset();
    setAddress(vdp, 0x10, 3); // CRAM write
    vdp.writeData(0x3F); // white in the sprite palette
    EXPECT_EQ(vdp.cram()[0x10], 0x3Fu);
    // CRAM addresses wrap modulo 32.
    setAddress(vdp, 0x30, 3);
    vdp.writeData(0x15);
    EXPECT_EQ(vdp.cram()[0x10], 0x15u);

    setAddress(vdp, 0x0580, 2); // register 5 = 0x80
    EXPECT_EQ(vdp.registers()[5], 0x80u);
}

TEST(sms_vdp_frame_and_line_interrupt_flags) {
    SmsVdp vdp;
    vdp.reset();
    vdp.setPal(false);
    setAddress(vdp, 0x0180, 2); // R1 = 0x80 (display on, frame IRQ off)
    setAddress(vdp, 0x0000, 2); // R0 = 0
    setAddress(vdp, 0x0A05, 2); // R10 = 5

    EXPECT_FALSE(vdp.framePending());
    for (int i = 0; i < 193; ++i) { // lines 0..192: line 192 is the first VBlank line
        vdp.stepLine();
    }
    // Frame interrupt latch is set at the first VBlank line.
    EXPECT_TRUE(vdp.framePending());
    EXPECT_TRUE((vdp.statusByte() & 0x80) != 0);
    // Line counter underflowed during the active display.
    EXPECT_TRUE(vdp.linePending());
    EXPECT_TRUE((vdp.statusByte() & 0x40) != 0);

    // Reading the control port acknowledges/clears the flags.
    (void)vdp.readControl();
    EXPECT_FALSE(vdp.framePending());
    EXPECT_FALSE(vdp.linePending());
    EXPECT_TRUE((vdp.statusByte() & 0xC0) == 0);

    // With enables set, the INT line follows the pending flags.
    setAddress(vdp, 0x0120, 2); // R1 bit5 frame IRQ enable
    setAddress(vdp, 0x0010, 2); // R0 bit4 line IRQ enable
    EXPECT_FALSE(vdp.irqLine());
    for (int i = 0; i < 262; ++i) {
        vdp.stepLine();
    }
    EXPECT_TRUE(vdp.irqLine());
}

TEST(sms_vdp_vcounter_follows_documented_ranges) {
    SmsVdp vdp;
    vdp.reset();
    vdp.setPal(false);
    // NTSC 192-line mode: lines 0..218 count 00-DA, then the counter jumps
    // back to D5 and counts to FF during the lower border. stepLine() starts
    // the line, so the counter is sampled after it.
    for (int line = 0; line < 219; ++line) {
        vdp.stepLine();
        EXPECT_EQ(vdp.vCounter(), static_cast<u32>(line));
    }
    for (int line = 219; line < 262; ++line) {
        vdp.stepLine();
        EXPECT_EQ(vdp.vCounter(), static_cast<u32>(0xD5 + (line - 219)));
    }
    vdp.stepLine(); // wraps to line 0
    EXPECT_EQ(vdp.vCounter(), 0x00u);
}

TEST(sms_vdp_pattern_index_uses_sms1_mask_bits) {
    SmsVdp vdp;
    vdp.reset();
    setAddress(vdp, 0x02FF, 2); // name table $3800
    setAddress(vdp, 0x03FF, 2); // full mask for planes 0/1
    setAddress(vdp, 0x04FF, 2); // full mask for planes 2/3
    setAddress(vdp, 0x0140, 2); // display on
    setAddress(vdp, 0x0004, 2); // mode 4
    // Name table entry 0 = tile $100 (index bit 8 set).
    setAddress(vdp, 0x3800, 1);
    vdp.writeData(0x00);
    vdp.writeData(0x01);
    // Tile $100 plane 3, row 0 -> VRAM $2003. The mask model passes bit 8,
    // so this is the pattern actually fetched (a base+index model would
    // wrap to $0003 instead).
    setAddress(vdp, 0x2003, 1);
    vdp.writeData(0xFF);
    setAddress(vdp, 0x08, 3); // background palette colour 8 = white
    vdp.writeData(0x3F);
    for (int i = 0; i < 192; ++i) {
        vdp.stepLine();
    }
    EXPECT_EQ(vdp.framebuffer()[0], 0xFFFFFFFFu);
}

TEST(sms_vdp_name_table_mask_mirrors_rows) {
    SmsVdp vdp;
    vdp.reset();
    setAddress(vdp, 0x0200, 2); // R2 = 0: address bits 10-13 masked off
    setAddress(vdp, 0x03FF, 2);
    setAddress(vdp, 0x04FF, 2);
    setAddress(vdp, 0x0140, 2); // display on
    setAddress(vdp, 0x0004, 2); // mode 4
    // With R2 = 0 the name table masks down to address 0, so row 0's entry
    // lives at VRAM 0000h. Tile 1 row 0 is fully opaque.
    setAddress(vdp, 0x0000, 1);
    vdp.writeData(0x01);
    vdp.writeData(0x00);
    setAddress(vdp, 0x0020, 1);
    for (int i = 0; i < 4; ++i) {
        vdp.writeData(0xFF);
    }
    setAddress(vdp, 0x0F, 3);
    vdp.writeData(0x3F);
    for (int i = 0; i < 192; ++i) {
        vdp.stepLine();
    }
    // Row 0 and row 16 (line 128) both resolve to the same name-table entry
    // because R2 masks the row address bits.
    EXPECT_EQ(vdp.framebuffer()[0], 0xFFFFFFFFu);
    EXPECT_EQ(vdp.framebuffer()[static_cast<size_t>(128) * 256], 0xFFFFFFFFu);
}

TEST(sms_vdp_renders_sprite_with_priority) {
    SmsVdp vdp;
    vdp.reset();
    setAddress(vdp, 0x02FF, 2);
    setAddress(vdp, 0x03FF, 2);
    setAddress(vdp, 0x04FF, 2);
    setAddress(vdp, 0x05FF, 2); // SAT at $3F00
    setAddress(vdp, 0x06FF, 2); // sprite patterns at $2000
    setAddress(vdp, 0x0140, 2); // display on
    setAddress(vdp, 0x0004, 2); // mode 4
    // Sprite 0: Y=10h (drawn at line 11h), X=20h, tile 1.
    setAddress(vdp, 0x3F00, 1);
    vdp.writeData(0x10);
    setAddress(vdp, 0x3F80, 1);
    vdp.writeData(0x20);
    vdp.writeData(0x01);
    // Sprite pattern 1 row 0 = colour 15.
    setAddress(vdp, 0x2020, 1);
    for (int i = 0; i < 4; ++i) {
        vdp.writeData(0xFF);
    }
    // Sprite palette colour 15 = white.
    setAddress(vdp, 0x1F, 3);
    vdp.writeData(0x3F);
    for (int i = 0; i < 0x12; ++i) {
        vdp.stepLine();
    }
    const size_t row = static_cast<size_t>(0x11) * 256;
    EXPECT_EQ(vdp.framebuffer()[row + 0x20], 0xFFFFFFFFu);
    // One pixel left of the sprite stays background colour 0 (black).
    EXPECT_EQ(vdp.framebuffer()[row + 0x1F], 0xFF000000u);
}

TEST(sms_vdp_renders_background_tile) {
    SmsVdp vdp;
    vdp.reset();
    // Name table at 0x3800, patterns at 0x0000, sprite table at 0x3F00.
    setAddress(vdp, 0x02FF, 2);
    setAddress(vdp, 0x04FF, 2);
    setAddress(vdp, 0x05FF, 2);
    setAddress(vdp, 0x06FF, 2);
    setAddress(vdp, 0x0700, 2); // backdrop color index 0
    setAddress(vdp, 0x0140, 2); // R1 bit6 display enabled, no IRQs
    setAddress(vdp, 0x0004, 2); // mode 4, left column visible
    // Name table entry 0 = tile 1.
    setAddress(vdp, 0x3800, 1);
    vdp.writeData(0x01);
    vdp.writeData(0x00);
    // SMS1 pattern addressing masks the tile index: with R4=FFh the full
    // 9-bit index passes, so tile 1 row 0 is at $0020. All four bitplanes set
    // -> colour 15.
    setAddress(vdp, 0x0020, 1);
    for (int i = 0; i < 4; ++i) {
        vdp.writeData(0xFF);
    }
    // Background palette colour 15 = white.
    setAddress(vdp, 0x0F, 3);
    vdp.writeData(0x3F);
    for (int i = 0; i < 192; ++i) {
        vdp.stepLine();
    }
    EXPECT_EQ(vdp.framebuffer()[0], 0xFFFFFFFFu);
    EXPECT_EQ(vdp.framebuffer()[8], 0xFF000000u); // next tile has no pattern
}
