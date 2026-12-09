#include "test_framework.h"
#include "test_util.h"

using namespace md;

TEST(interp_moveq_addq_flags) {
    testutil::Env env;
    testutil::setCode(env.rom, 0x200, {0x70, 0x05, 0x56, 0x80, 0x4E, 0x75}); // MOVEQ #5,D0; ADDQ.L #3,D0; RTS
    auto block = env.build();
    testutil::runProgram(env);
    EXPECT_EQ(env.state.d[0], 8u);
    EXPECT_FALSE(env.state.flagZ);
    EXPECT_FALSE(env.state.flagN);
}

TEST(interp_sub_flags_and_branch) {
    testutil::Env env;
    testutil::setCode(env.rom, 0x200, {
        0x70, 0x01,             // MOVEQ #1,D0
        0x72, 0x02,             // MOVEQ #2,D1
        0x90, 0x41,             // SUB.W D1,D0 -> -1
        0x6A, 0x04,             // BPL.S +4 (not taken)
        0x70, 0x7F,             // MOVEQ #0x7F,D0
        0x4E, 0x75              // RTS
    });
    auto block = env.build();
    testutil::runProgram(env);
    EXPECT_EQ(env.state.d[0], 0x7Fu);
    EXPECT_FALSE(env.state.flagZ);
}

TEST(interp_dbcc_loop_and_memory) {
    testutil::Env env;
    // LEA $FF0000,A0 ; MOVEQ #3,D0 ; loop: MOVE.B D0,(A0)+ ; DBF D0,loop ; RTS
    testutil::setCode(env.rom, 0x200, {
        0x41, 0xF9, 0x00, 0xFF, 0x00, 0x00,
        0x70, 0x03,
        0x10, 0xC0,
        0x51, 0xC8, 0xFF, 0xFC,
        0x4E, 0x75
    });
    auto block = env.build();
    testutil::runProgram(env);
    EXPECT_EQ(env.bus.read8(0xFF0000), 3u);
    EXPECT_EQ(env.bus.read8(0xFF0001), 2u);
    EXPECT_EQ(env.bus.read8(0xFF0002), 1u);
    EXPECT_EQ(env.bus.read8(0xFF0003), 0u);
    EXPECT_EQ(env.state.a[0], 0xFF0004u);
}

TEST(interp_shift_and_bitops) {
    testutil::Env env;
    // MOVEQ #1,D0 ; LSL.L #4,D0 ; BSET #0,D0 ; BCLR #4,D0 ; RTS
    testutil::setCode(env.rom, 0x200, {
        0x70, 0x01,
        0xE9, 0x88,       // LSL.L #4,D0
        0x08, 0xC0, 0x00, 0x00, // BSET #0,D0 (static bit 0)
        0x08, 0x80, 0x00, 0x04, // BCLR #4,D0
        0x4E, 0x75
    });
    auto block = env.build();
    testutil::runProgram(env);
    EXPECT_EQ(env.state.d[0], 1u);
}

TEST(interp_movem_absolute_long_mask_order) {
    testutil::Env env;
    // RAM[$FF0100..] = two longs; MOVEM.L $FF0100,D0-D1 must load them.
    env.bus.write32(0xFF0100, 0x11111111);
    env.bus.write32(0xFF0104, 0x22222222);
    testutil::setCode(env.rom, 0x200, {
        0x4C, 0xF9, 0x00, 0x03, 0x00, 0xFF, 0x01, 0x00 // MOVEM.L $FF0100,D0-D1
    });
    auto block = env.build();
    ir::executeBlock(env.state, block);
    EXPECT_EQ(env.state.d[0], 0x11111111u);
    EXPECT_EQ(env.state.d[1], 0x22222222u);
}

TEST(interp_adda_long_and_ori_sr) {
    testutil::Env env;
    // MOVEA.L #$1000,A6 ; LEA $20,A0 ; ADDA.L A6,A0
    // MOVE.W #$2000,SR ; ORI.B #$10,CCR ; ORI.W #$0100,SR ; RTS
    testutil::setCode(env.rom, 0x200, {
        0x2C, 0x7C, 0x00, 0x00, 0x10, 0x00,
        0x41, 0xF8, 0x00, 0x20,
        0xD1, 0xCE,
        0x46, 0xFC, 0x20, 0x00,
        0x00, 0x3C, 0x00, 0x10,
        0x00, 0x7C, 0x01, 0x00,
        0x4E, 0x75
    });
    testutil::runProgram(env);
    EXPECT_EQ(env.state.a[0], 0x1020u);
    EXPECT_EQ(getSR(env.state) & 0x0700u, 0x0100u);
    EXPECT_EQ(env.state.flagX, 1u);
}

TEST(interp_movem_postincrement_sp_in_list_uses_incremented_address) {
    testutil::Env env;
    // MOVEM.L (A7)+,D0-D7/A0-A7. With the base register inside the mask the
    // hardware leaves the incremented address in A7, not the value read from
    // memory (the Shinobi III boss code relies on it to unwind its frame).
    testutil::setCode(env.rom, 0x200, {0x4C, 0xDF, 0xFF, 0xFF});
    auto block = env.build();
    ir::executeBlock(env.state, block);
    EXPECT_EQ(env.state.a[7], 0xFFFF40u);
}

TEST(interp_movem_roundtrip) {
    testutil::Env env;
    env.state.d[1] = 0x11111111;
    env.state.d[2] = 0x22222222;
    env.state.a[1] = 0x33333333;
    // MOVEM.L D1/D2/A1,-(A7) ; CLR.L D1 ; CLR.L D2 ; CLR.L A1 ; MOVEM.L (A7)+,D1/D2/A1
    testutil::setCode(env.rom, 0x200, {
        0x48, 0xE7, 0x60, 0x40,
        0x42, 0x81, 0x42, 0x82, 0x42, 0x89,
        0x4C, 0xDF, 0x02, 0x06
    });
    auto block = env.build();
    ir::executeBlock(env.state, block);
    EXPECT_EQ(env.state.d[1], 0x11111111u);
    EXPECT_EQ(env.state.d[2], 0x22222222u);
    EXPECT_EQ(env.state.a[1], 0x33333333u);
    EXPECT_EQ(env.state.a[7], 0xFFFF00u);
}
