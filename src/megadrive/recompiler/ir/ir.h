#pragma once
// Architecture-independent intermediate representation.
//
// The IR models 68000 semantics (sizes, flags, memory side effects) rather
// than x86 details. Both the x64 backend and the reference IR interpreter
// consume the same blocks, which makes differential testing possible.
#include "common/types.h"
#include "megadrive/recompiler/m68k/decoder.h"
#include <string>
#include <vector>

namespace RetroRecomp::ir {

enum class Op : u8 {
    Nop,
    Mov,
    Add,
    Sub,
    Cmp,
    And,
    Or,
    Eor,
    AddA,
    SubA,
    CmpA,
    AddQ,
    SubQ,
    AddAn,
    SubAn,
    AddX,
    SubX,
    Neg,
    NegX,
    Not,
    Clr,
    Tst,
    Ext,
    Swap,
    Abcd,
    Sbcd,
    Nbcd,
    Tas,
    MulU,
    MulS,
    DivU,
    DivS,
    Asl,
    Asr,
    Lsl,
    Lsr,
    Rol,
    Ror,
    Roxl,
    Roxr,
    Btst,
    Bset,
    Bclr,
    Bchg,
    Lea,
    Pea,
    Bcc,
    Bra,
    Jmp,
    Jsr,
    Rts,
    Rte,
    Rtr,
    DBcc,
    Scc,
    Link,
    Unlk,
    MoveM,
    MoveP,
    MoveFromSR,
    MoveToSR,
    MoveFromCCR,
    MoveToCCR,
    LogicalStatus,
    MoveUSP,
    Exg,
    Chk,
    Trap,
    TrapV,
    Stop,
    Reset,
    Illegal,
    LineException
};

const char* opName(Op op);

struct MemOperand {
    u8 baseReg = 0xFF; // address register, or 0xFF for absolute/PC
    u8 indexReg = 0xFF; // 0xFF = no index
    bool indexIsAn = false;
    bool indexIsLong = false;
    u8 scale = 1;
    s32 disp = 0; // absolute address when baseReg == 0xFF
    u8 accessSize = 1; // size used for postincrement/predecrement
    bool postInc = false;
    bool preDec = false;
};

struct Operand {
    enum class Kind : u8 { None,
                           Dn,
                           An,
                           Imm,
                           Mem } kind = Kind::None;
    u8 reg = 0;
    u32 imm = 0;
    MemOperand mem;

    bool isMem() const { return kind == Kind::Mem; }
    bool isReg() const { return kind == Kind::Dn || kind == Kind::An; }
};

struct Insn {
    Op op = Op::Nop;
    u8 size = 0;
    u8 srcSize = 0; // EXT source size / MOVEA source size
    Operand a;
    Operand b;
    u32 imm = 0;
    m68k::Condition cond = m68k::Condition::T;
    u32 target = 0;
    u16 mask = 0;
    u8 subop = 0; // LogicalStatus operation selector
    bool toMemory = false;
    bool suppressFlags = false;
    u32 guestAddress = 0; // for diagnostics
    u32 guestNext = 0; // address of the following guest instruction

    bool isTerminator() const {
        switch (op) {
        case Op::Bra:
        case Op::Jmp:
        case Op::Jsr:
        case Op::Rts:
        case Op::Rte:
        case Op::Rtr:
        case Op::Trap:
        case Op::TrapV:
        case Op::Stop:
        case Op::Illegal:
        case Op::LineException:
        case Op::Bcc:
        case Op::DBcc:
            return true;
        default: return false;
        }
    }
};

struct Block {
    u32 start = 0;
    u32 fallthrough = 0;
    bool fallsThrough = false;
    u32 cycles = 0;
    u32 guestBytes = 0;
    std::vector<Insn> code;
    std::vector<u32> m68kAddresses; // parallel to code where available
    bool hasIndirectControlFlow = false;
};

// Human-readable IR listing for diagnostics.
std::string dump(const Block& block);

} // namespace RetroRecomp::ir
