#pragma once
// Motorola 68000 instruction decoder.
//
// The decoder is shared by the static analyzer, the recompiler (68000 -> IR)
// and the disassembler tool. It performs no execution and does not require a
// ROM image larger than the instruction it decodes.
#include "common/types.h"
#include <string>
#include <vector>

namespace RetroRecomp::m68k {

enum class EaKind : u8 {
    None,
    Dn, // Data register
    An, // Address register
    Indirect, // (An)
    PostInc, // (An)+
    PreDec, // -(An)
    Disp, // d16(An)
    Index, // d8(An,Xn)
    AbsW, // (xxx).W
    AbsL, // (xxx).L
    PcDisp, // d16(PC)
    PcIndex, // d8(PC,Xn)
    Imm // #imm
};

struct Ea {
    EaKind kind = EaKind::None;
    u8 reg = 0;
    s32 disp = 0;
    u8 indexReg = 0;
    bool indexIsAn = false;
    bool indexIsLong = false;
    u8 scale = 1;
    u32 value = 0; // absolute address or immediate
    bool altSp = false; // A7 byte accesses are word-aligned

    bool isMemory() const {
        switch (kind) {
        case EaKind::Indirect:
        case EaKind::PostInc:
        case EaKind::PreDec:
        case EaKind::Disp:
        case EaKind::Index:
        case EaKind::AbsW:
        case EaKind::AbsL:
        case EaKind::PcDisp:
        case EaKind::PcIndex:
            return true;
        default: return false;
        }
    }
    bool isRegister() const { return kind == EaKind::Dn || kind == EaKind::An; }
};

enum class Condition : u8 {
    T = 0,
    F = 1,
    HI = 2,
    LS = 3,
    CC = 4,
    CS = 5,
    NE = 6,
    EQ = 7,
    VC = 8,
    VS = 9,
    PL = 10,
    MI = 11,
    GE = 12,
    LT = 13,
    GT = 14,
    LE = 15
};

enum class Mnemonic : u8 {
    Illegal,
    Move,
    MoveA,
    MoveQ,
    MoveM,
    MoveP,
    MoveFromSR,
    MoveFromCCR,
    MoveToSR,
    MoveToCCR,
    MoveUSP,
    Exg,
    Add,
    AddA,
    AddI,
    AddQ,
    AddX,
    Sub,
    SubA,
    SubI,
    SubQ,
    SubX,
    Cmp,
    CmpA,
    CmpI,
    CmpM,
    And,
    AndI,
    AndIToCCR,
    AndIToSR,
    Or,
    OrI,
    OrIToCCR,
    OrIToSR,
    Eor,
    EorI,
    EorIToCCR,
    EorIToSR,
    Neg,
    NegX,
    Not,
    Clr,
    Tst,
    Ext,
    Swap,
    MulU,
    MulS,
    DivU,
    DivS,
    Abcd,
    Sbcd,
    Nbcd,
    Tas,
    Btst,
    Bset,
    Bclr,
    Bchg,
    Asl,
    Asr,
    Lsl,
    Lsr,
    Rol,
    Ror,
    Roxl,
    Roxr,
    Bcc,
    Bra,
    Bsr,
    DBcc,
    Scc,
    Jmp,
    Jsr,
    Rts,
    Rte,
    Rtr,
    Link,
    Unlk,
    Pea,
    Lea,
    Nop,
    Stop,
    Trap,
    TrapV,
    Reset,
    Chk,
    LineA,
    LineF,
    Count
};

enum class DecodeStatus : u8 { Ok,
                               Truncated,
                               Unknown,
                               Unsupported };

struct Insn {
    Mnemonic mnemonic = Mnemonic::Illegal;
    Condition cond = Condition::T;
    u8 size = 0; // 1, 2, 4 bytes; 0 for unsized
    bool sized = false;
    Ea a; // source / first operand
    Ea b; // destination / second operand
    u32 immediate = 0; // immediate data or shift count
    u16 regMask = 0; // MOVEM register mask
    u8 reg = 0; // auxiliary register (bit number, USP, TRAP vector)
    u8 vector = 0;
    bool toMemory = false; // MOVEM / MOVEP / MOVE USP direction
    bool effectiveAddressOnly = false;
    u32 branchDisp = 0;
    u32 target = 0;
    u32 address = 0;
    u16 opcode = 0;
    u8 length = 0; // total instruction length in bytes
    u32 cycles = 0; // approximate 68000 cycles
};

struct DecodeOutcome {
    DecodeStatus status = DecodeStatus::Truncated;
    std::string message;
    Insn insn;
};

// Decode one instruction at `addr` from `rom` (big-endian image). `memBase`
// is the guest address of byte 0 of the image; ROM images use 0, while code
// executing from work RAM passes the RAM window base so that absolute target
// computation still sees real 68000 addresses.
DecodeOutcome decode(const u8* rom, size_t size, u32 addr, u32 memBase = 0);
DecodeOutcome decodeWord(const u8* rom, size_t size, u32 addr, u16 opcode, u32 memBase = 0);

const char* mnemonicName(Mnemonic m);
const char* conditionName(Condition c);
// Size suffix ('B','W','L') or '\0'.
char sizeSuffix(u8 size);

// Approximate cycle count for an already decoded instruction (68000, ROM execution).
u32 estimateCycles(const Insn& insn);

} // namespace RetroRecomp::m68k
