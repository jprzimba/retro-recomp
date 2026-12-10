#include "test_framework.h"
#include "test_util.h"
#include "hardware/z80/z80.h"

using namespace md;

TEST(z80_basic_arithmetic_memory) {
    testutil::Env env;
    Z80 z;
    z.init(&env.bus);
    env.bus.setZ80(&z);
    // LD A,$12 ; LD ($1000),A ; LD B,$20 ; INC B ; LD A,B ; HALT
    const u8 program[] = {0x3E, 0x12, 0x32, 0x00, 0x10, 0x06, 0x20, 0x04, 0x78, 0x76};
    for (u16 i = 0; i < sizeof(program); ++i) env.bus.z80Write(i, program[i]);
    z.reset();
    z.run(200);
    EXPECT_TRUE(z.halted());
    EXPECT_EQ(env.bus.z80Read(0x1000), 0x12);
    EXPECT_EQ(z.a(), 0x21);
}

TEST(z80_bank_register_maps_rom_window) {
    testutil::Env env(0x40000);
    env.rom.data[0x0000] = 0x11;
    env.rom.data[0x8000] = 0x22;
    env.rom.data[0x18000] = 0xAB;
    env.rom.data[0x18001] = 0xCD;

    // Bank 3 (0x18000): the shift register takes address bits A15..A23 LSB
    // first, one bit per write to $A06000 / $6000.
    const u8 bits[9] = {1, 1, 0, 0, 0, 0, 0, 0, 0};
    for (int i = 0; i < 9; ++i) env.bus.write8(0xA06000, bits[i]);
    EXPECT_EQ(env.bus.z80Bank(), 0x18000u);
    EXPECT_EQ(env.bus.z80Read(0x8000), 0xAB);
    EXPECT_EQ(env.bus.z80Read(0x8001), 0xCD);

    // The Z80 can also program the same register through its own $6000 port.
    for (int i = 0; i < 9; ++i) env.bus.z80Write(0x6000, 0);
    EXPECT_EQ(env.bus.z80Bank(), 0u);
    EXPECT_EQ(env.bus.z80Read(0x8000), 0x11);
}

TEST(z80_flags_and_ldir) {
    testutil::Env env;
    Z80 z;
    z.init(&env.bus);
    env.bus.setZ80(&z);
    // LD HL,$1000 ; LD DE,$1800 ; LD BC,4 ; LDIR ; XOR A ; HALT
    const u8 program[] = {
        0x21, 0x00, 0x10,
        0x11, 0x00, 0x18,
        0x01, 0x04, 0x00,
        0xED, 0xB0,
        0xAF,
        0x76
    };
    for (u16 i = 0; i < sizeof(program); ++i) env.bus.z80Write(i, program[i]);
    for (u8 i = 0; i < 4; ++i) env.bus.z80Write(0x1000 + i, static_cast<u8>(0xA0 + i));
    z.reset();
    z.run(500);
    EXPECT_TRUE(z.halted());
    for (u8 i = 0; i < 4; ++i) EXPECT_EQ(env.bus.z80Read(0x1800 + i), 0xA0 + i);
    EXPECT_TRUE((z.f() & 0x40) != 0); // Z set by XOR A
}

TEST(z80_call_return) {
    testutil::Env env;
    Z80 z;
    z.init(&env.bus);
    env.bus.setZ80(&z);
    // CALL $0006 ; HALT ; NOP ; LD A,$5A ; RET
    const u8 program[] = {0xCD, 0x06, 0x00, 0x76, 0x00, 0x00, 0x3E, 0x5A, 0xC9};
    for (u16 i = 0; i < sizeof(program); ++i) env.bus.z80Write(i, program[i]);
    z.reset();
    z.setSP(0x1FF0);
    z.run(300);
    EXPECT_EQ(z.a(), 0x5Au);
    EXPECT_TRUE(z.halted());
}

TEST(z80_inc_dec_register_pairs) {
    // INC/DEC BC/DE/HL must operate on the low byte with carry/borrow into
    // the high byte. (The Z80 INC/DEC pair cases once had the bytes swapped,
    // which made the Sonic 1 DAC streaming loop step its sample pointer by
    // $100 per byte and play noise instead of the SEGA voice.)
    testutil::Env env;
    Z80 z;
    z.init(&env.bus);
    env.bus.setZ80(&z);
    const u8 program[] = {
        0x01, 0xFF, 0x12,       // LD BC,$12FF
        0x03,                   // INC BC -> $1300
        0x78,                   // LD A,B
        0x32, 0x00, 0x10,       // LD ($1000),A = $13
        0x79,                   // LD A,C
        0x32, 0x01, 0x10,       // LD ($1001),A = $00
        0x11, 0xFF, 0x34,       // LD DE,$34FF
        0x13,                   // INC DE -> $3500
        0x7A,                   // LD A,D
        0x32, 0x02, 0x10,       // LD ($1002),A = $35
        0x7B,                   // LD A,E
        0x32, 0x03, 0x10,       // LD ($1003),A = $00
        0x21, 0x00, 0x56,       // LD HL,$5600
        0x2B,                   // DEC HL -> $55FF
        0x7C,                   // LD A,H
        0x32, 0x04, 0x10,       // LD ($1004),A = $55
        0x7D,                   // LD A,L
        0x32, 0x05, 0x10,       // LD ($1005),A = $FF
        0x11, 0x00, 0x00,       // LD DE,$0000
        0x1B,                   // DEC DE -> $FFFF
        0x7A,                   // LD A,D
        0x32, 0x06, 0x10,       // LD ($1006),A = $FF
        0x7B,                   // LD A,E
        0x32, 0x07, 0x10,       // LD ($1007),A = $FF
        0x01, 0x00, 0x07,       // LD BC,$0700
        0x0B,                   // DEC BC -> $06FF
        0x78,                   // LD A,B
        0x32, 0x08, 0x10,       // LD ($1008),A = $06
        0x79,                   // LD A,C
        0x32, 0x09, 0x10,       // LD ($1009),A = $FF
        0x76                    // HALT
    };
    for (u16 i = 0; i < sizeof(program); ++i) env.bus.z80Write(i, program[i]);
    z.reset();
    z.run(600);
    EXPECT_TRUE(z.halted());
    EXPECT_EQ(env.bus.z80Read(0x1000), 0x13u);
    EXPECT_EQ(env.bus.z80Read(0x1001), 0x00u);
    EXPECT_EQ(env.bus.z80Read(0x1002), 0x35u);
    EXPECT_EQ(env.bus.z80Read(0x1003), 0x00u);
    EXPECT_EQ(env.bus.z80Read(0x1004), 0x55u);
    EXPECT_EQ(env.bus.z80Read(0x1005), 0xFFu);
    EXPECT_EQ(env.bus.z80Read(0x1006), 0xFFu);
    EXPECT_EQ(env.bus.z80Read(0x1007), 0xFFu);
    EXPECT_EQ(env.bus.z80Read(0x1008), 0x06u);
    EXPECT_EQ(env.bus.z80Read(0x1009), 0xFFu);
}
