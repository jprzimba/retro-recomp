#include "test_framework.h"
#include "test_util.h"
#include "hardware/vdp/vdp.h"
#include <cstring>

using namespace md;

namespace {
void writeReg(Vdp& v, u8 reg, u8 value) {
    v.writeControl(static_cast<u16>(0x8000 | (reg << 8) | value));
}
void setVramAddress(Vdp& v, u16 addr) {
    v.writeControl(static_cast<u16>(0x4000 | (addr & 0x3FFF)));
    v.writeControl(static_cast<u16>((addr >> 14) & 3));
}
void setCramAddress(Vdp& v, u16 addr) {
    v.writeControl(static_cast<u16>(0xC000 | (addr & 0x3F)));
    v.writeControl(0x0000);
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
