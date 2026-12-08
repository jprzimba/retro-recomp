#include "test_framework.h"
#include "test_util.h"
#include "recompiler/m68k/decoder.h"
#include "recompiler/m68k/disasm.h"

using namespace md;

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

TEST(decoder_line_a_unsupported) {
    Rom rom;
    rom.data.assign(0x400, 0);
    testutil::setCode(rom, 0x200, {0xA0, 0x00});
    auto a = m68k::decode(rom.data.data(), rom.data.size(), 0x200);
    EXPECT_TRUE(a.status == m68k::DecodeStatus::Unsupported);
}
