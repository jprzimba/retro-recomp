#include "test_framework.h"
#include "test_util.h"
#include "core/megadrive/recompiler/jit.h"
#include "core/megadrive/recompiler/x64/codegen.h"
#include "core/megadrive/runtime/machine.h"
#include <windows.h>
#include <cstring>
#include <vector>

using namespace RetroRecomp;

namespace {
struct JitTest {
    testutil::Env jitEnv;
    testutil::Env intEnv;
    ir::Block block;
    void* code = nullptr;

    explicit JitTest(std::initializer_list<u8> bytes) {
        testutil::setCode(jitEnv.rom, 0x200, bytes);
        testutil::setCode(intEnv.rom, 0x200, bytes);
        block = jitEnv.build();
        auto gen = x64::generate(block);
        if (!gen.ok) throw std::runtime_error("codegen failed");
        code = VirtualAlloc(nullptr, 64 * 1024, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!code) throw std::runtime_error("VirtualAlloc failed");
        std::memcpy(code, gen.code.data(), gen.code.size());
        FlushInstructionCache(GetCurrentProcess(), code, gen.code.size());
    }
    ~JitTest() { if (code) VirtualFree(code, 0, MEM_RELEASE); }

    void run() {
        using Fn = void (*)(M68KState*);
        reinterpret_cast<Fn>(code)(&jitEnv.state);
        ir::executeBlock(intEnv.state, block);
        EXPECT_EQ(jitEnv.state.pc, intEnv.state.pc);
        EXPECT_EQ(getSR(jitEnv.state), getSR(intEnv.state));
        for (int i = 0; i < 8; ++i) {
            EXPECT_EQ(jitEnv.state.d[i], intEnv.state.d[i]);
            EXPECT_EQ(jitEnv.state.a[i], intEnv.state.a[i]);
        }
    }
};
} // namespace

TEST(interp_and_jit_hv_read_agree_inside_block) {
    // A block that reads the VDP HV counter ($C00008) must observe the same
    // cycle position in the JIT and the reference interpreter. EA Hockey's
    // live match seeds its RNG this way ($00E1E8 stores HV to $DAE0); the
    // interpreter used to charge block cycles after executeBlock while the
    // generated code charges them in the block prologue, so the RNG seed
    // (RAM $DAE0/$DAE2) diverged and the two engines played different
    // matches from frame 3600 on.
    std::vector<u8> data(0x8000, 0);
    auto put32 = [&](u32 at, u32 v) {
        data[at] = static_cast<u8>(v >> 24);
        data[at + 1] = static_cast<u8>(v >> 16);
        data[at + 2] = static_cast<u8>(v >> 8);
        data[at + 3] = static_cast<u8>(v);
    };
    put32(0x00, 0x00FFFF00); // initial stack pointer
    put32(0x04, 0x00000200); // reset PC
    const char sig[] = "SEGA MEGA DRIVE ";
    std::memcpy(data.data() + 0x100, sig, 16);
    data[0x1F0] = 'U';
    const u8 code[] = {
        0x33, 0xF9, 0x00, 0xC0, 0x00, 0x08, 0x00, 0xFF, 0x00, 0x00, // MOVE.W $C00008,$FF0000
        0x33, 0xF9, 0x00, 0xC0, 0x00, 0x08, 0x00, 0xFF, 0x00, 0x02, // MOVE.W $C00008,$FF0002
        0x4E, 0x72, 0x27, 0x00                                    // STOP #$2700
    };
    std::memcpy(data.data() + 0x200, code, sizeof(code));

    auto runOneFrame = [&](bool interpreted) -> u32 {
        Machine m;
        std::string err;
        if (!m.loadRomFromMemory(data, "hv_read_test", err)) throw std::runtime_error(err);
        m.setInterpreted(interpreted);
        if (!m.start(err)) throw std::runtime_error(err);
        InputState in{};
        m.runFrame(in);
        return (static_cast<u32>(m.bus().read16(0xFF0000)) << 16) |
               m.bus().read16(0xFF0002);
    };
    const u32 jit = runOneFrame(false);
    const u32 interp = runOneFrame(true);
    EXPECT_EQ(jit, interp);
    EXPECT_TRUE(jit != 0); // the HV counter was actually sampled
}

TEST(jit_arithmetic_and_flags) {
    JitTest t({
        0x70, 0x05,             // MOVEQ #5,D0
        0x72, 0x0A,             // MOVEQ #10,D1
        0xD0, 0x41,             // ADD.W D1,D0
        0x90, 0x41,             // SUB.W D1,D0
        0xC0, 0x41,             // AND.W D1,D0
        0x80, 0x41,             // OR.W D1,D0
        0xB1, 0x41,             // EOR.W D1,D0
        0x4E, 0x75
    });
    t.run();
}

TEST(jit_shift_rotate_bitops) {
    JitTest t({
        0x70, 0x01,             // MOVEQ #1,D0
        0xE9, 0x88,             // LSL.L #4,D0
        0xE2, 0x88,             // LSR.L #1,D0
        0xE3, 0x88,             // ASL.L #1,D0
        0xE0, 0x88,             // ASR.L #1,D0
        0xE9, 0xC8,             // ROXL.L #4,D0
        0x08, 0xC0, 0x00, 0x03, // BSET #3,D0
        0x08, 0x80, 0x00, 0x01, // BCLR #1,D0
        0x4E, 0x75
    });
    t.run();
}

TEST(jit_tas_sets_bit7_and_flags) {
    // TAS.B (A0) twice (0x00 -> 0x80 with Z set, then 0x80 -> 0x80
    // with N set) plus TAS.B D0. The decoder used to reject every
    // TAS as an invalid unary size (caught by the TST catch-all),
    // which reboot-looped Caesar's Palace at boot; JIT and the IR
    // interpreter must agree on the stored byte and on N/Z/V/C.
    JitTest t({
        0x41, 0xF9, 0x00, 0xFF, 0x00, 0x00, // LEA $FF0000,A0
        0x70, 0x00,                         // MOVEQ #0,D0
        0x10, 0x80,                         // MOVE.B D0,(A0)
        0x4A, 0xD0,                         // TAS.B (A0)
        0x4A, 0xD0,                         // TAS.B (A0)
        0x4A, 0xC0,                         // TAS.B D0
        0x4E, 0x75
    });
    t.run();
    EXPECT_EQ(t.jitEnv.bus.read8(0xFF0000), 0x80u);
    EXPECT_EQ(t.intEnv.bus.read8(0xFF0000), 0x80u);
    EXPECT_EQ(t.jitEnv.state.d[0] & 0xFFu, 0x80u);
    EXPECT_TRUE(t.jitEnv.state.flagZ);
    EXPECT_FALSE(t.jitEnv.state.flagN);
    EXPECT_FALSE(t.jitEnv.state.flagV);
    EXPECT_FALSE(t.jitEnv.state.flagC);
}

TEST(jit_not_byte_flags_materialize_from_result) {
    // NOT.B D1 with D1 = $123456FF: the byte NOT yields $00, so Z must
    // be set and BEQ taken. x86 NOT does not affect the host flags, so
    // the JIT must TEST the result before materializing N/Z (Normy's
    // Beach Babe-O-Rama derailed at boot on exactly this sequence:
    // CLR.B -> NOT.B -> BEQ took the fallthrough in the JIT only).
    JitTest t({
        0x22, 0x3C, 0x12, 0x34, 0x56, 0xFF, // MOVE.L #$123456FF,D1
        0x46, 0x01,                         // NOT.B D1
        0x67, 0x04,                         // BEQ.S +4 (-> MOVEQ #0,D0)
        0x70, 0x01,                         // MOVEQ #1,D0 (wrong path)
        0x60, 0x02,                         // BRA.S +2 (-> RTS)
        0x70, 0x00,                         // MOVEQ #0,D0 (right path)
        0x4E, 0x75
    });
    t.run();
    EXPECT_EQ(t.jitEnv.state.d[0], 0u);
    EXPECT_EQ(t.jitEnv.state.d[1] & 0xFFu, 0u);
    EXPECT_TRUE(t.jitEnv.state.flagZ);
    EXPECT_FALSE(t.jitEnv.state.flagN);
}

TEST(jit_stop_wakes_on_pending_interrupt) {
    // STOP suspends the CPU until an interrupt arrives. The dispatcher
    // must deliver the pending interrupt before honouring `stopped`:
    // the frame loop has already consumed the VDP pending flag when it
    // passes the level in, so returning on `stopped` first dropped the
    // interrupt forever and parked Super Off Road / Shadow of the Beast
    // / Slaughter Sport / HardBall '95 at boot.
    testutil::Env env;
    // Exception vector 30 (offset 0x78) -> handler at $300.
    env.rom.data[0x78] = 0x00; env.rom.data[0x79] = 0x00;
    env.rom.data[0x7A] = 0x03; env.rom.data[0x7B] = 0x00;
    testutil::setCode(env.rom, 0x200, {
        0x4E, 0x72, 0x20, 0x00, // STOP #$2000
        0x70, 0x01,             // MOVEQ #1,D0
        0x60, 0xFE              // BRA.S $206 (self-loop)
    });
    testutil::setCode(env.rom, 0x300, {
        0x72, 0x07,             // MOVEQ #7,D1
        0x4E, 0x73              // RTE
    });
    Jit jit;
    jit.init(&env.rom, &env.state);
    EXPECT_TRUE(jit.run(2000, 0, 0));
    EXPECT_TRUE(env.state.stopped);
    EXPECT_TRUE(jit.run(env.state.cycles + 2000, 6, 30));
    EXPECT_EQ(env.state.d[1], 7u); // interrupt handler ran (vector taken)
    EXPECT_EQ(env.state.d[0], 1u); // execution resumed after STOP
}

TEST(jit_vector_pc_masked_to_24bit) {
    // Tecmo Super Hockey stores the vector number in the top byte of
    // every vector-table entry (vector 30 = $1E000802) and relies on
    // the 24-bit bus truncating the handler address to $000802.
    // Unmasked, $1E000802 misses the ROM image, block building fails,
    // and the guest loops on vector 4 forever at boot (black screen,
    // VDP frame frozen). Exceptions, interrupts and JIT block entry
    // must all canonicalize the fetched PC to 24 bits.
    testutil::Env env;
    env.rom.data[0x78] = 0x1E; env.rom.data[0x79] = 0x00; // vector 30 -> $1E000300
    env.rom.data[0x7A] = 0x03; env.rom.data[0x7B] = 0x00;
    env.rom.data[16] = 0x04; env.rom.data[17] = 0x00;     // vector 4 -> $04000380
    env.rom.data[18] = 0x03; env.rom.data[19] = 0x80;
    env.state.sr = 0x2000; // supervisor, interrupt mask 0
    EXPECT_TRUE(m68k_take_interrupt(env.state, 6, 30));
    EXPECT_EQ(env.state.pc, 0x300u);
    m68k_take_exception(env.state, 4);
    EXPECT_EQ(env.state.pc, 0x380u);

    testutil::setCode(env.rom, 0x300, {
        0x72, 0x07, // MOVEQ #7,D1
        0x4E, 0x73  // RTE
    });
    Jit jit;
    jit.init(&env.rom, &env.state);
    CompiledBlock* blk = jit.get(0x1E000300u);
    EXPECT_TRUE(blk != nullptr);
    if (blk) EXPECT_EQ(blk->start, 0x300u);
}

TEST(jit_add_long_memory_postincrement_steps_by_four) {
    // ADD.L D2,(A5)+ decoded with size 3 (instead of 4), so the IR
    // post-increment step was 3 bytes. EA's football engine builds its
    // VDP transfer queue with this exact idiom (MOVE.L #base,(A5);
    // ADD.L Dn,(A5)+; MOVE.W len,(A5)+; MOVE.W dst,(A5)+): the queue
    // pointer drifted one byte per entry and the VBlank drainer DMA'd
    // zeroed descriptors (Madden '94/'95/'96, Bill Walsh '95/'96).
    JitTest t({
        0x2A, 0x7C, 0x00, 0xFF, 0x00, 0x00, // MOVEA.L #$FF0000,A5
        0x2A, 0xBC, 0x00, 0x0B, 0x35, 0x12, // MOVE.L #$000B3512,(A5)
        0x74, 0x08,                         // MOVEQ.L #8,D2
        0xD5, 0x9D,                         // ADD.L D2,(A5)+
        0x3A, 0xFC, 0x00, 0x10,             // MOVE.W #$10,(A5)+
        0x3A, 0xFC, 0xA0, 0x00,             // MOVE.W #$A000,(A5)+
        0x4E, 0x75                          // RTS
    });
    t.run();
    EXPECT_EQ(t.jitEnv.state.a[5], 0xFF0008u);
    EXPECT_EQ(t.intEnv.state.a[5], 0xFF0008u);
    EXPECT_EQ(t.jitEnv.bus.read32(0xFF0000), 0x000B351Au);
    EXPECT_EQ(t.intEnv.bus.read32(0xFF0000), 0x000B351Au);
    EXPECT_EQ(t.jitEnv.bus.read16(0xFF0004), 0x0010u);
    EXPECT_EQ(t.jitEnv.bus.read16(0xFF0006), 0xA000u);
}

TEST(jit_movea_indexed_base_is_destination) {
    // Tecmo Super NBA's input dispatcher does MOVEA.L 0(A2,D1.W),A2
    // with A2 as both table base and destination, and the loaded
    // handler PC even carries a garbage top byte ($0203562E, accepted
    // via the 24-bit truncation above). The JIT must compute the EA
    // from the OLD A2 before overwriting it, exactly like the IR
    // interpreter; JitTest::run compares every register.
    JitTest t({
        0x24, 0x7C, 0x00, 0x00, 0x03, 0x00, // MOVEA.L #$300,A2
        0x72, 0x08,                         // MOVEQ #8,D1
        0x24, 0x72, 0x10, 0x00,             // MOVEA.L 0(A2,D1.W),A2
        0x4E, 0x75                          // RTS
    });
    for (auto* env : {&t.jitEnv, &t.intEnv}) {
        env->rom.data[0x308] = 0x02; env->rom.data[0x309] = 0x03;
        env->rom.data[0x30A] = 0x56; env->rom.data[0x30B] = 0x2E;
    }
    t.run();
    EXPECT_EQ(t.jitEnv.state.a[2], 0x0203562Eu);
    EXPECT_EQ(t.intEnv.state.a[2], 0x0203562Eu);
}

TEST(jit_self_loop_blocks_are_single_stepped) {
    // A block that branches back to its own start polls interrupt-
    // driven state (VR Troopers' SEGA-logo wait: MOVE.W $A050,D0 /
    // CMP.W $A050,D0 / BEQ -10). Interrupts are delivered between
    // blocks, so a multi-instruction block can never observe the
    // VBlank increment between the MOVE and the CMP and spins
    // forever. Such blocks must build one instruction at a time.
    testutil::Env env;
    testutil::setCode(env.rom, 0x200, {
        0x30, 0x38, 0xA0, 0x50, // MOVE.W $A050.W,D0
        0xB0, 0x38, 0xA0, 0x50, // CMP.W $A050.W,D0
        0x67, 0xF6              // BEQ.S -10 (-> $200)
    });
    auto loopBlock = env.build();
    EXPECT_EQ(loopBlock.code.size(), 1u);
    EXPECT_TRUE(loopBlock.fallsThrough);

    // Ordinary straight-line code keeps multi-instruction blocks.
    testutil::Env env2;
    testutil::setCode(env2.rom, 0x200, {
        0x70, 0x05, // MOVEQ #5,D0
        0x52, 0x80, // ADDQ.W #1,D0
        0x4E, 0x75  // RTS
    });
    auto plainBlock = env2.build();
    EXPECT_TRUE(plainBlock.code.size() > 1);
}

TEST(jit_linef_exception_stacked_pc) {
    // LINE-F $FF1F must enter vector 11 with the instruction's own
    // address stacked as the return PC (handlers resume at the next
    // instruction by doing ADDQ.L #2,(A7) then RTE -- Warrior of
    // Rome II's library dispatch idiom). TRAP pushes the fallthrough
    // instead; JIT and interpreter must agree on the stacked PC.
    JitTest t({
        0xFF, 0x1F,                         // LINE-F $FF1F
        0x72, 0x2A,                         // MOVEQ #$2A,D1 (resumed after handler)
        0x4E, 0x75                          // RTS
    });
    // Vector 11 -> handler at $0300 in both images: ADDQ.L #2,(A7); RTE.
    for (auto* env : {&t.jitEnv, &t.intEnv}) {
        env->rom.data[44] = 0x00;
        env->rom.data[45] = 0x00;
        env->rom.data[46] = 0x03;
        env->rom.data[47] = 0x00;
        testutil::setCode(env->rom, 0x300, {0x55, 0x2F, 0x4E, 0x73});
    }
    t.run();
    EXPECT_EQ(t.jitEnv.state.pc, 0x300u);
    EXPECT_EQ(t.intEnv.state.pc, 0x300u);
    // Stacked frame: SR at (A7), return PC at (A7)+2 == LINE-F address.
    EXPECT_EQ(t.jitEnv.bus.read32(t.jitEnv.state.a[7] + 2), 0x200u);
    EXPECT_EQ(t.intEnv.bus.read32(t.intEnv.state.a[7] + 2), 0x200u);
}

TEST(jit_memory_and_movem) {
    JitTest t({
        0x41, 0xF9, 0x00, 0xFF, 0x00, 0x00, // LEA $FF0000,A0
        0x70, 0x12,                         // MOVEQ #$12,D0
        0x20, 0xC0,                         // MOVE.L D0,(A0)+
        0x30, 0xC0,                         // MOVE.W D0,(A0)+
        0x10, 0xC0,                         // MOVE.B D0,(A0)+
        0x2F, 0x08,                         // MOVE.L A0,-(A7)
        0x4E, 0x75
    });
    t.run();
}

TEST(jit_movem_postincrement_base_in_list) {
    JitTest t({
        0x4C, 0xDF, 0xFF, 0xFF,   // MOVEM.L (A7)+,D0-D7/A0-A7
        0x4E, 0x75                // RTS
    });
    t.run();
}

TEST(jit_movem_load_base_register_in_list_uses_original_base) {
    // MOVEM.L 10(A0),A0-A3 must read all four registers from the original
    // base address. Once A0 is overwritten by the first loaded word, the
    // remaining slots must still use the original effective address (F-15
    // Strike Eagle II's decompressor uses this pattern; recomputing the
    // address from state corrupted the title text on JIT only).
    JitTest t({
        0x41, 0xF9, 0x00, 0xFF, 0x01, 0x00,       // LEA $FF0100,A0
        0x4C, 0xE8, 0x0F, 0x00, 0x00, 0x0A,       // MOVEM.L 10(A0),A0-A3
        0x4E, 0x75                                // RTS
    });
    for (auto& env : {&t.jitEnv, &t.intEnv}) {
        env->bus.write32(0xFF010A, 0xCAFEBABEu); // 10(A0), little displacement
        env->bus.write32(0xFF010E, 0xA1A1A1A1u);
        env->bus.write32(0xFF0112, 0xA2A2A2A2u);
        env->bus.write32(0xFF0116, 0xA3A3A3A3u);
    }
    t.run();
    EXPECT_EQ(t.jitEnv.state.a[0], 0xCAFEBABEu);
    EXPECT_EQ(t.jitEnv.state.a[1], 0xA1A1A1A1u);
    EXPECT_EQ(t.jitEnv.state.a[2], 0xA2A2A2A2u);
    EXPECT_EQ(t.jitEnv.state.a[3], 0xA3A3A3A3u);
}

TEST(jit_movem_word_load_sign_extends_data_registers) {
    // Differential twin of interp_movem_word_load_sign_extends_data_registers:
    // the JIT must sign-extend MOVEM.W loads into Dn like the original 68000.
    JitTest t({
        0x2A, 0x3C, 0xFF, 0xFF, 0xC1, 0xA0, // MOVE.L #$FFFFC1A0,D5
        0x2C, 0x3C, 0x12, 0x34, 0x56, 0x78, // MOVE.L #$12345678,D6
        0x48, 0xA7, 0x06, 0x00,             // MOVEM.W D5/D6,-(A7)
        0x7A, 0x00,                         // MOVEQ #0,D5
        0x7E, 0x00,                         // MOVEQ #0,D6
        0x4C, 0x9F, 0x00, 0x60,             // MOVEM.W (A7)+,D5/D6
        0x4E, 0x75                          // RTS
    });
    t.run();
    EXPECT_EQ(t.jitEnv.state.d[5], 0xFFFFC1A0u);
    EXPECT_EQ(t.jitEnv.state.d[6], 0x00005678u);
}

TEST(jit_branch_and_dbcc) {
    JitTest t({
        0x70, 0x03,             // MOVEQ #3,D0
        0x72, 0x00,             // MOVEQ #0,D1
        0x52, 0x81,             // ADDQ.L #1,D1
        0x51, 0xC8, 0xFF, 0xFC, // DBF D0,loop
        0x4E, 0x75
    });
    t.run();
}

TEST(jit_lea_pea_and_stack) {
    JitTest t({
        0x41, 0xF9, 0x00, 0xFF, 0x00, 0x00, // LEA $FF0000,A0
        0x48, 0x50,                         // PEA (A0)
        0x4E, 0x75
    });
    t.run();
}

TEST(jit_native_hook_runs_at_guest_address) {
    // A native hook must run exactly when execution reaches its address, see
    // the live 68k state, and be able to redirect control flow.
    testutil::Env env;
    testutil::setCode(env.rom, 0x200, {
        0x70, 0x01,             // MOVEQ #1,D0
        0x52, 0x40,             // ADDQ.W #1,D0
        0x60, 0xFE              // BRA.S * (spin at 0x204)
    });
    Jit jit;
    jit.init(&env.rom, &env.state);

    int calls = 0;
    u32 seenPc = 0;
    u32 seenD0 = 0;
    jit.setHook(0x200, [&](M68KState& s) {
        ++calls;
        seenPc = s.pc;
        seenD0 = s.d[0];
    });

    env.state.pc = 0x200;
    EXPECT_TRUE(jit.executeSingleBlock());
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(seenPc, 0x200u);
    // The hook runs before the block, so D0 is still the pre-block value.
    EXPECT_EQ(seenD0, 0u);
    EXPECT_EQ(env.state.d[0], 2u);

    // The hook at 0x200 must not fire for the spin block at 0x204.
    EXPECT_TRUE(jit.executeSingleBlock());
    EXPECT_EQ(calls, 1);

    // A hook that redirects PC must make the next block run elsewhere.
    jit.setHook(0x204, [&](M68KState& s) { s.pc = 0x300; });
    testutil::setCode(env.rom, 0x300, {
        0x70, 0x2A,             // MOVEQ #42,D0
        0x60, 0xFE              // BRA.S *
    });
    EXPECT_TRUE(jit.executeSingleBlock());
    EXPECT_EQ(env.state.pc, 0x302u);
    EXPECT_EQ(env.state.d[0], 42u);

    jit.clearHooks();
    env.state.pc = 0x204;
    EXPECT_TRUE(jit.executeSingleBlock());
    EXPECT_EQ(calls, 1);
}

TEST(jit_rmw_postincrement_predecrement) {
    // ADDQ.W #2,(A0)+ ; SUBQ.W #1,-(A0) : a read-modify-write must capture
    // the effective address once. Sonic the Hedgehog's palette fade uses
    // ADDQ.W #2,(A0)+ per entry; updating the base on both the read and the
    // write corrupts the palette buffer.
    JitTest t({
        0x41, 0xF9, 0x00, 0xFF, 0x10, 0x00, // LEA $FF1000,A0
        0x54, 0x58,                         // ADDQ.W #2,(A0)+
        0x53, 0x60,                         // SUBQ.W #1,-(A0)
        0x4E, 0x75                          // RTS
    });
    t.jitEnv.bus.write16(0xFF1000, 0x0100);
    t.jitEnv.bus.write16(0xFF1002, 0x0200);
    t.intEnv.bus.write16(0xFF1000, 0x0100);
    t.intEnv.bus.write16(0xFF1002, 0x0200);
    t.run();
    EXPECT_EQ(t.jitEnv.bus.read16(0xFF1000), 0x0101u);
    EXPECT_EQ(t.intEnv.bus.read16(0xFF1000), 0x0101u);
    EXPECT_EQ(t.jitEnv.bus.read16(0xFF1002), 0x0200u);
    EXPECT_EQ(t.intEnv.bus.read16(0xFF1002), 0x0200u);
    EXPECT_EQ(t.jitEnv.state.a[0], 0xFF1000u);
}

TEST(jit_ram_self_modifying_variants_are_reused) {
    // An HInt-style handler that increments its own operand between
    // visits (Contra Hard Corps' raster logo routine does exactly this)
    // must not allocate a fresh native translation per visit: when the
    // guest bytes recur, the retained variant for those bytes runs
    // again and no new block is compiled.
    testutil::Env env;
    u8* ram = env.bus.ram();
    const u32 codeOff = 0x1000;
    const u8 code[] = {0x70, 0x01, 0x4E, 0x75}; // MOVEQ #imm,D0 ; RTS
    std::memcpy(ram + codeOff, code, sizeof(code));
    env.bus.write32(0xFF8000, 0x200); // RTS return address
    env.state.a[7] = 0xFF8000;
    env.state.pc = 0xFFFF1000;

    Jit jit;
    jit.init(&env.rom, &env.state);

    EXPECT_TRUE(jit.executeSingleBlock());
    EXPECT_EQ(env.state.d[0], 1u);
    EXPECT_EQ(jit.stats().blocksCompiled, 1u);

    // The guest rewrites its own immediate operand.
    ram[codeOff + 1] = 0x02;
    env.state.pc = 0xFFFF1000;
    EXPECT_TRUE(jit.executeSingleBlock());
    EXPECT_EQ(env.state.d[0], 2u);
    EXPECT_EQ(jit.stats().blocksCompiled, 2u);

    // The original bytes come back: the first variant must be reused,
    // with no third compilation.
    ram[codeOff + 1] = 0x01;
    env.state.pc = 0xFFFF1000;
    EXPECT_TRUE(jit.executeSingleBlock());
    EXPECT_EQ(env.state.d[0], 1u);
    EXPECT_EQ(jit.stats().blocksCompiled, 2u);
}

TEST(jit_native_hook_runs_inside_run_loop) {
    // Hooks must also fire from the main run loop, once per block execution.
    testutil::Env env;
    testutil::setCode(env.rom, 0x200, {
        0x52, 0x40,             // ADDQ.W #1,D0
        0x60, 0xFC              // BRA.S 0x200
    });
    Jit jit;
    jit.init(&env.rom, &env.state);
    env.state.pc = 0x200;
    int calls = 0;
    jit.setHook(0x200, [&](M68KState&) { ++calls; });
    EXPECT_TRUE(jit.run(400));
    EXPECT_TRUE(calls > 1);
    EXPECT_EQ(env.state.d[0], static_cast<RetroRecomp::u32>(calls));
}