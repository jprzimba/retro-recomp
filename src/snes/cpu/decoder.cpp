#include "snes/cpu/decoder.h"
#include "snes/bus.h"
#include <cstring>

namespace RetroRecomp::snes {
namespace {

struct OpInfo {
    SnesMnemonic mnemonic;
    SnesAddrMode mode;
    SnesImmSize imm;
    u8 cycles;
};

#define OP(m, a, i, c) { SnesMnemonic::m, SnesAddrMode::a, SnesImmSize::i, c }

// Full 65C816 opcode map (WDC datasheet). Operand widths marked M/X depend on
// the accumulator/index width flags at execution time.
const OpInfo kOps[256] = {
    // 0x00
    OP(Brk, Immediate, Byte, 8),        OP(Ora, DirectIndirectX, None, 6),
    OP(Cop, Immediate, Byte, 8),        OP(Ora, StackRelative, None, 4),
    OP(Tsb, Direct, None, 5),           OP(Ora, Direct, None, 3),
    OP(Asl, Direct, None, 5),           OP(Ora, DirectIndirectLong, None, 5),
    OP(Php, Implied, None, 3),          OP(Ora, Immediate, M, 2),
    OP(Asl, Accumulator, None, 2),      OP(Phd, Implied, None, 4),
    OP(Tsb, Absolute, None, 6),         OP(Ora, Absolute, None, 4),
    OP(Asl, Absolute, None, 6),         OP(Ora, AbsoluteLong, None, 5),
    // 0x10
    OP(Bpl, Relative8, None, 2),        OP(Ora, DirectIndirectY, None, 5),
    OP(Ora, DirectIndirect, None, 5),   OP(Ora, StackRelativeIndirectY, None, 7),
    OP(Trb, Direct, None, 5),           OP(Ora, DirectX, None, 4),
    OP(Asl, DirectX, None, 6),          OP(Ora, DirectIndirectLongY, None, 6),
    OP(Clc, Implied, None, 2),          OP(Ora, AbsoluteY, None, 4),
    OP(Inc, Accumulator, None, 2),      OP(Tcs, Implied, None, 2),
    OP(Trb, Absolute, None, 6),         OP(Ora, AbsoluteX, None, 4),
    OP(Asl, AbsoluteX, None, 7),        OP(Ora, AbsoluteLongX, None, 6),
    // 0x20
    OP(Jsr, Absolute, None, 6),         OP(And, DirectIndirectX, None, 6),
    OP(Jsl, AbsoluteLong, None, 8),     OP(And, StackRelative, None, 4),
    OP(Bit, Direct, None, 3),           OP(And, Direct, None, 3),
    OP(Rol, Direct, None, 5),           OP(And, DirectIndirectLong, None, 5),
    OP(Plp, Implied, None, 4),          OP(And, Immediate, M, 2),
    OP(Rol, Accumulator, None, 2),      OP(Pld, Implied, None, 5),
    OP(Bit, Absolute, None, 4),         OP(And, Absolute, None, 4),
    OP(Rol, Absolute, None, 6),         OP(And, AbsoluteLong, None, 5),
    // 0x30
    OP(Bmi, Relative8, None, 2),        OP(And, DirectIndirectY, None, 5),
    OP(And, DirectIndirect, None, 5),   OP(And, StackRelativeIndirectY, None, 7),
    OP(Bit, DirectX, None, 4),          OP(And, DirectX, None, 4),
    OP(Rol, DirectX, None, 6),          OP(And, DirectIndirectLongY, None, 6),
    OP(Sec, Implied, None, 2),          OP(And, AbsoluteY, None, 4),
    OP(Dec, Accumulator, None, 2),      OP(Tsc, Implied, None, 2),
    OP(Bit, AbsoluteX, None, 4),        OP(And, AbsoluteX, None, 4),
    OP(Rol, AbsoluteX, None, 7),        OP(And, AbsoluteLongX, None, 6),
    // 0x40
    OP(Rti, Implied, None, 6),          OP(Eor, DirectIndirectX, None, 6),
    OP(Wdm, Immediate, Byte, 2),        OP(Eor, StackRelative, None, 4),
    OP(Mvp, BlockMove, None, 7),        OP(Eor, Direct, None, 3),
    OP(Lsr, Direct, None, 5),           OP(Eor, DirectIndirectLong, None, 5),
    OP(Pha, Implied, None, 3),          OP(Eor, Immediate, M, 2),
    OP(Lsr, Accumulator, None, 2),      OP(Phk, Implied, None, 3),
    OP(Jmp, Absolute, None, 3),         OP(Eor, Absolute, None, 4),
    OP(Lsr, Absolute, None, 6),         OP(Eor, AbsoluteLong, None, 5),
    // 0x50
    OP(Bvc, Relative8, None, 2),        OP(Eor, DirectIndirectY, None, 5),
    OP(Eor, DirectIndirect, None, 5),   OP(Eor, StackRelativeIndirectY, None, 7),
    OP(Mvn, BlockMove, None, 7),        OP(Eor, DirectX, None, 4),
    OP(Lsr, DirectX, None, 6),          OP(Eor, DirectIndirectLongY, None, 6),
    OP(Cli, Implied, None, 2),          OP(Eor, AbsoluteY, None, 4),
    OP(Phy, Implied, None, 3),          OP(Tcd, Implied, None, 2),
    OP(Jml, AbsoluteLong, None, 4),     OP(Eor, AbsoluteX, None, 4),
    OP(Lsr, AbsoluteX, None, 7),        OP(Eor, AbsoluteLongX, None, 6),
    // 0x60
    OP(Rts, Implied, None, 6),          OP(Adc, DirectIndirectX, None, 6),
    OP(Per, Relative16, None, 6),       OP(Adc, StackRelative, None, 4),
    OP(Stz, Direct, None, 3),           OP(Adc, Direct, None, 3),
    OP(Ror, Direct, None, 5),           OP(Adc, DirectIndirectLong, None, 5),
    OP(Pla, Implied, None, 4),          OP(Adc, Immediate, M, 2),
    OP(Ror, Accumulator, None, 2),      OP(Rtl, Implied, None, 6),
    OP(Jmp, AbsoluteIndirect, None, 5), OP(Adc, Absolute, None, 4),
    OP(Ror, Absolute, None, 6),         OP(Adc, AbsoluteLong, None, 5),
    // 0x70
    OP(Bvs, Relative8, None, 2),        OP(Adc, DirectIndirectY, None, 5),
    OP(Adc, DirectIndirect, None, 5),   OP(Adc, StackRelativeIndirectY, None, 7),
    OP(Stz, DirectX, None, 4),          OP(Adc, DirectX, None, 4),
    OP(Ror, DirectX, None, 6),          OP(Adc, DirectIndirectLongY, None, 6),
    OP(Sei, Implied, None, 2),          OP(Adc, AbsoluteY, None, 4),
    OP(Ply, Implied, None, 4),          OP(Tdc, Implied, None, 2),
    OP(Jmp, AbsoluteIndirectX, None, 6), OP(Adc, AbsoluteX, None, 4),
    OP(Ror, AbsoluteX, None, 7),        OP(Adc, AbsoluteLongX, None, 6),
    // 0x80
    OP(Bra, Relative8, None, 3),        OP(Sta, DirectIndirectX, None, 6),
    OP(Brl, Relative16, None, 4),       OP(Sta, StackRelative, None, 4),
    OP(Sty, Direct, None, 3),           OP(Sta, Direct, None, 3),
    OP(Stx, Direct, None, 3),           OP(Sta, DirectIndirectLong, None, 5),
    OP(Dey, Implied, None, 2),          OP(Bit, Immediate, M, 2),
    OP(Txa, Implied, None, 2),          OP(Phb, Implied, None, 3),
    OP(Sty, Absolute, None, 4),         OP(Sta, Absolute, None, 4),
    OP(Stx, Absolute, None, 4),         OP(Sta, AbsoluteLong, None, 5),
    // 0x90
    OP(Bcc, Relative8, None, 2),        OP(Sta, DirectIndirectY, None, 6),
    OP(Sta, DirectIndirect, None, 5),   OP(Sta, StackRelativeIndirectY, None, 7),
    OP(Sty, DirectX, None, 4),          OP(Sta, DirectX, None, 4),
    OP(Stx, DirectY, None, 4),          OP(Sta, DirectIndirectLongY, None, 6),
    OP(Tya, Implied, None, 2),          OP(Sta, AbsoluteY, None, 5),
    OP(Txs, Implied, None, 2),          OP(Txy, Implied, None, 2),
    OP(Stz, Absolute, None, 4),         OP(Sta, AbsoluteX, None, 5),
    OP(Stz, AbsoluteX, None, 5),        OP(Sta, AbsoluteLongX, None, 6),
    // 0xA0
    OP(Ldy, Immediate, X, 2),           OP(Lda, DirectIndirectX, None, 6),
    OP(Ldx, Immediate, X, 2),           OP(Lda, StackRelative, None, 4),
    OP(Ldy, Direct, None, 3),           OP(Lda, Direct, None, 3),
    OP(Ldx, Direct, None, 3),           OP(Lda, DirectIndirectLong, None, 5),
    OP(Tay, Implied, None, 2),          OP(Lda, Immediate, M, 2),
    OP(Tax, Implied, None, 2),          OP(Plb, Implied, None, 4),
    OP(Ldy, Absolute, None, 4),         OP(Lda, Absolute, None, 4),
    OP(Ldx, Absolute, None, 4),         OP(Lda, AbsoluteLong, None, 5),
    // 0xB0
    OP(Bcs, Relative8, None, 2),        OP(Lda, DirectIndirectY, None, 5),
    OP(Lda, DirectIndirect, None, 5),   OP(Lda, StackRelativeIndirectY, None, 7),
    OP(Ldy, DirectX, None, 4),          OP(Lda, DirectX, None, 4),
    OP(Ldx, DirectY, None, 4),          OP(Lda, DirectIndirectLongY, None, 6),
    OP(Clv, Implied, None, 2),          OP(Lda, AbsoluteY, None, 4),
    OP(Tsx, Implied, None, 2),          OP(Tyx, Implied, None, 2),
    OP(Ldy, AbsoluteX, None, 4),        OP(Lda, AbsoluteX, None, 4),
    OP(Ldx, AbsoluteY, None, 4),        OP(Lda, AbsoluteLongX, None, 6),
    // 0xC0
    OP(Cpy, Immediate, X, 2),           OP(Cmp, DirectIndirectX, None, 6),
    OP(Rep, Immediate, Byte, 3),        OP(Cmp, StackRelative, None, 4),
    OP(Cpy, Direct, None, 3),           OP(Cmp, Direct, None, 3),
    OP(Dec, Direct, None, 5),           OP(Cmp, DirectIndirectLong, None, 5),
    OP(Iny, Implied, None, 2),          OP(Cmp, Immediate, M, 2),
    OP(Dex, Implied, None, 2),          OP(Wai, Implied, None, 3),
    OP(Cpy, Absolute, None, 4),         OP(Cmp, Absolute, None, 4),
    OP(Dec, Absolute, None, 6),         OP(Cmp, AbsoluteLong, None, 5),
    // 0xD0
    OP(Bne, Relative8, None, 2),        OP(Cmp, DirectIndirectY, None, 5),
    OP(Cmp, DirectIndirect, None, 5),   OP(Cmp, StackRelativeIndirectY, None, 7),
    OP(Pei, Direct, None, 6),           OP(Cmp, DirectX, None, 4),
    OP(Dec, DirectX, None, 6),          OP(Cmp, DirectIndirectLongY, None, 6),
    OP(Cld, Implied, None, 2),          OP(Cmp, AbsoluteY, None, 4),
    OP(Phx, Implied, None, 3),          OP(Stp, Implied, None, 3),
    OP(Jml, AbsoluteIndirectLong, None, 6), OP(Cmp, AbsoluteX, None, 4),
    OP(Dec, AbsoluteX, None, 7),        OP(Cmp, AbsoluteLongX, None, 6),
    // 0xE0
    OP(Cpx, Immediate, X, 2),           OP(Sbc, DirectIndirectX, None, 6),
    OP(Sep, Immediate, Byte, 3),        OP(Sbc, StackRelative, None, 4),
    OP(Cpx, Direct, None, 3),           OP(Sbc, Direct, None, 3),
    OP(Inc, Direct, None, 5),           OP(Sbc, DirectIndirectLong, None, 5),
    OP(Inx, Implied, None, 2),          OP(Sbc, Immediate, M, 2),
    OP(Nop, Implied, None, 2),          OP(Xba, Implied, None, 3),
    OP(Cpx, Absolute, None, 4),         OP(Sbc, Absolute, None, 4),
    OP(Inc, Absolute, None, 6),         OP(Sbc, AbsoluteLong, None, 5),
    // 0xF0
    OP(Beq, Relative8, None, 2),        OP(Sbc, DirectIndirectY, None, 5),
    OP(Sbc, DirectIndirect, None, 5),   OP(Sbc, StackRelativeIndirectY, None, 7),
    OP(Pea, Absolute, None, 5),         OP(Sbc, DirectX, None, 4),
    OP(Inc, DirectX, None, 6),          OP(Sbc, DirectIndirectLongY, None, 6),
    OP(Sed, Implied, None, 2),          OP(Sbc, AbsoluteY, None, 4),
    OP(Plx, Implied, None, 4),          OP(Xce, Implied, None, 2),
    OP(Jsr, AbsoluteIndirectX, None, 8), OP(Sbc, AbsoluteX, None, 4),
    OP(Inc, AbsoluteX, None, 7),        OP(Sbc, AbsoluteLongX, None, 6),
};

#undef OP

u8 operandByteCount(const OpInfo& info, bool m16, bool x16) {
    switch (info.mode) {
    case SnesAddrMode::Implied:
    case SnesAddrMode::Accumulator:
        return 0;
    case SnesAddrMode::Immediate:
        if (info.imm == SnesImmSize::Byte) return 1;
        if (info.imm == SnesImmSize::M) return m16 ? 2 : 1;
        return x16 ? 2 : 1;
    case SnesAddrMode::Direct:
    case SnesAddrMode::DirectX:
    case SnesAddrMode::DirectY:
    case SnesAddrMode::DirectIndirect:
    case SnesAddrMode::DirectIndirectX:
    case SnesAddrMode::DirectIndirectY:
    case SnesAddrMode::DirectIndirectLong:
    case SnesAddrMode::DirectIndirectLongY:
    case SnesAddrMode::StackRelative:
    case SnesAddrMode::StackRelativeIndirectY:
    case SnesAddrMode::Relative8:
        return 1;
    case SnesAddrMode::Absolute:
    case SnesAddrMode::AbsoluteX:
    case SnesAddrMode::AbsoluteY:
    case SnesAddrMode::AbsoluteIndirect:
    case SnesAddrMode::AbsoluteIndirectX:
    case SnesAddrMode::AbsoluteIndirectLong:
    case SnesAddrMode::Relative16:
    case SnesAddrMode::BlockMove:
        return 2;
    case SnesAddrMode::AbsoluteLong:
    case SnesAddrMode::AbsoluteLongX:
        return 3;
    }
    return 0;
}

} // namespace

SnesDecodeOutcome decodeSnes(const u8* code, size_t size, u16 pc, bool m16, bool x16) {
    SnesDecodeOutcome out;
    if (!code || size == 0) {
        out.error = "no instruction bytes";
        return out;
    }
    const u8 opcode = code[0];
    const OpInfo& info = kOps[opcode];
    const u8 operandBytes = operandByteCount(info, m16, x16);
    const u8 length = static_cast<u8>(1 + operandBytes);
    SnesInsn& insn = out.insn;
    insn.mnemonic = info.mnemonic;
    insn.mode = info.mode;
    insn.immSize = info.imm;
    insn.opcode = opcode;
    insn.length = length;
    insn.cycles = info.cycles;
    if (size < length) {
        out.error = "truncated instruction";
        return out;
    }
    u32 operand = 0;
    for (u8 i = 0; i < operandBytes; ++i)
        operand |= static_cast<u32>(code[1 + i]) << (8 * i);
    insn.operand = operand;
    if (info.mode == SnesAddrMode::Relative8) {
        insn.displacement = static_cast<s8>(operand & 0xFF);
    } else if (info.mode == SnesAddrMode::Relative16) {
        insn.displacement = static_cast<s16>(operand & 0xFFFF);
    }
    insn.wide = (info.mode == SnesAddrMode::Immediate) &&
                ((info.imm == SnesImmSize::M && m16) || (info.imm == SnesImmSize::X && x16));
    (void)pc;
    out.ok = true;
    return out;
}

SnesDecodeOutcome decodeSnesAt(const SnesBus& bus, u8 pbr, u16 pc, bool m16, bool x16) {
    // A 65C816 instruction never crosses a 64 KiB bank boundary: the 4 bytes
    // are fetched with bank-relative wrapping (only relevant at $FFFC-$FFFF,
    // where the operand would wrap to $0000).
    u8 bytes[4] = {0, 0, 0, 0};
    for (u32 i = 0; i < 4; ++i) {
        const u32 addr = (static_cast<u32>(pbr) << 16) | ((pc + i) & 0xFFFF);
        bytes[i] = bus.read(addr); // works for ROM and WRAM-executed code
    }
    return decodeSnes(bytes, 4, pc, m16, x16);
}

const char* snesMnemonicName(SnesMnemonic m) {
    switch (m) {
    case SnesMnemonic::Adc: return "ADC";
    case SnesMnemonic::And: return "AND";
    case SnesMnemonic::Asl: return "ASL";
    case SnesMnemonic::Bcc: return "BCC";
    case SnesMnemonic::Bcs: return "BCS";
    case SnesMnemonic::Beq: return "BEQ";
    case SnesMnemonic::Bit: return "BIT";
    case SnesMnemonic::Bmi: return "BMI";
    case SnesMnemonic::Bne: return "BNE";
    case SnesMnemonic::Bpl: return "BPL";
    case SnesMnemonic::Bra: return "BRA";
    case SnesMnemonic::Brk: return "BRK";
    case SnesMnemonic::Brl: return "BRL";
    case SnesMnemonic::Bvc: return "BVC";
    case SnesMnemonic::Bvs: return "BVS";
    case SnesMnemonic::Clc: return "CLC";
    case SnesMnemonic::Cld: return "CLD";
    case SnesMnemonic::Cli: return "CLI";
    case SnesMnemonic::Clv: return "CLV";
    case SnesMnemonic::Cmp: return "CMP";
    case SnesMnemonic::Cop: return "COP";
    case SnesMnemonic::Cpx: return "CPX";
    case SnesMnemonic::Cpy: return "CPY";
    case SnesMnemonic::Dec: return "DEC";
    case SnesMnemonic::Dex: return "DEX";
    case SnesMnemonic::Dey: return "DEY";
    case SnesMnemonic::Eor: return "EOR";
    case SnesMnemonic::Inc: return "INC";
    case SnesMnemonic::Inx: return "INX";
    case SnesMnemonic::Iny: return "INY";
    case SnesMnemonic::Jml: return "JML";
    case SnesMnemonic::Jmp: return "JMP";
    case SnesMnemonic::Jsl: return "JSL";
    case SnesMnemonic::Jsr: return "JSR";
    case SnesMnemonic::Lda: return "LDA";
    case SnesMnemonic::Ldx: return "LDX";
    case SnesMnemonic::Ldy: return "LDY";
    case SnesMnemonic::Lsr: return "LSR";
    case SnesMnemonic::Mvn: return "MVN";
    case SnesMnemonic::Mvp: return "MVP";
    case SnesMnemonic::Nop: return "NOP";
    case SnesMnemonic::Ora: return "ORA";
    case SnesMnemonic::Pea: return "PEA";
    case SnesMnemonic::Pei: return "PEI";
    case SnesMnemonic::Per: return "PER";
    case SnesMnemonic::Pha: return "PHA";
    case SnesMnemonic::Phb: return "PHB";
    case SnesMnemonic::Phd: return "PHD";
    case SnesMnemonic::Phk: return "PHK";
    case SnesMnemonic::Php: return "PHP";
    case SnesMnemonic::Phx: return "PHX";
    case SnesMnemonic::Phy: return "PHY";
    case SnesMnemonic::Pla: return "PLA";
    case SnesMnemonic::Plb: return "PLB";
    case SnesMnemonic::Pld: return "PLD";
    case SnesMnemonic::Plp: return "PLP";
    case SnesMnemonic::Plx: return "PLX";
    case SnesMnemonic::Ply: return "PLY";
    case SnesMnemonic::Rep: return "REP";
    case SnesMnemonic::Rol: return "ROL";
    case SnesMnemonic::Ror: return "ROR";
    case SnesMnemonic::Rti: return "RTI";
    case SnesMnemonic::Rtl: return "RTL";
    case SnesMnemonic::Rts: return "RTS";
    case SnesMnemonic::Sbc: return "SBC";
    case SnesMnemonic::Sec: return "SEC";
    case SnesMnemonic::Sed: return "SED";
    case SnesMnemonic::Sei: return "SEI";
    case SnesMnemonic::Sep: return "SEP";
    case SnesMnemonic::Sta: return "STA";
    case SnesMnemonic::Stp: return "STP";
    case SnesMnemonic::Stx: return "STX";
    case SnesMnemonic::Sty: return "STY";
    case SnesMnemonic::Stz: return "STZ";
    case SnesMnemonic::Tax: return "TAX";
    case SnesMnemonic::Tay: return "TAY";
    case SnesMnemonic::Tcd: return "TCD";
    case SnesMnemonic::Tcs: return "TCS";
    case SnesMnemonic::Tdc: return "TDC";
    case SnesMnemonic::Trb: return "TRB";
    case SnesMnemonic::Tsb: return "TSB";
    case SnesMnemonic::Tsc: return "TSC";
    case SnesMnemonic::Tsx: return "TSX";
    case SnesMnemonic::Txa: return "TXA";
    case SnesMnemonic::Txs: return "TXS";
    case SnesMnemonic::Txy: return "TXY";
    case SnesMnemonic::Tya: return "TYA";
    case SnesMnemonic::Tyx: return "TYX";
    case SnesMnemonic::Wai: return "WAI";
    case SnesMnemonic::Wdm: return "WDM";
    case SnesMnemonic::Xba: return "XBA";
    case SnesMnemonic::Xce: return "XCE";
    case SnesMnemonic::Count: break;
    }
    return "???";
}

const char* snesAddressModeName(SnesAddrMode m) {
    switch (m) {
    case SnesAddrMode::Implied: return "implied";
    case SnesAddrMode::Accumulator: return "accumulator";
    case SnesAddrMode::Immediate: return "immediate";
    case SnesAddrMode::Direct: return "direct";
    case SnesAddrMode::DirectX: return "direct,X";
    case SnesAddrMode::DirectY: return "direct,Y";
    case SnesAddrMode::DirectIndirect: return "(direct)";
    case SnesAddrMode::DirectIndirectX: return "(direct,X)";
    case SnesAddrMode::DirectIndirectY: return "(direct),Y";
    case SnesAddrMode::DirectIndirectLong: return "[direct]";
    case SnesAddrMode::DirectIndirectLongY: return "[direct],Y";
    case SnesAddrMode::Absolute: return "absolute";
    case SnesAddrMode::AbsoluteX: return "absolute,X";
    case SnesAddrMode::AbsoluteY: return "absolute,Y";
    case SnesAddrMode::AbsoluteLong: return "long";
    case SnesAddrMode::AbsoluteLongX: return "long,X";
    case SnesAddrMode::AbsoluteIndirect: return "(absolute)";
    case SnesAddrMode::AbsoluteIndirectX: return "(absolute,X)";
    case SnesAddrMode::AbsoluteIndirectLong: return "[absolute]";
    case SnesAddrMode::StackRelative: return "stack,S";
    case SnesAddrMode::StackRelativeIndirectY: return "(stack,S),Y";
    case SnesAddrMode::Relative8: return "relative";
    case SnesAddrMode::Relative16: return "relative long";
    case SnesAddrMode::BlockMove: return "block move";
    }
    return "?";
}

} // namespace RetroRecomp::snes
