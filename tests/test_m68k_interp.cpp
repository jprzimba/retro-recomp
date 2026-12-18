#include "test_framework.h"
#include "test_util.h"

using namespace RetroRecomp;

TEST(interp_moveq_addq_flags) {
    testutil::Env env;
    testutil::setCode(env.rom, 0x200, {0x70, 0x05, 0x56, 0x80, 0x4E, 0x75}); // MOVEQ #5,D0; ADDQ.L #3,D0; RTS
    auto block = env.build();
    testutil::runProgram(env);
    EXPECT_EQ(env.state.d[0], 8u);
    EXPECT_FALSE(env.state.flagZ);
    EXPECT_FALSE(env.state.flagN);
}

TEST(interp_loop_head_not_constant_folded) {
    // The constant tracker must reset at a mid-block loop head:
    // folding ADDQ inside the loop using the pre-loop constant
    // (D0=0) would pin D0 at 1 forever (Power Monger's name-entry
    // tile write folded the same way under JIT).
    testutil::Env env;
    testutil::setCode(env.rom, 0x200, {
        0x70, 0x00,                         // MOVEQ #0,D0
        0x52, 0x80,                         // loop: ADDQ.L #1,D0
        0x0C, 0x80, 0x00, 0x00, 0x00, 0x03, // CMPI.L #3,D0
        0x66, 0xF6,                         // BNE.S loop (-10)
        0x4E, 0x75                          // RTS
    });
    testutil::runProgram(env);
    EXPECT_EQ(env.state.d[0], 3u);
}

TEST(usp_ssp_swap_on_mode_change) {
    // The 68000 aliases A7: SSP in supervisor mode, USP in user
    // mode. Nakajima Satoru F1 Grand Prix's user-mode tasks yield
    // with TRAP #0 and the handler RTS-returns on the supervisor
    // stack; with a single merged stack it popped the wait count
    // as a return address and derailed at frame 19.
    testutil::Env env;
    auto& s = env.state;
    const u32 ssp = s.a[7];
    const u32 usp = 0x00FF8100;
    // TRAP #0 vector (32) -> handler at $400.
    testutil::setCode(env.rom, 32 * 4, {0x00, 0x00, 0x04, 0x00});
    s.a[0] = usp;
    m68k_move_usp(&s, 0, true);
    EXPECT_EQ(s.usp, usp);
    // Dispatcher pushes a user-mode frame on the SSP and RTEs into the task.
    m68k_push32(s, 0x300);
    m68k_push16(s, 0x0500);
    m68k_rte(&s);
    EXPECT_EQ(s.pc, 0x300u);
    EXPECT_EQ(s.a[7], usp);   // active SP is the USP in user mode
    EXPECT_EQ(s.usp, ssp);    // SSP inactive, frame fully consumed
    // A user-mode push lands on the USP stack only.
    m68k_push32(s, 0xDEADBEEF);
    EXPECT_EQ(m68k_read32(s, usp - 4), 0xDEADBEEFu);
    EXPECT_EQ(s.a[7], usp - 4);
    // TRAP #0 switches to the SSP and stacks SR/PC there; USP preserved.
    s.pc = 0xABCE;
    m68k_trap(&s, 0);
    EXPECT_EQ(s.pc, 0x400u);
    EXPECT_EQ(s.a[7], ssp - 6);
    EXPECT_EQ(s.usp, usp - 4);
    EXPECT_EQ(m68k_read16(s, s.a[7]), 0x0500u);
    EXPECT_EQ(m68k_read32(s, s.a[7] + 2), 0xABCEu);
    // RTE back to user mode swaps the stacks again.
    m68k_rte(&s);
    EXPECT_EQ(s.pc, 0xABCEu);
    EXPECT_EQ(s.a[7], usp - 4);
    EXPECT_EQ(s.usp, ssp);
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

TEST(interp_movem_word_load_sign_extends_data_registers) {
    // The original 68000 sign-extends MOVEM.W loads into Dn (68010+ preserves
    // the high word). Golden Axe's player-select setup saves a $FFFFC1A0
    // pointer in D5 with MOVEM.W, zeroes D5, and restores it expecting the
    // sign extension; preserving the high word pointed the object at ROM
    // $00C1A0 and hid Tyris and Gilius on the select screen.
    testutil::Env env;
    testutil::setCode(env.rom, 0x200, {
        0x2A, 0x3C, 0xFF, 0xFF, 0xC1, 0xA0, // MOVE.L #$FFFFC1A0,D5
        0x2C, 0x3C, 0x12, 0x34, 0x56, 0x78, // MOVE.L #$12345678,D6
        0x48, 0xA7, 0x06, 0x00,             // MOVEM.W D5/D6,-(A7)
        0x7A, 0x00,                         // MOVEQ #0,D5
        0x7E, 0x00,                         // MOVEQ #0,D6
        0x4C, 0x9F, 0x00, 0x60,             // MOVEM.W (A7)+,D5/D6
        0x4E, 0x75                          // RTS
    });
    auto block = env.build();
    ir::executeBlock(env.state, block);
    EXPECT_EQ(env.state.d[5], 0xFFFFC1A0u);
    EXPECT_EQ(env.state.d[6], 0x00005678u);
}

TEST(interp_cmp_bhi_unsigned) {
    // CMP.W D2,D1 computes D1-D2; BHI is taken iff D1 > D2 unsigned.
    // Sonic the Hedgehog's palette fade-in relies on this exact sense.
    struct Case { u16 d1, d2, expect; };
    const Case cases[] = {
        {0x0C40, 0x0E80, 0}, // D1 < D2: not taken
        {0x0EE0, 0x0E80, 1}, // D1 > D2: taken
        {0x0E80, 0x0E80, 0}, // equal: not taken (Z set)
        {0x0200, 0x0E80, 0}, // D1 < D2: not taken
        {0xFF00, 0x0E80, 1}, // unsigned above despite sign bit
    };
    for (const Case& c : cases) {
        testutil::Env env;
        env.state.d[1] = c.d1;
        env.state.d[2] = c.d2;
        testutil::setCode(env.rom, 0x200, {
            0xB2, 0x42,             // CMP.W D2,D1
            0x62, 0x04,             // BHI.S +4
            0x70, 0x00,             // MOVEQ #0,D0
            0x60, 0x02,             // BRA.S +2
            0x70, 0x01,             // MOVEQ #1,D0
            0x4E, 0x75              // RTS
        });
        testutil::runProgram(env);
        EXPECT_EQ(env.state.d[0], static_cast<u32>(c.expect));
    }
}

TEST(interp_palette_fade_step_converges) {
    // The exact fade-step subroutine of Sonic the Hedgehog at $001E1E:
    // increments current toward target channel-by-channel (B +$0200,
    // G +$0020, R +2) using unsigned CMP/BHI. Starting from black it must
    // reach every target word within 21 steps.
    testutil::Env env;
    const u16 targets[] = {0x0E80, 0x0000, 0x0608, 0x082A, 0x0A4C, 0x0C6E, 0x0EEE, 0x0AAE,
                           0x066C, 0x022A, 0x08EA, 0x046A, 0x00EE, 0x0088, 0x0044, 0x000E};
    for (int i = 0; i < 16; ++i) {
        env.bus.write16(0xFF1000 + 2 * i, 0x0000);
        env.bus.write16(0xFF1100 + 2 * i, targets[i]);
    }
    // The step subroutine is inlined (its RTS exits become BRA to the DBF)
    // because the test harness stops at the first RTS block.
    testutil::setCode(env.rom, 0x200, {
        0x7A, 0x1F,                         // MOVEQ #31,D5 (outer steps)
        // outer ($202):
        0x41, 0xF9, 0x00, 0xFF, 0x10, 0x00, // LEA $FF1000,A0
        0x43, 0xF9, 0x00, 0xFF, 0x11, 0x00, // LEA $FF1100,A1
        0x70, 0x0F,                         // MOVEQ #15,D0
        // inner ($210): fade step, verbatim from $001E1E with RTS -> BRA $DBF
        0x34, 0x19, 0x36, 0x10, 0xB6, 0x42, 0x67, 0x20, 0x32, 0x03, 0x06, 0x41,
        0x02, 0x00, 0xB2, 0x42, 0x62, 0x04, 0x30, 0xC1, 0x60, 0x14, 0x32, 0x03,
        0x06, 0x41, 0x00, 0x20, 0xB2, 0x42, 0x62, 0x04, 0x30, 0xC1, 0x60, 0x06,
        0x54, 0x58, 0x60, 0x02, 0x54, 0x48,
        0x51, 0xC8, 0xFF, 0xD4,             // DBF D0,inner
        0x51, 0xCD, 0xFF, 0xC2,             // DBF D5,outer
        0x4E, 0x75                          // RTS
    });
    testutil::runProgram(env);
    for (int i = 0; i < 16; ++i)
        EXPECT_EQ(env.bus.read16(0xFF1000 + 2 * i), targets[i]);
}
