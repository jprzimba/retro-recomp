#include "test_framework.h"
#include "test_util.h"
#include "core/megadrive/recompiler/m68k/decoder.h"
#include "core/megadrive/recompiler/m68k/disasm.h"

using namespace RetroRecomp;

TEST(decoder_basic_opcodes) {
    Rom rom;
    rom.data.assign(0x400, 0);
    auto dec = [&](std::initializer_list<u8> bytes, u32 at = 0x200) {
        testutil::setCode(rom, at, bytes);
        return m68k::decode(rom.data.data(), rom.data.size(), at);
    };
    auto a = dec({0x4E, 0x71});
    EXPECT_TRUE(a.status == m68k::DecodeStatus::Ok);
    EXPECT_TRUE(a.insn.mnemonic == m68k::Mnemonic::Nop);
    EXPECT_EQ(a.insn.length, 2);

    auto b = dec({0x20, 0x3C, 0x00, 0x00, 0x00, 0x2A});
    EXPECT_TRUE(b.insn.mnemonic == m68k::Mnemonic::Move);
    EXPECT_EQ(b.insn.size, 4);
    EXPECT_EQ(b.insn.length, 6);
    EXPECT_EQ(b.insn.a.kind, m68k::EaKind::Imm);

    auto c = dec({0xD0, 0x40});
    EXPECT_TRUE(c.insn.mnemonic == m68k::Mnemonic::Add);
    EXPECT_EQ(c.insn.size, 2);

    auto d = dec({0x4E, 0xB9, 0x00, 0x01, 0x15, 0xB4});
    EXPECT_TRUE(d.insn.mnemonic == m68k::Mnemonic::Jsr);
    EXPECT_EQ(d.insn.length, 6);
    EXPECT_EQ(d.insn.a.kind, m68k::EaKind::AbsL);

    auto e = dec({0x08, 0x39, 0x00, 0x01, 0x00, 0xC0, 0x00, 0x00});
    EXPECT_TRUE(e.insn.mnemonic == m68k::Mnemonic::Btst);
    EXPECT_EQ(e.insn.immediate, 1u);
    EXPECT_EQ(e.insn.length, 8);

    auto f = dec({0x4C, 0xDF, 0x02, 0x06});
    EXPECT_TRUE(f.insn.mnemonic == m68k::Mnemonic::MoveM);
    EXPECT_FALSE(f.insn.toMemory);
    EXPECT_EQ(f.insn.regMask, 0x0206);
}

TEST(decoder_movem_mask_precedes_ea_extension) {
    // MC68000 MOVEM encoding: the register-list mask is the first extension
    // word and the effective-address extension words follow it.
    Rom rom;
    rom.data.assign(0x1000, 0);
    auto dec = [&](std::initializer_list<u8> bytes) {
        testutil::setCode(rom, 0x200, bytes);
        return m68k::decode(rom.data.data(), rom.data.size(), 0x200);
    };

    auto load = dec({0x4C, 0xF9, 0x00, 0xFF, 0x00, 0x00, 0xFD, 0x3A});
    EXPECT_TRUE(load.insn.mnemonic == m68k::Mnemonic::MoveM);
    EXPECT_FALSE(load.insn.toMemory);
    EXPECT_EQ(load.insn.regMask, 0x00FF);
    EXPECT_TRUE(load.insn.a.kind == m68k::EaKind::AbsL);
    EXPECT_EQ(load.insn.a.value, 0x0000FD3Au);
    EXPECT_EQ(load.insn.length, 8);

    auto store = dec({0x48, 0xF8, 0x00, 0xFF, 0xF0, 0x20});
    EXPECT_TRUE(store.insn.mnemonic == m68k::Mnemonic::MoveM);
    EXPECT_TRUE(store.insn.toMemory);
    EXPECT_EQ(store.insn.regMask, 0x00FF);
    EXPECT_TRUE(store.insn.a.kind == m68k::EaKind::AbsW);
    EXPECT_EQ(store.insn.a.value, 0xFFFFF020u);
    EXPECT_EQ(store.insn.length, 6);
}

TEST(decoder_long_dn_to_ea_sizes_are_four) {
    // ADD/SUB/OR/AND/EOR Dn,<ea> and CMPM use opmode 4/5/6 for .B/.W/.L.
    // The decoder computed size = opmode - 3, so every long form reported
    // size 3 instead of 4; the IR then used accessSize=3 as the post-
    // increment/predecrement step, advancing the EA register by 3 bytes
    // instead of 4. Madden NFL '94/'95/'96 and Bill Walsh '95/'96 build
    // their VDP transfer queue with ADD.L Dn,(A5)+, so the queue pointer
    // drifted by one byte per entry and the VBlank handler eventually
    // DMA'd zeroed descriptors (64K-word DMA of ROM 0 per frame, black
    // screen). The five long forms must decode as size 4 and the .W/.B
    // forms as 2/1.
    Rom rom;
    rom.data.assign(0x1000, 0);
    auto dec = [&](std::initializer_list<u8> bytes) {
        testutil::setCode(rom, 0x200, bytes);
        return m68k::decode(rom.data.data(), rom.data.size(), 0x200);
    };
    struct Case { std::initializer_list<u8> bytes; m68k::Mnemonic mnemonic; u8 size; };
    const Case cases[] = {
        {{0xD5, 0x9D}, m68k::Mnemonic::Add, 4}, // ADD.L D2,(A5)+
        {{0xD5, 0x5D}, m68k::Mnemonic::Add, 2}, // ADD.W D2,(A5)+ (opmode 5)
        {{0x95, 0x9D}, m68k::Mnemonic::Sub, 4}, // SUB.L D2,(A5)+
        {{0x85, 0x9D}, m68k::Mnemonic::Or, 4},  // OR.L D2,(A5)+
        {{0xC5, 0x9D}, m68k::Mnemonic::And, 4}, // AND.L D2,(A5)+
        {{0xB5, 0x9D}, m68k::Mnemonic::Eor, 4}, // EOR.L D2,(A5)+
        {{0xB3, 0x88}, m68k::Mnemonic::CmpM, 4}, // CMPM.L (A0)+,(A1)+
    };
    for (const Case& c : cases) {
        auto r = dec(c.bytes);
        EXPECT_TRUE(r.status == m68k::DecodeStatus::Ok);
        EXPECT_TRUE(r.insn.mnemonic == c.mnemonic);
        EXPECT_EQ(r.insn.size, c.size);
    }
}

TEST(decoder_adda_suba_cmpa_long_not_addx_subx_cmpm) {
    Rom rom;
    rom.data.assign(0x1000, 0);
    auto dec = [&](std::initializer_list<u8> bytes) {
        testutil::setCode(rom, 0x200, bytes);
        return m68k::decode(rom.data.data(), rom.data.size(), 0x200);
    };

    auto adda = dec({0xD1, 0xCE});
    EXPECT_TRUE(adda.insn.mnemonic == m68k::Mnemonic::AddA);
    EXPECT_EQ(adda.insn.size, 4);
    EXPECT_EQ(adda.insn.b.reg, 0);

    auto suba = dec({0x91, 0xCE});
    EXPECT_TRUE(suba.insn.mnemonic == m68k::Mnemonic::SubA);
    EXPECT_EQ(suba.insn.size, 4);

    auto cmpa = dec({0xB1, 0xCE});
    EXPECT_TRUE(cmpa.insn.mnemonic == m68k::Mnemonic::CmpA);
    EXPECT_EQ(cmpa.insn.size, 4);

    // ADDX only exists in byte/word/long opmodes, never opmode 7.
    auto addx = dec({0xD1, 0x86});
    EXPECT_TRUE(addx.insn.mnemonic == m68k::Mnemonic::AddX);
    EXPECT_EQ(addx.insn.size, 4);
}

TEST(decoder_dynamic_bitop_register_index) {
    Rom rom;
    rom.data.assign(0x1000, 0);
    testutil::setCode(rom, 0x200, {0x07, 0x06}); // BTST D3,D6
    auto d = m68k::decode(rom.data.data(), rom.data.size(), 0x200);
    EXPECT_TRUE(d.insn.mnemonic == m68k::Mnemonic::Btst);
    EXPECT_EQ(d.insn.reg, 3);
    EXPECT_TRUE(d.insn.a.kind == m68k::EaKind::Dn);
    EXPECT_EQ(d.insn.a.reg, 6);
}

TEST(decoder_control_flow_and_exg) {
    Rom rom;
    rom.data.assign(0x400, 0);
    testutil::setCode(rom, 0x200, {0x66, 0x06});
    auto b = m68k::decode(rom.data.data(), rom.data.size(), 0x200);
    EXPECT_TRUE(b.insn.mnemonic == m68k::Mnemonic::Bcc);
    EXPECT_TRUE(b.insn.cond == m68k::Condition::NE);
    EXPECT_EQ(b.insn.target, 0x208u);

    testutil::setCode(rom, 0x200, {0x4E, 0xFB, 0x00, 0x02});
    auto j = m68k::decode(rom.data.data(), rom.data.size(), 0x200);
    EXPECT_TRUE(j.insn.mnemonic == m68k::Mnemonic::Jmp);
    EXPECT_EQ(j.insn.a.kind, m68k::EaKind::PcIndex);
    EXPECT_FALSE(j.insn.a.indexIsLong);

    testutil::setCode(rom, 0x200, {0xC1, 0x40});
    auto e = m68k::decode(rom.data.data(), rom.data.size(), 0x200);
    EXPECT_TRUE(e.insn.mnemonic == m68k::Mnemonic::Exg);

    testutil::setCode(rom, 0x200, {0x46, 0xFC, 0x27, 0x00});
    auto sr = m68k::decode(rom.data.data(), rom.data.size(), 0x200);
    EXPECT_TRUE(sr.insn.mnemonic == m68k::Mnemonic::MoveToSR);
    EXPECT_EQ(sr.insn.length, 4);
}

TEST(decoder_tas_not_shadowed_by_unary_catchall) {
    // TAS.B shares the 0x4A00 mask with TST, where bits 7-6 are a
    // size field for TST but part of the opcode for TAS (11). The
    // CLR/NEG/NOT/TST catch-all must not swallow TAS: every TAS used
    // to fail with "invalid size for unary instruction", which made
    // Caesar's Palace reboot forever during early init (its TAS.B
    // (A0) call site raises vector 4, and every vector restarts).
    Rom rom;
    rom.data.assign(0x400, 0);
    auto dec = [&](std::initializer_list<u8> bytes) {
        testutil::setCode(rom, 0x200, bytes);
        return m68k::decode(rom.data.data(), rom.data.size(), 0x200);
    };

    auto tasDn = dec({0x4A, 0xC0}); // TAS.B D0
    EXPECT_TRUE(tasDn.status == m68k::DecodeStatus::Ok);
    EXPECT_TRUE(tasDn.insn.mnemonic == m68k::Mnemonic::Tas);
    EXPECT_EQ(tasDn.insn.size, 1);
    EXPECT_EQ(tasDn.insn.length, 2);
    EXPECT_TRUE(tasDn.insn.a.kind == m68k::EaKind::Dn);

    auto tasInd = dec({0x4A, 0xD0}); // TAS.B (A0) -- the Caesar's Palace site
    EXPECT_TRUE(tasInd.status == m68k::DecodeStatus::Ok);
    EXPECT_TRUE(tasInd.insn.mnemonic == m68k::Mnemonic::Tas);
    EXPECT_TRUE(tasInd.insn.a.kind == m68k::EaKind::Indirect);
    EXPECT_EQ(tasInd.insn.a.reg, 0);

    auto tasPost = dec({0x4A, 0xD8}); // TAS.B (A0)+
    EXPECT_TRUE(tasPost.insn.mnemonic == m68k::Mnemonic::Tas);
    EXPECT_TRUE(tasPost.insn.a.kind == m68k::EaKind::PostInc);

    auto tasPre = dec({0x4A, 0xE0}); // TAS.B -(A0)
    EXPECT_TRUE(tasPre.insn.mnemonic == m68k::Mnemonic::Tas);
    EXPECT_TRUE(tasPre.insn.a.kind == m68k::EaKind::PreDec);

    // Neighbours in the same group still decode with their sizes.
    auto tstB = dec({0x4A, 0x10}); // TST.B (A0)
    EXPECT_TRUE(tstB.insn.mnemonic == m68k::Mnemonic::Tst);
    EXPECT_EQ(tstB.insn.size, 1);
    auto tstW = dec({0x4A, 0x50}); // TST.W (A0)
    EXPECT_TRUE(tstW.insn.mnemonic == m68k::Mnemonic::Tst);
    EXPECT_EQ(tstW.insn.size, 2);
    auto tstL = dec({0x4A, 0x90}); // TST.L (A0)
    EXPECT_TRUE(tstL.insn.mnemonic == m68k::Mnemonic::Tst);
    EXPECT_EQ(tstL.insn.size, 4);
    auto clrB = dec({0x42, 0x10}); // CLR.B (A0)
    EXPECT_TRUE(clrB.insn.mnemonic == m68k::Mnemonic::Clr);
    EXPECT_EQ(clrB.insn.size, 1);
    auto negB = dec({0x44, 0x10}); // NEG.B (A0)
    EXPECT_TRUE(negB.insn.mnemonic == m68k::Mnemonic::Neg);
    auto notB = dec({0x46, 0x10}); // NOT.B (A0)
    EXPECT_TRUE(notB.insn.mnemonic == m68k::Mnemonic::Not);
}

TEST(decoder_line_a_line_f_exceptions) {
    // Line-A ($Axxx, vector 10) and Line-F ($Fxxx, vector 11) are
    // genuine 68000 exceptions, not unimplemented opcodes: games
    // dispatch library calls through them (Warrior of Rome II dies
    // on vector 4 during init if they are rejected).
    Rom rom;
    rom.data.assign(0x400, 0);
    auto dec = [&](std::initializer_list<u8> bytes) {
        testutil::setCode(rom, 0x200, bytes);
        return m68k::decode(rom.data.data(), rom.data.size(), 0x200);
    };

    auto lf = dec({0xFF, 0x1F}); // LINE-F $FF1F (Warrior of Rome II init site)
    EXPECT_TRUE(lf.status == m68k::DecodeStatus::Ok);
    EXPECT_TRUE(lf.insn.mnemonic == m68k::Mnemonic::LineF);
    EXPECT_EQ(lf.insn.vector, 11);
    EXPECT_EQ(lf.insn.length, 2);
    EXPECT_EQ(lf.insn.opcode, 0xFF1F);

    auto la = dec({0xA0, 0x42}); // LINE-A $A042
    EXPECT_TRUE(la.status == m68k::DecodeStatus::Ok);
    EXPECT_TRUE(la.insn.mnemonic == m68k::Mnemonic::LineA);
    EXPECT_EQ(la.insn.vector, 10);
    EXPECT_EQ(la.insn.length, 2);

    auto trap = dec({0x4E, 0x45}); // TRAP #5 still decodes as before
    EXPECT_TRUE(trap.insn.mnemonic == m68k::Mnemonic::Trap);
    EXPECT_EQ(trap.insn.vector, 5);
}

TEST(decoder_indexed_ea_has_no_scale_on_68000) {
    // The 68000 brief index extension has no scale field (bits 10-9
    // are reserved); applying 68020 scaling there landed X-Men 2's
    // JMP -2(PC,A1) library stub 2 bytes late on a MOVEM and
    // vector-4-looped the boot. Scale must always decode as 1.
    Rom rom;
    rom.data.assign(0x400, 0);
    testutil::setCode(rom, 0x200, {0x4E, 0xF0, 0x92, 0xFE}); // JMP -2(A0,A1.W)
    auto j = m68k::decode(rom.data.data(), rom.data.size(), 0x200);
    EXPECT_TRUE(j.status == m68k::DecodeStatus::Ok);
    EXPECT_TRUE(j.insn.mnemonic == m68k::Mnemonic::Jmp);
    EXPECT_TRUE(j.insn.a.kind == m68k::EaKind::Index);
    EXPECT_EQ(j.insn.a.reg, 0); // base A0
    EXPECT_EQ(j.insn.a.scale, 1);
    EXPECT_TRUE(j.insn.a.indexIsAn);
    EXPECT_EQ(j.insn.a.indexReg, 1);
    EXPECT_FALSE(j.insn.a.indexIsLong);
    EXPECT_EQ(j.insn.a.disp, -2);
}

TEST(decoder_line_a_unsupported) {
    // Superseded: $A000 is a genuine Line-A exception (vector 10),
    // covered by decoder_line_a_line_f_exceptions above.
    Rom rom;
    rom.data.assign(0x400, 0);
    testutil::setCode(rom, 0x200, {0xA0, 0x00});
    auto a = m68k::decode(rom.data.data(), rom.data.size(), 0x200);
    EXPECT_TRUE(a.status == m68k::DecodeStatus::Ok);
    EXPECT_TRUE(a.insn.mnemonic == m68k::Mnemonic::LineA);
}
