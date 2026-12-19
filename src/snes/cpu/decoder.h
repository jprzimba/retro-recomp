#pragma once
// WDC 65C816 instruction decoder.
//
// Single source of truth for SNES instruction encodings: the static analyzer,
// disassembler and reference interpreter all decode through this module. The
// decoder only reads the instruction bytes; M/X-dependent immediate lengths
// come from the caller's flag state (8-bit at reset, tracked by the analyzer).
#include "common/types.h"
#include <string>

namespace RetroRecomp::snes {

enum class SnesMnemonic : u8 {
    Adc,
    And,
    Asl,
    Bcc,
    Bcs,
    Beq,
    Bit,
    Bmi,
    Bne,
    Bpl,
    Bra,
    Brk,
    Brl,
    Bvc,
    Bvs,
    Clc,
    Cld,
    Cli,
    Clv,
    Cmp,
    Cop,
    Cpx,
    Cpy,
    Dec,
    Dex,
    Dey,
    Eor,
    Inc,
    Inx,
    Iny,
    Jml,
    Jmp,
    Jsl,
    Jsr,
    Lda,
    Ldx,
    Ldy,
    Lsr,
    Mvn,
    Mvp,
    Nop,
    Ora,
    Pea,
    Pei,
    Per,
    Pha,
    Phb,
    Phd,
    Phk,
    Php,
    Phx,
    Phy,
    Pla,
    Plb,
    Pld,
    Plp,
    Plx,
    Ply,
    Rep,
    Rol,
    Ror,
    Rti,
    Rtl,
    Rts,
    Sbc,
    Sec,
    Sed,
    Sei,
    Sep,
    Sta,
    Stp,
    Stx,
    Sty,
    Stz,
    Tax,
    Tay,
    Tcd,
    Tcs,
    Tdc,
    Trb,
    Tsb,
    Tsc,
    Tsx,
    Txa,
    Txs,
    Txy,
    Tya,
    Tyx,
    Wai,
    Wdm,
    Xba,
    Xce,
    Count
};

enum class SnesAddrMode : u8 {
    Implied,
    Accumulator,
    Immediate, // data width from SnesImmSize (Byte / M / X)
    Direct, // dp
    DirectX, // dp,X
    DirectY, // dp,Y
    DirectIndirect, // (dp)
    DirectIndirectX, // (dp,X)
    DirectIndirectY, // (dp),Y
    DirectIndirectLong, // [dp]
    DirectIndirectLongY, // [dp],Y
    Absolute, // addr
    AbsoluteX, // addr,X
    AbsoluteY, // addr,Y
    AbsoluteLong, // long
    AbsoluteLongX, // long,X
    AbsoluteIndirect, // (addr) - JMP
    AbsoluteIndirectX, // (addr,X) - JMP/JSR
    AbsoluteIndirectLong, // [addr] - JML
    StackRelative, // d,S
    StackRelativeIndirectY, // (d,S),Y
    Relative8, // branch rel8
    Relative16, // BRL/PER rel16
    BlockMove, // MVN/MVP
};

enum class SnesImmSize : u8 { None,
                              Byte,
                              M,
                              X };

struct SnesInsn {
    SnesMnemonic mnemonic = SnesMnemonic::Nop;
    SnesAddrMode mode = SnesAddrMode::Implied;
    SnesImmSize immSize = SnesImmSize::None;
    u8 opcode = 0;
    u8 length = 0; // total instruction length in bytes (1-4)
    u32 operand = 0; // little-endian operand bytes, zero-extended
    s32 displacement = 0; // signed relative displacement for branch modes
    bool wide = false; // immediate/data operand is 16-bit for the given flags
    u8 cycles = 0; // approximate base cycles (no page-cross penalties)
};

struct SnesDecodeOutcome {
    bool ok = false;
    std::string error;
    SnesInsn insn;
};

// Decodes one instruction from `code` (the bytes at `pc` in the current
// program bank). `m16`/`x16` select 16-bit accumulator / index widths for
// M/X-sized immediates. Returns ok=false and a message when the bytes are
// truncated before the full instruction is available.
SnesDecodeOutcome decodeSnes(const u8* code, size_t size, u16 pc, bool m16, bool x16);

// Same, fetching bytes through the ROM map at PBR:PC and tracking the wrap at
// the 64 KiB bank boundary (only used by analysis/tools on ROM bytes).
SnesDecodeOutcome decodeSnesAt(const class SnesBus& bus, u8 pbr, u16 pc, bool m16, bool x16);

const char* snesMnemonicName(SnesMnemonic m);
const char* snesAddressModeName(SnesAddrMode m);

} // namespace RetroRecomp::snes
