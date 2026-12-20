#include "test_framework.h"
#include "common/paths.h"
#include "core/snes/bus.h"
#include "core/snes/cpu/analysis.h"
#include "core/snes/cpu/decoder.h"
#include "core/snes/cpu/disasm.h"
#include "core/snes/cpu/interp.h"
#include "core/snes/rom.h"
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;

namespace {

constexpr u32 loRomOffset(u32 addr) {
    const u32 bank = (addr >> 16) & 0x7F;
    const u32 off = addr & 0xFFFF;
    return (((bank << 15) | (off & 0x7FFF)) & 0x7FFF);
}

struct CpuEnv {
    std::vector<u8> romData;
    SnesBus bus;
    SnesCpuState cpu;

    CpuEnv() : romData(0x8000, 0) {
        // Default reset vector $8000 and all vectors pointing at a NOP.
        put16Rom(0x00FFFC, 0x8000);
        romData[0] = 0xEA; // NOP at $00:8000
    }

    void put8Rom(u32 cpuAddr, u8 v) { romData[loRomOffset(cpuAddr)] = v; }
    void put16Rom(u32 cpuAddr, u16 v) {
        put8Rom(cpuAddr, static_cast<u8>(v & 0xFF));
        put8Rom(cpuAddr + 1, static_cast<u8>(v >> 8));
    }
    void putCode(u32 cpuAddr, std::initializer_list<u8> bytes) {
        for (u8 b : bytes) put8Rom(cpuAddr++, b);
    }
    void boot() {
        bus.loadRaw(romData, false, 0);
        snesCpuReset(cpu, bus);
    }
    void nativeStart(u16 pc = 0x8000) {
        bus.loadRaw(romData, false, 0);
        cpu = SnesCpuState{};
        cpu.bus = &bus;
        cpu.e = 0;
        cpu.p = 0; // native, 16-bit A/X/Y
        cpu.s = 0x01FF;
        cpu.pc = pc;
    }
    bool step(int count = 1) {
        for (int i = 0; i < count; ++i) {
            const SnesStepResult r = snesCpuStep(cpu);
            if (!r.ok) return false;
        }
        return true;
    }
    void wram8(u32 offset, u8 v) { bus.wram()[offset] = v; }
    u8 wram8(u32 offset) const { return bus.wram()[offset]; }
};

} // namespace

// ---------------------------------------------------------------------------
// Decoder
// ---------------------------------------------------------------------------

TEST(snes_decoder_known_opcodes) {
    {
        const u8 code[] = {0x78};
        const SnesDecodeOutcome d = decodeSnes(code, sizeof code, 0x8000, false, false);
        EXPECT_TRUE(d.ok);
        EXPECT_EQ(d.insn.length, 1);
        EXPECT_TRUE(d.insn.mnemonic == SnesMnemonic::Sei);
        EXPECT_TRUE(d.insn.mode == SnesAddrMode::Implied);
    }
    {
        const u8 code[] = {0xA9, 0x34};
        const SnesDecodeOutcome d = decodeSnes(code, sizeof code, 0x8000, false, false);
        EXPECT_TRUE(d.ok);
        EXPECT_EQ(d.insn.length, 2);
        EXPECT_TRUE(d.insn.mnemonic == SnesMnemonic::Lda);
        EXPECT_TRUE(d.insn.mode == SnesAddrMode::Immediate);
        EXPECT_EQ(d.insn.operand, 0x34);
        EXPECT_FALSE(d.insn.wide);
    }
    {
        const u8 code[] = {0xA9, 0x34, 0x12};
        const SnesDecodeOutcome d = decodeSnes(code, sizeof code, 0x8000, true, true);
        EXPECT_TRUE(d.ok);
        EXPECT_EQ(d.insn.length, 3);
        EXPECT_EQ(d.insn.operand, 0x1234);
        EXPECT_TRUE(d.insn.wide);
    }
    {
        // LDX # uses the X width, not the M width.
        const u8 code[] = {0xA2, 0x56, 0x78};
        EXPECT_EQ(decodeSnes(code, sizeof code, 0, false, false).insn.length, 2);
        EXPECT_EQ(decodeSnes(code, sizeof code, 0, true, false).insn.length, 2);
        EXPECT_EQ(decodeSnes(code, sizeof code, 0, false, true).insn.length, 3);
    }
    {
        const u8 code[] = {0xC2, 0x30}; // REP #$30 is always one operand byte
        const SnesDecodeOutcome d = decodeSnes(code, sizeof code, 0, true, true);
        EXPECT_TRUE(d.ok);
        EXPECT_EQ(d.insn.length, 2);
        EXPECT_TRUE(d.insn.immSize == SnesImmSize::Byte);
    }
    {
        const u8 code[] = {0x5C, 0x34, 0x12, 0x00}; // JML $001234
        const SnesDecodeOutcome d = decodeSnes(code, sizeof code, 0, false, false);
        EXPECT_TRUE(d.ok);
        EXPECT_EQ(d.insn.length, 4);
        EXPECT_TRUE(d.insn.mnemonic == SnesMnemonic::Jml);
        EXPECT_TRUE(d.insn.mode == SnesAddrMode::AbsoluteLong);
        EXPECT_EQ(d.insn.operand, 0x001234);
    }
    {
        const u8 code[] = {0x20, 0x00, 0x90}; // JSR $9000
        const SnesDecodeOutcome d = decodeSnes(code, sizeof code, 0, false, false);
        EXPECT_TRUE(d.insn.mnemonic == SnesMnemonic::Jsr);
        EXPECT_EQ(d.insn.length, 3);
        EXPECT_EQ(d.insn.operand, 0x9000);
    }
    {
        const u8 code[] = {0x7C, 0x00, 0x10}; // JMP ($1000,X)
        const SnesDecodeOutcome d = decodeSnes(code, sizeof code, 0, false, false);
        EXPECT_TRUE(d.insn.mnemonic == SnesMnemonic::Jmp);
        EXPECT_TRUE(d.insn.mode == SnesAddrMode::AbsoluteIndirectX);
    }
    {
        const u8 code[] = {0x54, 0x7E, 0x00}; // MVN $00,$7E (src $00, dst $7E)
        const SnesDecodeOutcome d = decodeSnes(code, sizeof code, 0, false, false);
        EXPECT_TRUE(d.insn.mnemonic == SnesMnemonic::Mvn);
        EXPECT_TRUE(d.insn.mode == SnesAddrMode::BlockMove);
        EXPECT_EQ(d.insn.length, 3);
        EXPECT_EQ(d.insn.operand & 0xFF, 0x7E);        // destination bank
        EXPECT_EQ((d.insn.operand >> 8) & 0xFF, 0x00); // source bank
    }
    {
        const u8 code[] = {0xF4, 0x34, 0x12}; // PEA $1234
        const SnesDecodeOutcome d = decodeSnes(code, sizeof code, 0, false, false);
        EXPECT_TRUE(d.insn.mnemonic == SnesMnemonic::Pea);
        EXPECT_EQ(d.insn.length, 3);
        EXPECT_EQ(d.insn.operand, 0x1234);
    }
    {
        const u8 code[] = {0x10, 0xFE}; // BPL -2
        const SnesDecodeOutcome d = decodeSnes(code, sizeof code, 0x8000, false, false);
        EXPECT_EQ(d.insn.displacement, -2);
    }
    {
        const u8 code[] = {0x82, 0x34, 0x12}; // BRL +$1234
        const SnesDecodeOutcome d = decodeSnes(code, sizeof code, 0x8000, false, false);
        EXPECT_TRUE(d.insn.mnemonic == SnesMnemonic::Brl);
        EXPECT_EQ(d.insn.displacement, 0x1234);
    }
    {
        const u8 code[] = {0xA9, 0x34}; // truncated in 16-bit mode
        const SnesDecodeOutcome d = decodeSnes(code, sizeof code, 0, true, true);
        EXPECT_FALSE(d.ok);
    }
}

TEST(snes_decoder_covers_all_256_opcodes) {
    for (int op = 0; op < 256; ++op) {
        const u8 code[] = {static_cast<u8>(op), 0x34, 0x12, 0x00};
        for (int widths = 0; widths < 4; ++widths) {
            const bool m16 = (widths & 1) != 0;
            const bool x16 = (widths & 2) != 0;
            const SnesDecodeOutcome d = decodeSnes(code, sizeof code, 0x8000, m16, x16);
            EXPECT_TRUE(d.ok);
            EXPECT_TRUE(d.insn.length >= 1 && d.insn.length <= 4);
            EXPECT_TRUE(d.insn.mnemonic != SnesMnemonic::Count);
        }
    }
}

TEST(snes_disassembler_formats_operands) {
    const u8 code[] = {0xA9, 0x34, 0x12};
    const SnesDecodeOutcome d = decodeSnes(code, sizeof code, 0x8000, true, true);
    EXPECT_TRUE(snesDisassemble(d.insn, 0x8000) == "LDA #$1234");
    const u8 branch[] = {0x10, 0xFE};
    const SnesDecodeOutcome b = decodeSnes(branch, sizeof branch, 0x8000, false, false);
    EXPECT_TRUE(snesDisassemble(b.insn, 0x8000) == "BPL $8000");
    const u8 mvn[] = {0x54, 0x7E, 0x00};
    const SnesDecodeOutcome m = decodeSnes(mvn, sizeof mvn, 0x8000, false, false);
    EXPECT_TRUE(snesDisassemble(m.insn, 0x8000) == "MVN $00,$7E");
}

// ---------------------------------------------------------------------------
// Reset / load / store / addressing
// ---------------------------------------------------------------------------

TEST(snes_cpu_reset_state) {
    CpuEnv env;
    env.boot();
    EXPECT_EQ(env.cpu.e, 1);
    EXPECT_EQ(env.cpu.p, 0x34); // I | M | X
    EXPECT_EQ(env.cpu.s, 0x01FF);
    EXPECT_EQ(env.cpu.pc, 0x8000);
    EXPECT_EQ(env.cpu.pbr, 0);
    EXPECT_EQ(env.cpu.dbr, 0);
    EXPECT_EQ(env.cpu.d, 0);
    EXPECT_EQ(env.cpu.a, 0);
    EXPECT_EQ(env.cpu.x, 0);
    EXPECT_EQ(env.cpu.y, 0);
}

TEST(snes_cpu_lda_sta_8bit_preserves_b_byte) {
    CpuEnv env;
    env.putCode(0x008000, {0xA9, 0x42,       // LDA #$42
                           0x85, 0x10,       // STA $10
                           0xA9, 0x00,       // LDA #$00 (sets Z)
                           0xE8});           // INX (not executed)
    env.boot();
    env.cpu.a = 0xAB00; // B byte = $AB; 8-bit A = $00
    EXPECT_TRUE(env.step(2));
    EXPECT_EQ(env.cpu.a, 0xAB42);
    EXPECT_EQ(env.wram8(0x0010), 0x42);
    EXPECT_EQ(env.cpu.p & kCpuFlagZ, 0);
    EXPECT_EQ(env.cpu.p & kCpuFlagN, 0);
    EXPECT_TRUE(env.step());
    EXPECT_EQ(env.cpu.a, 0xAB00);
    EXPECT_TRUE((env.cpu.p & kCpuFlagZ) != 0);
}

TEST(snes_cpu_lda_sta_16bit_native) {
    CpuEnv env;
    env.putCode(0x008000, {0xA9, 0x34, 0x12,   // LDA #$1234 (M=16)
                           0x8D, 0x00, 0x00});  // STA $0000 (bank 0 -> WRAM mirror)
    env.nativeStart();
    EXPECT_TRUE(env.step(2));
    EXPECT_EQ(env.cpu.a, 0x1234);
    EXPECT_EQ(env.wram8(0x0000), 0x34);
    EXPECT_EQ(env.wram8(0x0001), 0x12);
    EXPECT_EQ(env.cpu.p & kCpuFlagN, 0);
    EXPECT_EQ(env.cpu.p & kCpuFlagZ, 0);
}

TEST(snes_cpu_direct_page_and_indexed_modes) {
    CpuEnv env;
    env.putCode(0x008000, {0xA5, 0x10,       // LDA $10       -> 11
                           0xB5, 0x10,       // LDA $10,X     -> 22
                           0xBD, 0x00, 0x12, // LDA $1200,X   -> 33
                           0xB1, 0x40,       // LDA ($40),Y   -> 44
                           0xA7, 0x20});     // LDA [$20]     -> 55
    env.nativeStart();
    env.cpu.d = 0x0200;
    env.cpu.x = 0x0020;
    env.cpu.y = 0x0010;
    env.wram8(0x0210, 0x11); // direct $10 with D=$0200
    env.wram8(0x0230, 0x22); // direct $10,X -> $0200+$10+$20
    env.wram8(0x1220, 0x33); // absolute $1200,X in bank 0
    env.wram8(0x1310, 0x44); // (dp),Y -> pointer $1300 + Y = $1310
    env.wram8(0x0240, 0x00);
    env.wram8(0x0241, 0x13);
    env.wram8(0x0220, 0x34);
    env.wram8(0x0221, 0x12);
    env.wram8(0x0222, 0x7E);
    env.wram8(0x1234, 0x55); // bank $7E offset $1234 (WRAM bank 0 of 128K)
    EXPECT_TRUE(env.step(1));
    EXPECT_EQ(env.cpu.a & 0xFF, 0x11);
    EXPECT_TRUE(env.step(1));
    EXPECT_EQ(env.cpu.a & 0xFF, 0x22);
    EXPECT_TRUE(env.step(1));
    EXPECT_EQ(env.cpu.a & 0xFF, 0x33);
    EXPECT_TRUE(env.step(1));
    EXPECT_EQ(env.cpu.a & 0xFF, 0x44);
    EXPECT_TRUE(env.step(1));
    EXPECT_EQ(env.cpu.a & 0xFF, 0x55);
}

// ---------------------------------------------------------------------------
// ALU / flags
// ---------------------------------------------------------------------------

TEST(snes_cpu_adc_sbc_binary_flags) {
    CpuEnv env;
    env.putCode(0x008000, {0x18,             // CLC
                           0xA9, 0x7F,       // LDA #$7F
                           0x69, 0x01,       // ADC #$01 -> $80, V=1, N=1, C=0
                           0x38,             // SEC
                           0xA9, 0x80,       // LDA #$80
                           0xE9, 0x01,       // SBC #$01 -> $7F, V=1, C=1
                           0x18,             // CLC
                           0xA9, 0xFF,       // LDA #$FF
                           0x69, 0x01});     // ADC #$01 -> $00, C=1, Z=1
    env.boot();
    EXPECT_TRUE(env.step(3));
    EXPECT_EQ(env.cpu.a & 0xFF, 0x80);
    EXPECT_TRUE((env.cpu.p & kCpuFlagN) != 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagV) != 0);
    EXPECT_EQ(env.cpu.p & kCpuFlagC, 0);
    EXPECT_TRUE(env.step(3));
    EXPECT_EQ(env.cpu.a & 0xFF, 0x7F);
    EXPECT_TRUE((env.cpu.p & kCpuFlagC) != 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagV) != 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagN) == 0);
    EXPECT_TRUE(env.step(3));
    EXPECT_EQ(env.cpu.a & 0xFF, 0x00);
    EXPECT_TRUE((env.cpu.p & kCpuFlagC) != 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagZ) != 0);
}

TEST(snes_cpu_adc_sbc_16bit_native) {
    CpuEnv env;
    env.putCode(0x008000, {0x18,                   // CLC
                           0xA9, 0xFF, 0x7F,       // LDA #$7FFF
                           0x69, 0x01, 0x00,       // ADC #$0001 -> $8000, V=1
                           0x18,                   // CLC
                           0xA9, 0xFF, 0xFF,       // LDA #$FFFF
                           0x69, 0x01, 0x00});     // ADC #$0001 -> $0000, C=1, Z=1
    env.nativeStart();
    EXPECT_TRUE(env.step(3));
    EXPECT_EQ(env.cpu.a, 0x8000);
    EXPECT_TRUE((env.cpu.p & kCpuFlagV) != 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagN) != 0);
    EXPECT_EQ(env.cpu.p & kCpuFlagC, 0);
    EXPECT_TRUE(env.step(3));
    EXPECT_EQ(env.cpu.a, 0x0000);
    EXPECT_TRUE((env.cpu.p & kCpuFlagC) != 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagZ) != 0);
}

TEST(snes_cpu_decimal_adc_sbc) {
    CpuEnv env;
    env.putCode(0x008000, {0xF8,             // SED
                           0x18,             // CLC
                           0xA9, 0x15,       // LDA #$15
                           0x69, 0x27,       // ADC #$27 -> $42
                           0x18,             // CLC
                           0xA9, 0x99,       // LDA #$99
                           0x69, 0x01,       // ADC #$01 -> $00, C=1
                           0x38,             // SEC
                           0xA9, 0x50,       // LDA #$50
                           0xE9, 0x01,       // SBC #$01 -> $49, C=1
                           0x38,             // SEC
                           0xA9, 0x00,       // LDA #$00
                           0xE9, 0x01});     // SBC #$01 -> $99, C=0
    env.boot();
    EXPECT_TRUE(env.step(4));
    EXPECT_EQ(env.cpu.a & 0xFF, 0x42);
    EXPECT_EQ(env.cpu.p & kCpuFlagC, 0);
    EXPECT_TRUE(env.step(3));
    EXPECT_EQ(env.cpu.a & 0xFF, 0x00);
    EXPECT_TRUE((env.cpu.p & kCpuFlagC) != 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagZ) != 0);
    EXPECT_TRUE(env.step(3));
    EXPECT_EQ(env.cpu.a & 0xFF, 0x49);
    EXPECT_TRUE((env.cpu.p & kCpuFlagC) != 0);
    EXPECT_TRUE(env.step(3));
    EXPECT_EQ(env.cpu.a & 0xFF, 0x99);
    EXPECT_EQ(env.cpu.p & kCpuFlagC, 0);
}

TEST(snes_cpu_decimal_16bit_native) {
    CpuEnv env;
    env.putCode(0x008000, {0xF8,                   // SED
                           0x18,                   // CLC
                           0xA9, 0x34, 0x12,       // LDA #$1234
                           0x69, 0x78, 0x56,       // ADC #$5678 -> $6912
                           0x18,                   // CLC
                           0xA9, 0x99, 0x99,       // LDA #$9999
                           0x69, 0x01, 0x00});     // ADC #$0001 -> $0000, C=1
    env.nativeStart();
    EXPECT_TRUE(env.step(4));
    EXPECT_EQ(env.cpu.a, 0x6912);
    EXPECT_EQ(env.cpu.p & kCpuFlagC, 0);
    EXPECT_TRUE(env.step(3));
    EXPECT_EQ(env.cpu.a, 0x0000);
    EXPECT_TRUE((env.cpu.p & kCpuFlagC) != 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagZ) != 0);
}

TEST(snes_cpu_compare_and_bit) {
    CpuEnv env;
    env.putCode(0x008000, {0xA9, 0x10,       // LDA #$10
                           0xC9, 0x10,       // CMP #$10 -> Z=1, C=1
                           0xC9, 0x20,       // CMP #$20 -> Z=0, C=0, N=1
                           0xA9, 0x80,       // LDA #$80 (N=1)
                           0x24, 0x10});     // BIT $10
    env.boot();
    env.wram8(0x0010, 0xC0);
    EXPECT_TRUE(env.step(2));
    EXPECT_TRUE((env.cpu.p & kCpuFlagZ) != 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagC) != 0);
    EXPECT_TRUE(env.step());
    EXPECT_EQ(env.cpu.p & kCpuFlagZ, 0);
    EXPECT_EQ(env.cpu.p & kCpuFlagC, 0);
    EXPECT_TRUE(env.step()); // LDA #$80
    EXPECT_TRUE(env.step()); // BIT $10 ($C0): A&mem = $80, N/V from $C0
    EXPECT_TRUE((env.cpu.p & kCpuFlagZ) == 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagN) != 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagV) != 0);
}

// ---------------------------------------------------------------------------
// Control flow
// ---------------------------------------------------------------------------

TEST(snes_cpu_branches_and_loop) {
    CpuEnv env;
    env.putCode(0x008000, {0xA2, 0x03,       // LDX #$03
                           0xCA,             // loop: DEX
                           0xD0, 0xFD});     // BNE loop (back to $8002)
    env.boot();
    EXPECT_TRUE(env.step(1));
    EXPECT_EQ(env.cpu.x, 3);
    EXPECT_TRUE(env.step(1));
    EXPECT_EQ(env.cpu.x, 2);
    EXPECT_TRUE((env.cpu.p & kCpuFlagZ) == 0);
    EXPECT_TRUE(env.step(1)); // BNE taken -> back to DEX
    EXPECT_EQ(env.cpu.pc, 0x8002);
    EXPECT_TRUE(env.step(1)); // DEX -> 1
    EXPECT_TRUE(env.step(1)); // BNE taken
    EXPECT_TRUE(env.step(1)); // DEX -> 0 (Z=1)
    EXPECT_EQ(env.cpu.pc, 0x8003);
    EXPECT_TRUE((env.cpu.p & kCpuFlagZ) != 0);
    EXPECT_TRUE(env.step(1)); // BNE not taken
    EXPECT_EQ(env.cpu.pc, 0x8005);
}

TEST(snes_cpu_jsr_rts_emulation) {
    CpuEnv env;
    env.putCode(0x008000, {0x20, 0x10, 0x80, // JSR $8010
                           0xEA,             // NOP (return point)
                           0xEA});
    env.putCode(0x008010, {0xA9, 0x55,       // LDA #$55
                           0x60});           // RTS
    env.boot();
    EXPECT_TRUE(env.step()); // JSR
    EXPECT_EQ(env.cpu.pc, 0x8010);
    EXPECT_EQ(env.cpu.s, 0x01FD);
    EXPECT_EQ(env.wram8(0x01FF), 0x80); // pushed return = $8002 (last byte of JSR)
    EXPECT_EQ(env.wram8(0x01FE), 0x02);
    EXPECT_TRUE(env.step()); // LDA #$55
    EXPECT_TRUE(env.step()); // RTS
    EXPECT_EQ(env.cpu.pc, 0x8003);
    EXPECT_EQ(env.cpu.s, 0x01FF);
    EXPECT_EQ(env.cpu.a & 0xFF, 0x55);
}

TEST(snes_cpu_jsl_rtl_native) {
    CpuEnv env;
    env.putCode(0x008000, {0x22, 0x00, 0x90, 0x02, // JSL $02:9000
                           0xEA});
    env.putCode(0x029000, {0xA9, 0x77,             // LDA #$77 (8-bit)
                           0x6B});                 // RTL
    env.nativeStart();
    env.cpu.p = kCpuFlagM | kCpuFlagX; // 8-bit A/X/Y
    EXPECT_TRUE(env.step()); // JSL
    EXPECT_EQ(env.cpu.pbr, 0x02);
    EXPECT_EQ(env.cpu.pc, 0x9000);
    EXPECT_EQ(env.cpu.s, 0x01FC);
    EXPECT_EQ(env.wram8(0x01FF), 0x00); // old PBR
    EXPECT_EQ(env.wram8(0x01FE), 0x80); // return = $8003 (last byte of JSL)
    EXPECT_EQ(env.wram8(0x01FD), 0x03);
    EXPECT_TRUE(env.step()); // LDA #$77
    EXPECT_TRUE(env.step()); // RTL
    EXPECT_EQ(env.cpu.pbr, 0x00);
    EXPECT_EQ(env.cpu.pc, 0x8004);
    EXPECT_EQ(env.cpu.s, 0x01FF);
    EXPECT_EQ(env.cpu.a & 0xFF, 0x77);
}

TEST(snes_cpu_xce_rep_sep_widths) {
    CpuEnv env;
    env.putCode(0x008000, {0x18,       // CLC
                           0xFB,       // XCE -> native mode (C=1)
                           0xC2, 0x30, // REP #$30 -> 16-bit A/X/Y
                           0xE2, 0x30, // SEP #$30 -> 8-bit A/X/Y, I=1
                           0x38,       // SEC
                           0xFB});     // XCE -> back to emulation
    env.boot();
    EXPECT_EQ(env.cpu.e, 1);
    EXPECT_EQ(env.cpu.p, 0x34);
    EXPECT_TRUE(env.step()); // CLC
    EXPECT_TRUE(env.step()); // XCE
    EXPECT_EQ(env.cpu.e, 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagC) != 0); // C gets old E
    EXPECT_TRUE((env.cpu.p & kCpuFlagM) != 0); // still 8-bit
    EXPECT_TRUE((env.cpu.p & kCpuFlagX) != 0);
    EXPECT_TRUE(env.step()); // REP #$30
    EXPECT_EQ(env.cpu.p & (kCpuFlagM | kCpuFlagX), 0);
    EXPECT_TRUE(env.step()); // SEP #$30
    EXPECT_TRUE((env.cpu.p & kCpuFlagM) != 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagX) != 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagI) != 0);
    EXPECT_TRUE(env.step()); // SEC
    EXPECT_TRUE(env.step()); // XCE -> emulation
    EXPECT_EQ(env.cpu.e, 1);
    EXPECT_TRUE((env.cpu.p & kCpuFlagM) != 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagX) != 0);
    EXPECT_EQ(env.cpu.p & kCpuFlagC, 0); // C gets old E (0)
}

TEST(snes_cpu_rep_cannot_clear_mx_in_emulation_mode) {
    CpuEnv env;
    env.putCode(0x008000, {0xC2, 0x30}); // REP #$30 in emulation mode
    env.boot();
    EXPECT_TRUE(env.step());
    EXPECT_EQ(env.cpu.e, 1);
    EXPECT_TRUE((env.cpu.p & kCpuFlagM) != 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagX) != 0);
}

TEST(snes_cpu_mvn_block_move) {
    CpuEnv env;
    env.putCode(0x008000, {0x54, 0x7F, 0x7E}); // MVN src=$7E, dst=$7F
    env.nativeStart();
    env.cpu.x = 0x0000;
    env.cpu.y = 0x1000;
    env.cpu.a = 0x0003; // four bytes
    env.wram8(0x0000, 0x11);
    env.wram8(0x0001, 0x22);
    env.wram8(0x0002, 0x33);
    env.wram8(0x0003, 0x44);
    // Each step repeats the instruction at the same PC while A != $FFFF.
    for (int i = 0; i < 3; ++i) {
        EXPECT_TRUE(env.step());
        EXPECT_EQ(env.cpu.pc, 0x8000);
    }
    EXPECT_EQ(env.cpu.a, 0x0000);
    EXPECT_TRUE(env.step()); // final iteration: A becomes $FFFF, PC advances
    EXPECT_EQ(env.cpu.a, 0xFFFF);
    EXPECT_EQ(env.cpu.pc, 0x8003);
    EXPECT_EQ(env.cpu.dbr, 0x7F);
    EXPECT_EQ(env.cpu.x, 0x0004);
    EXPECT_EQ(env.cpu.y, 0x1004);
    const std::vector<u8>& w = env.bus.wram();
    EXPECT_EQ(w[0x10000 + 0x1000], 0x11);
    EXPECT_EQ(w[0x10000 + 0x1001], 0x22);
    EXPECT_EQ(w[0x10000 + 0x1002], 0x33);
    EXPECT_EQ(w[0x10000 + 0x1003], 0x44);
}

TEST(snes_cpu_mvp_block_move) {
    CpuEnv env;
    env.putCode(0x008000, {0x44, 0x7F, 0x7E}); // MVP src=$7E, dst=$7F
    env.nativeStart();
    env.cpu.x = 0x0003;
    env.cpu.y = 0x1003;
    env.cpu.a = 0x0001; // two bytes, decrementing
    env.wram8(0x0002, 0xAA);
    env.wram8(0x0003, 0xBB);
    EXPECT_TRUE(env.step());
    EXPECT_TRUE(env.step());
    EXPECT_EQ(env.cpu.a, 0xFFFF);
    EXPECT_EQ(env.cpu.pc, 0x8003);
    EXPECT_EQ(env.cpu.x, 0x0001);
    EXPECT_EQ(env.cpu.y, 0x1001);
    EXPECT_EQ(env.bus.wram()[0x10000 + 0x1003], 0xBB);
    EXPECT_EQ(env.bus.wram()[0x10000 + 0x1002], 0xAA);
}

// ---------------------------------------------------------------------------
// Interrupts
// ---------------------------------------------------------------------------

TEST(snes_cpu_nmi_irq_native_rti) {
    CpuEnv env;
    env.put16Rom(0x00FFEA, 0x9000); // native NMI vector
    env.put16Rom(0x00FFEE, 0x9100); // native IRQ vector
    env.putCode(0x009000, {0xA9, 0x7F, 0x40}); // LDA #$7F ; RTI
    env.putCode(0x009100, {0x40});             // RTI
    env.putCode(0x008000, {0xEA});
    env.nativeStart();
    env.cpu.pc = 0x8010;
    env.cpu.p = 0x3C; // I|M|X|D
    env.cpu.d = 0x1234;
    env.cpu.pbr = 0x03;
    env.cpu.dbr = 0x05;
    // NMI is taken regardless of I; decimal mode clears, I sets, PBR -> 0.
    EXPECT_TRUE(snesCpuNmi(env.cpu, env.bus));
    EXPECT_EQ(env.cpu.pc, 0x9000);
    EXPECT_EQ(env.cpu.pbr, 0);
    EXPECT_EQ(env.cpu.p & kCpuFlagD, 0);
    EXPECT_TRUE((env.cpu.p & kCpuFlagI) != 0);
    EXPECT_EQ(env.cpu.s, 0x01FB);
    // Stack: P, PCL, PCH, PBR.
    EXPECT_EQ(env.wram8(0x01FC), 0x3C);
    EXPECT_EQ(env.wram8(0x01FD), 0x10);
    EXPECT_EQ(env.wram8(0x01FE), 0x80);
    EXPECT_EQ(env.wram8(0x01FF), 0x03);
    EXPECT_TRUE(env.step()); // LDA #$7F
    EXPECT_TRUE(env.step()); // RTI
    EXPECT_EQ(env.cpu.pc, 0x8010);
    EXPECT_EQ(env.cpu.pbr, 0x03);
    EXPECT_EQ(env.cpu.p, 0x3C);
    EXPECT_EQ(env.cpu.s, 0x01FF);
    // IRQ is masked while I=1.
    EXPECT_FALSE(snesCpuIrq(env.cpu, env.bus));
    env.cpu.p &= static_cast<u8>(~kCpuFlagI);
    EXPECT_TRUE(snesCpuIrq(env.cpu, env.bus));
    EXPECT_EQ(env.cpu.pc, 0x9100);
}

TEST(snes_cpu_nmi_emulation_pushes_b_clear) {
    CpuEnv env;
    env.put16Rom(0x00FFFA, 0x9000); // emulation NMI vector
    env.putCode(0x009000, {0x40});  // RTI
    env.putCode(0x008000, {0xEA});
    env.boot();
    env.cpu.pc = 0x8123;
    env.cpu.p = 0x34; // I|M|X
    EXPECT_TRUE(snesCpuNmi(env.cpu, env.bus));
    EXPECT_EQ(env.cpu.pc, 0x9000);
    EXPECT_EQ(env.cpu.s, 0x01FC);
    // Emulation pushes PC high, PC low, then P; hardware interrupt pushes
    // B=0, bit5=1.
    EXPECT_EQ(env.wram8(0x01FF), 0x81);
    EXPECT_EQ(env.wram8(0x01FE), 0x23);
    EXPECT_EQ(env.wram8(0x01FD) & 0x30, 0x20);
    EXPECT_EQ(env.wram8(0x01FD) & kCpuFlagI, 0x04);
    EXPECT_TRUE(env.step()); // RTI
    EXPECT_EQ(env.cpu.pc, 0x8123);
    EXPECT_EQ(env.cpu.s, 0x01FF);
}

TEST(snes_cpu_hardware_interrupt_entry_cycles) {
    // Hardware IRQ/NMI entry takes 7 cycles in emulation mode and 8 in native
    // mode (PBR push). Games time mid-visible PPU register writes from H/V-IRQ
    // handlers, so omitting these cycles shifts handler stores earlier by a
    // few dots (Street Fighter's bottom INIDISP force-blank write lands on the
    // wrong side of the HBlank boundary and blanks row 214).
    CpuEnv emuNmi;
    emuNmi.put16Rom(0x00FFFA, 0x9000);
    emuNmi.putCode(0x009000, {0x40}); // RTI
    emuNmi.boot();
    emuNmi.cpu.pc = 0x8123;
    emuNmi.cpu.p = 0x34;
    EXPECT_TRUE(snesCpuNmi(emuNmi.cpu, emuNmi.bus));
    EXPECT_EQ(emuNmi.cpu.cycles, 7u);
    EXPECT_EQ(emuNmi.cpu.totalCycles, 7u);

    CpuEnv emuIrq;
    emuIrq.put16Rom(0x00FFFE, 0x9100);
    emuIrq.putCode(0x009100, {0x40});
    emuIrq.boot();
    emuIrq.cpu.pc = 0x8240;
    emuIrq.cpu.p = 0x30; // I clear -> IRQ accepted
    EXPECT_TRUE(snesCpuIrq(emuIrq.cpu, emuIrq.bus));
    EXPECT_EQ(emuIrq.cpu.cycles, 7u);
    EXPECT_EQ(emuIrq.cpu.totalCycles, 7u);

    CpuEnv natNmi;
    natNmi.put16Rom(0x00FFEA, 0x9000);
    natNmi.putCode(0x009000, {0x40});
    natNmi.nativeStart();
    EXPECT_TRUE(snesCpuNmi(natNmi.cpu, natNmi.bus));
    EXPECT_EQ(natNmi.cpu.cycles, 8u);
    EXPECT_EQ(natNmi.cpu.totalCycles, 8u);

    CpuEnv natIrq;
    natIrq.put16Rom(0x00FFEE, 0x9100);
    natIrq.putCode(0x009100, {0x40});
    natIrq.nativeStart();
    natIrq.cpu.p = kCpuFlagM | kCpuFlagX; // I clear, native mode
    EXPECT_TRUE(snesCpuIrq(natIrq.cpu, natIrq.bus));
    EXPECT_EQ(natIrq.cpu.cycles, 8u);
    EXPECT_EQ(natIrq.cpu.totalCycles, 8u);

    // Software BRK still charges its decoder base cycles exactly once.
    CpuEnv brk;
    brk.put16Rom(0x00FFFE, 0x9000);
    brk.putCode(0x009000, {0x40});
    brk.putCode(0x008000, {0x00, 0xEA});
    brk.boot();
    brk.cpu.p = 0x34;
    EXPECT_TRUE(brk.step());
    EXPECT_EQ(brk.cpu.cycles, 8u);
}

TEST(snes_cpu_brk_and_cop_vectors) {
    CpuEnv env;
    env.put16Rom(0x00FFFE, 0x9000); // emulation IRQ/BRK
    env.put16Rom(0x00FFE4, 0x9100); // native COP
    env.putCode(0x008000, {0x00, 0xEA}); // BRK #$EA
    env.putCode(0x009000, {0x40});       // RTI
    env.boot();
    env.cpu.p = 0x34;
    EXPECT_TRUE(env.step());
    EXPECT_EQ(env.cpu.pc, 0x9000);
    EXPECT_TRUE((env.cpu.p & kCpuFlagI) != 0);
    EXPECT_EQ(env.cpu.s, 0x01FC);
    // BRK pushes PC high, PC low (return address = after the signature byte,
    // $8002) and P with B=1.
    EXPECT_EQ(env.wram8(0x01FF), 0x80);
    EXPECT_EQ(env.wram8(0x01FE), 0x02);
    EXPECT_EQ(env.wram8(0x01FD) & 0x30, 0x30);
    EXPECT_TRUE(env.step()); // RTI
    EXPECT_EQ(env.cpu.pc, 0x8002);

    CpuEnv co;
    co.put16Rom(0x00FFE4, 0x9100); // native COP
    co.putCode(0x008000, {0x02, 0x55}); // COP #$55
    co.putCode(0x009100, {0x40});       // RTI
    co.nativeStart();
    co.cpu.p = kCpuFlagM | kCpuFlagX;
    co.cpu.pc = 0x8000;
    EXPECT_TRUE(co.step());
    EXPECT_EQ(co.cpu.pc, 0x9100);
    // Native pushes PBR, PC high/low (= $8002), P.
    EXPECT_EQ(co.cpu.s, 0x01FB);
    EXPECT_EQ(co.wram8(0x01FF), 0x00);
    EXPECT_EQ(co.wram8(0x01FE), 0x80);
    EXPECT_EQ(co.wram8(0x01FD), 0x02);
    EXPECT_EQ(co.wram8(0x01FC), 0x30);
}

TEST(snes_cpu_wai_and_stp) {
    CpuEnv env;
    env.putCode(0x008000, {0xCB}); // WAI
    env.put16Rom(0x00FFFA, 0x9000);
    env.putCode(0x009000, {0x40});
    env.boot();
    EXPECT_TRUE(env.step());
    EXPECT_EQ(env.cpu.waiting, 1);
    EXPECT_EQ(env.cpu.pc, 0x8001);
    // A step while waiting does not advance PC; NMI wakes it.
    EXPECT_TRUE(env.step());
    EXPECT_EQ(env.cpu.pc, 0x8001);
    EXPECT_TRUE(snesCpuNmi(env.cpu, env.bus));
    EXPECT_EQ(env.cpu.waiting, 0);
    EXPECT_EQ(env.cpu.pc, 0x9000);

    CpuEnv st;
    st.putCode(0x008000, {0xDB}); // STP
    st.boot();
    EXPECT_TRUE(st.step());
    EXPECT_EQ(st.cpu.stopped, 1);
    EXPECT_FALSE(snesCpuNmi(st.cpu, st.bus));
}

// ---------------------------------------------------------------------------
// Real ROM exercise
// ---------------------------------------------------------------------------

TEST(snes_analysis_synthetic_program) {
    CpuEnv env;
    env.putCode(0x008000, {0x20, 0x10, 0x80, // JSR $8010
                           0xDB});             // STP (terminator)
    env.putCode(0x008010, {0xA9, 0x55,       // LDA #$55
                           0x60});           // RTS
    env.bus.loadRaw(env.romData, false, 0);
    const SnesAnalysisResult r = analyzeSnesRom(env.bus);
    EXPECT_TRUE(r.complete);
    EXPECT_EQ(r.instructions, 4);
    EXPECT_EQ(r.blockEntries, 3); // seed + call target + return point
}

TEST(snes_super_mario_world_cpu_smoke_if_present) {
    const std::string path = joinPath(findProjectRoot(), "roms\\Super Mario World (U) [!].smc");
    if (!std::filesystem::exists(toWide(path))) {
        std::printf("  (Super Mario World (U) [!].smc not present; SNES CPU smoke test skipped)\n");
        return;
    }
    SnesRom rom;
    EXPECT_TRUE(rom.load(path));
    SnesBus bus;
    EXPECT_TRUE(bus.load(rom));
    SnesCpuState cpu;
    snesCpuReset(cpu, bus);
    EXPECT_EQ(cpu.pc, 0x8000);
    // Boot code starts with SEI/CLC/XCE/REP #$30... Execute a bounded slice
    // with the placeholder MMIO region (registers read 0) just to prove the
    // frontend decodes and executes real commercial code without faulting.
    const SnesStepResult r = snesCpuRun(cpu, 2000);
    EXPECT_TRUE(r.ok);
    EXPECT_TRUE(r.instructions > 1000);

    const SnesAnalysisResult analysis = analyzeSnesRom(bus);
    std::printf("  SMW analysis: %u instructions, %u block entries, %u indirect sites, %u issues (%s)\n",
                analysis.instructions, analysis.blockEntries, analysis.indirectSites,
                static_cast<unsigned>(analysis.issues.size()),
                analysis.complete ? "COMPLETE" : "INCOMPLETE");
    EXPECT_TRUE(analysis.instructions > 1000);
    EXPECT_TRUE(analysis.blockEntries > 100);
}
