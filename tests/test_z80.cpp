#include "test_framework.h"
#include "test_util.h"
#include "core/megadrive/hardware/z80/z80.h"

using namespace RetroRecomp;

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

TEST(z80_dd_ld_hl_indexed_keeps_ix) {
    // With a DD prefix, LD H,(IX+d) / LD L,(IX+d) / LD (IX+d),H must use the
    // real H/L registers; only the memory operand is (IX+d). (The generic
    // DD dispatch once redirected H/L to IXH/IXL even for these forms,
    // corrupting IX on every sequencer note fetch in Sonic 2's Z80 driver.)
    testutil::Env env;
    Z80 z;
    z.init(&env.bus);
    env.bus.setZ80(&z);
    const u8 program[] = {
        0xDD, 0x21, 0x00, 0x10,       // LD IX,$1000
        0xDD, 0x36, 0x05, 0xAB,       // LD (IX+5),$AB
        0xDD, 0x66, 0x05,             // LD H,(IX+5)   -> H = $AB, IX unchanged
        0x7C,                         // LD A,H
        0x32, 0x10, 0x10,             // LD ($1010),A
        0xDD, 0x6E, 0x05,             // LD L,(IX+5)   -> L = $AB
        0x7D,                         // LD A,L
        0x32, 0x11, 0x10,             // LD ($1011),A
        0xDD, 0x24,                   // INC IXH       -> IX = $1100
        0xDD, 0x7E, 0x05,             // LD A,(IX+5)   -> reads $1105 = $00
        0x32, 0x12, 0x10,             // LD ($1012),A
        0xDD, 0x25,                   // DEC IXH       -> IX = $1000
        0xDD, 0x74, 0x05,             // LD (IX+5),H   -> writes $AB (same)
        0x76                          // HALT
    };
    for (u16 i = 0; i < sizeof(program); ++i) env.bus.z80Write(i, program[i]);
    z.reset();
    z.run(600);
    EXPECT_TRUE(z.halted());
    EXPECT_EQ(env.bus.z80Read(0x1010), 0xABu); // H got the (IX+5) byte
    EXPECT_EQ(env.bus.z80Read(0x1011), 0xABu); // L got the (IX+5) byte
    EXPECT_EQ(env.bus.z80Read(0x1012), 0x00u); // IXH incremented then decremented back
    EXPECT_EQ(env.bus.z80Read(0x1005), 0xABu); // (IX+5) intact
    EXPECT_EQ(z.save().ix, 0x1000u);           // IX itself never clobbered
}

TEST(z80_dd_cb_bit_set_res_indexed) {
    // DD CB encoding is DD CB <displacement> <cb-op>: the displacement byte
    // precedes the CB opcode. (The decoder once fetched the displacement as
    // the CB opcode, so every BIT/RES/SET (IX+d) in Sonic 2's sequencer ran
    // as RLC on a stale address and desynchronised the instruction stream.)
    testutil::Env env;
    Z80 z;
    z.init(&env.bus);
    env.bus.setZ80(&z);
    const u8 program[] = {
        0xDD, 0x21, 0x00, 0x10,       // LD IX,$1000
        0xDD, 0x36, 0x00, 0x80,       // LD (IX+0),$80
        0xDD, 0xCB, 0x00, 0x7E,       // BIT 7,(IX+0) -> set, Z=0
        0x20, 0x04,                   // JR NZ,+4 (skip fail store)
        0x3E, 0xEE,                   // LD A,$EE (fail)
        0x18, 0x03,                   // JR +3
        0x3E, 0x01,                   // LD A,$01
        0x32, 0x00, 0x11,             // LD ($1100),A
        0xDD, 0xCB, 0x00, 0x46,       // BIT 0,(IX+0) -> clear, Z=1
        0x28, 0x04,                   // JR Z,+4
        0x3E, 0xEE,
        0x18, 0x03,
        0x3E, 0x02,                   // LD A,$02
        0x32, 0x01, 0x11,             // LD ($1101),A
        0xDD, 0xCB, 0x00, 0xCE,       // SET 1,(IX+0) -> $82
        0xDD, 0xCB, 0x00, 0xBE,       // RES 7,(IX+0) -> $02
        0xDD, 0x7E, 0x00,             // LD A,(IX+0)
        0x32, 0x02, 0x11,             // LD ($1102),A
        0x76                          // HALT
    };
    for (u16 i = 0; i < sizeof(program); ++i) env.bus.z80Write(i, program[i]);
    z.reset();
    z.run(800);
    EXPECT_TRUE(z.halted());
    EXPECT_EQ(env.bus.z80Read(0x1100), 0x01u);
    EXPECT_EQ(env.bus.z80Read(0x1101), 0x02u);
    EXPECT_EQ(env.bus.z80Read(0x1102), 0x02u);
    EXPECT_EQ(env.bus.z80Read(0x1000), 0x02u);
}

TEST(z80_ld_indirect_hl_ix_little_endian) {
    // LD (nn),HL / LD HL,(nn) and the DD IX forms store the low byte first.
    // (The HL pair once used big-endian on both sides and the IX store used
    // big-endian against a little-endian load, swapping pointer bytes.)
    testutil::Env env;
    Z80 z;
    z.init(&env.bus);
    env.bus.setZ80(&z);
    const u8 program[] = {
        0x21, 0x34, 0x12,             // LD HL,$1234
        0x22, 0x00, 0x14,             // LD ($1400),HL
        0x21, 0x00, 0x00,             // LD HL,$0000
        0x2A, 0x00, 0x14,             // LD HL,($1400)
        0x7C,                         // LD A,H
        0x32, 0x00, 0x15,             // LD ($1500),A
        0x7D,                         // LD A,L
        0x32, 0x01, 0x15,             // LD ($1501),A
        0xDD, 0x21, 0x78, 0x56,       // LD IX,$5678
        0xDD, 0x22, 0x02, 0x14,       // LD ($1402),IX
        0xDD, 0x21, 0x00, 0x00,       // LD IX,$0000
        0xDD, 0x2A, 0x02, 0x14,       // LD IX,($1402)
        0xDD, 0x7C,                   // LD A,IXH
        0x32, 0x02, 0x15,             // LD ($1502),A
        0xDD, 0x7D,                   // LD A,IXL
        0x32, 0x03, 0x15,             // LD ($1503),A
        0x76                          // HALT
    };
    for (u16 i = 0; i < sizeof(program); ++i) env.bus.z80Write(i, program[i]);
    z.reset();
    z.run(800);
    EXPECT_TRUE(z.halted());
    EXPECT_EQ(env.bus.z80Read(0x1400), 0x34u); // low byte first
    EXPECT_EQ(env.bus.z80Read(0x1401), 0x12u);
    EXPECT_EQ(env.bus.z80Read(0x1402), 0x78u);
    EXPECT_EQ(env.bus.z80Read(0x1403), 0x56u);
    EXPECT_EQ(env.bus.z80Read(0x1500), 0x12u);
    EXPECT_EQ(env.bus.z80Read(0x1501), 0x34u);
    EXPECT_EQ(env.bus.z80Read(0x1502), 0x56u);
    EXPECT_EQ(env.bus.z80Read(0x1503), 0x78u);
}
