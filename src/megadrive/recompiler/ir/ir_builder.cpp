#include "megadrive/recompiler/ir/ir_builder.h"
#include <cstdio>

namespace RetroRecomp::ir {
namespace {

Operand fromEa(const m68k::Ea& e, u8 accessSize) {
    Operand o;
    switch (e.kind) {
    case m68k::EaKind::Dn:
        o.kind = Operand::Kind::Dn;
        o.reg = e.reg;
        break;
    case m68k::EaKind::An:
        o.kind = Operand::Kind::An;
        o.reg = e.reg;
        break;
    case m68k::EaKind::Imm:
        o.kind = Operand::Kind::Imm;
        o.imm = e.value;
        break;
    case m68k::EaKind::None:
        break;
    default: {
        o.kind = Operand::Kind::Mem;
        o.mem.accessSize = static_cast<u8>((accessSize == 1 && e.reg == 7) ? 2 : accessSize);
        switch (e.kind) {
        case m68k::EaKind::Indirect:
            o.mem.baseReg = e.reg;
            break;
        case m68k::EaKind::PostInc:
            o.mem.baseReg = e.reg;
            o.mem.postInc = true;
            break;
        case m68k::EaKind::PreDec:
            o.mem.baseReg = e.reg;
            o.mem.preDec = true;
            break;
        case m68k::EaKind::Disp:
            o.mem.baseReg = e.reg;
            o.mem.disp = e.disp;
            break;
        case m68k::EaKind::Index:
            o.mem.baseReg = e.reg;
            o.mem.disp = e.disp;
            o.mem.indexReg = e.indexReg;
            o.mem.indexIsAn = e.indexIsAn;
            o.mem.indexIsLong = e.indexIsLong;
            o.mem.scale = e.scale;
            break;
        case m68k::EaKind::AbsW:
        case m68k::EaKind::AbsL:
        case m68k::EaKind::PcDisp:
            o.mem.baseReg = 0xFF;
            o.mem.disp = static_cast<s32>(e.value);
            break;
        case m68k::EaKind::PcIndex:
            o.mem.baseReg = 0xFF;
            o.mem.disp = static_cast<s32>(e.value);
            o.mem.indexReg = e.indexReg;
            o.mem.indexIsAn = e.indexIsAn;
            o.mem.indexIsLong = e.indexIsLong;
            o.mem.scale = e.scale;
            break;
        default: break;
        }
        break;
    }
    }
    return o;
}

Operand addressOf(const m68k::Ea& e) {
    Operand o = fromEa(e, 4);
    if (o.kind == Operand::Kind::Dn) {
        o = {};
        o.kind = Operand::Kind::Mem;
        o.mem.baseReg = 0xFF;
        o.mem.disp = 0;
    } else if (o.kind == Operand::Kind::Imm) {
        // Keep immediate control targets as immediates (used by BSR lowering).
    } else if (o.kind == Operand::Kind::An) {
        o = {};
        o.kind = Operand::Kind::Mem;
        o.mem.baseReg = e.reg;
    }
    // Address generation does not update An for LEA/PEA/JMP/JSR.
    o.mem.postInc = false;
    o.mem.preDec = false;
    return o;
}

} // namespace

BuildResult buildBlock(const u8* rom, size_t romSize, u32 start, const BuildOptions& opts, u32 memBase) {
    BuildResult result;
    Block& b = result.block;
    b.start = start;
    u32 pc = start;
    u32 cycles = 0;
    u32 bytes = 0;
    bool terminated = false;

    // Tight self-loops (a branch back to this block's start) that poll
    // interrupt-driven state must be built one instruction per block.
    // Interrupts are delivered between blocks, so with a multi-
    // instruction block the VR Troopers SEGA-logo wait
    // (MOVE.W $A050,D0 / CMP.W $A050,D0 / BEQ back-to-MOVE) can never
    // observe the VBlank increment between its MOVE and CMP: the
    // interrupt only lands at the loop head, both engines spin
    // forever. Single-instruction blocks put a delivery boundary
    // between every pair of instructions in such loops. Pre-scan the
    // fallthrough sequence for a branch to the block start.
    u32 insnLimit = opts.maxInstructions;
    {
        u32 spc = start;
        u32 sbytes = 0;
        while (sbytes < opts.maxBytes) {
            if (spc < memBase || spc + 2 - memBase > romSize) break;
            m68k::DecodeOutcome d = m68k::decode(rom, romSize, spc, memBase);
            if (d.status != m68k::DecodeStatus::Ok) break;
            const m68k::Insn& si = d.insn;
            u8 slen = si.length ? si.length : 2;
            switch (si.mnemonic) {
            case m68k::Mnemonic::Bra:
            case m68k::Mnemonic::Bsr:
            case m68k::Mnemonic::Bcc:
            case m68k::Mnemonic::DBcc:
                if (si.target == start) insnLimit = 1;
                sbytes = opts.maxBytes; // terminator: stop scanning
                break;
            case m68k::Mnemonic::Jmp:
            case m68k::Mnemonic::Jsr:
            case m68k::Mnemonic::Rts:
            case m68k::Mnemonic::Rte:
            case m68k::Mnemonic::Rtr:
            case m68k::Mnemonic::Trap:
            case m68k::Mnemonic::TrapV:
            case m68k::Mnemonic::Stop:
            case m68k::Mnemonic::Illegal:
            case m68k::Mnemonic::LineA:
            case m68k::Mnemonic::LineF:
                sbytes = opts.maxBytes; // terminator: stop scanning
                break;
            default:
                break;
            }
            if (sbytes >= opts.maxBytes) break;
            spc += slen;
            sbytes += slen;
        }
    }

    for (u32 n = 0; n < insnLimit; ++n) {
        if (pc < memBase || pc + 2 - memBase > romSize) {
            result.error = "block runs past end of code image";
            return result;
        }
        m68k::DecodeOutcome d = m68k::decode(rom, romSize, pc, memBase);
        if (d.status != m68k::DecodeStatus::Ok) {
            result.error = d.message.empty() ? "undecodable instruction" : d.message;
            return result;
        }
        const m68k::Insn& in = d.insn;
        u8 len = in.length ? in.length : 2;

        auto push = [&](Insn ir) {
            ir.guestAddress = pc;
            ir.guestNext = pc + len;
            b.code.push_back(std::move(ir));
            b.m68kAddresses.push_back(pc);
            cycles += 0; // cycles are accumulated once per guest instruction below
        };

        auto push2 = [&](Insn a, Insn c) {
            a.guestAddress = pc;
            c.guestAddress = pc;
            a.guestNext = pc + len;
            c.guestNext = pc + len;
            b.code.push_back(std::move(a));
            b.code.push_back(std::move(c));
            b.m68kAddresses.push_back(pc);
            b.m68kAddresses.push_back(pc);
        };

        Insn t;
        t.size = in.size;
        switch (in.mnemonic) {
        case m68k::Mnemonic::Nop:
            t.op = Op::Nop;
            push(t);
            break;

        case m68k::Mnemonic::Move:
            t.op = Op::Mov;
            t.a = fromEa(in.a, in.size);
            t.b = fromEa(in.b, in.size);
            push(t);
            break;
        case m68k::Mnemonic::MoveA:
            t.op = Op::Mov;
            t.a = fromEa(in.a, in.size);
            t.b = fromEa(in.b, in.size);
            push(t);
            break;
        case m68k::Mnemonic::MoveQ:
            t.op = Op::Mov;
            t.size = 4;
            t.a.kind = Operand::Kind::Imm;
            t.a.imm = in.immediate;
            t.b = fromEa(in.b, 4);
            push(t);
            break;

        case m68k::Mnemonic::Add:
        case m68k::Mnemonic::Sub:
        case m68k::Mnemonic::And:
        case m68k::Mnemonic::Or:
        case m68k::Mnemonic::Eor: {
            if (in.mnemonic == m68k::Mnemonic::Eor) {
                t.op = Op::Eor;
                t.a = fromEa(in.a, in.size);
                t.b = fromEa(in.b, in.size);
            } else if (in.b.kind == m68k::EaKind::Dn) {
                t.op = in.mnemonic == m68k::Mnemonic::Add ? Op::Add :
                    in.mnemonic == m68k::Mnemonic::Sub    ? Op::Sub :
                    in.mnemonic == m68k::Mnemonic::And    ? Op::And :
                                                            Op::Or;
                t.a = fromEa(in.a, in.size);
                t.b = fromEa(in.b, in.size);
            } else {
                t.op = in.mnemonic == m68k::Mnemonic::Add ? Op::Add :
                    in.mnemonic == m68k::Mnemonic::Sub    ? Op::Sub :
                    in.mnemonic == m68k::Mnemonic::And    ? Op::And :
                                                            Op::Or;
                t.a = fromEa(in.a, in.size);
                t.b = fromEa(in.b, in.size);
            }
            push(t);
            break;
        }
        case m68k::Mnemonic::Cmp:
            t.op = Op::Cmp;
            t.a = fromEa(in.a, in.size);
            t.b = fromEa(in.b, in.size);
            push(t);
            break;
        case m68k::Mnemonic::CmpM:
            t.op = Op::Cmp;
            t.a = fromEa(in.a, in.size);
            t.b = fromEa(in.b, in.size);
            push(t);
            break;
        case m68k::Mnemonic::AddA:
        case m68k::Mnemonic::SubA:
        case m68k::Mnemonic::CmpA:
            t.op = in.mnemonic == m68k::Mnemonic::AddA ? Op::AddA :
                in.mnemonic == m68k::Mnemonic::SubA    ? Op::SubA :
                                                         Op::CmpA;
            t.a = fromEa(in.a, in.size);
            t.b = fromEa(in.b, 4);
            push(t);
            break;
        case m68k::Mnemonic::AddI:
        case m68k::Mnemonic::SubI:
        case m68k::Mnemonic::AndI:
        case m68k::Mnemonic::OrI:
        case m68k::Mnemonic::EorI:
        case m68k::Mnemonic::CmpI:
            t.op = in.mnemonic == m68k::Mnemonic::AddI ? Op::Add :
                in.mnemonic == m68k::Mnemonic::SubI    ? Op::Sub :
                in.mnemonic == m68k::Mnemonic::AndI    ? Op::And :
                in.mnemonic == m68k::Mnemonic::OrI     ? Op::Or :
                in.mnemonic == m68k::Mnemonic::EorI    ? Op::Eor :
                                                         Op::Cmp;
            t.a.kind = Operand::Kind::Imm;
            t.a.imm = in.immediate;
            t.b = fromEa(in.a, in.size);
            push(t);
            break;
        case m68k::Mnemonic::AddQ:
        case m68k::Mnemonic::SubQ:
            if (in.a.kind == m68k::EaKind::An) {
                t.op = in.mnemonic == m68k::Mnemonic::AddQ ? Op::AddAn : Op::SubAn;
                t.size = 4;
                t.imm = in.immediate;
                t.b = fromEa(in.a, 4);
            } else {
                t.op = in.mnemonic == m68k::Mnemonic::AddQ ? Op::Add : Op::Sub;
                t.a.kind = Operand::Kind::Imm;
                t.a.imm = in.immediate;
                t.b = fromEa(in.a, in.size);
            }
            push(t);
            break;
        case m68k::Mnemonic::AddX:
        case m68k::Mnemonic::SubX:
            t.op = in.mnemonic == m68k::Mnemonic::AddX ? Op::AddX : Op::SubX;
            t.a = fromEa(in.a, in.size);
            t.b = fromEa(in.b, in.size);
            push(t);
            break;
        case m68k::Mnemonic::Neg:
        case m68k::Mnemonic::NegX:
        case m68k::Mnemonic::Not:
        case m68k::Mnemonic::Clr:
        case m68k::Mnemonic::Tst:
            t.op = in.mnemonic == m68k::Mnemonic::Neg ? Op::Neg :
                in.mnemonic == m68k::Mnemonic::NegX   ? Op::NegX :
                in.mnemonic == m68k::Mnemonic::Not    ? Op::Not :
                in.mnemonic == m68k::Mnemonic::Clr    ? Op::Clr :
                                                        Op::Tst;
            t.b = fromEa(in.a, in.size);
            push(t);
            break;
        case m68k::Mnemonic::Ext:
            t.op = Op::Ext;
            t.size = in.size;
            t.srcSize = static_cast<u8>(in.size / 2);
            t.b = fromEa(in.a, in.size);
            push(t);
            break;
        case m68k::Mnemonic::Swap:
            t.op = Op::Swap;
            t.size = 4;
            t.b = fromEa(in.a, 4);
            push(t);
            break;
        case m68k::Mnemonic::MulU:
        case m68k::Mnemonic::MulS:
        case m68k::Mnemonic::DivU:
        case m68k::Mnemonic::DivS:
            t.op = in.mnemonic == m68k::Mnemonic::MulU ? Op::MulU :
                in.mnemonic == m68k::Mnemonic::MulS    ? Op::MulS :
                in.mnemonic == m68k::Mnemonic::DivU    ? Op::DivU :
                                                         Op::DivS;
            t.size = 2;
            t.a = fromEa(in.a, 2);
            t.b = fromEa(in.b, 4);
            push(t);
            break;
        case m68k::Mnemonic::Abcd:
        case m68k::Mnemonic::Sbcd:
            t.op = in.mnemonic == m68k::Mnemonic::Abcd ? Op::Abcd : Op::Sbcd;
            t.a = fromEa(in.a, 1);
            t.b = fromEa(in.b, 1);
            push(t);
            break;
        case m68k::Mnemonic::Nbcd:
            t.op = Op::Nbcd;
            t.b = fromEa(in.a, 1);
            push(t);
            break;
        case m68k::Mnemonic::Tas:
            t.op = Op::Tas;
            t.b = fromEa(in.a, 1);
            push(t);
            break;

        case m68k::Mnemonic::Btst:
        case m68k::Mnemonic::Bset:
        case m68k::Mnemonic::Bclr:
        case m68k::Mnemonic::Bchg:
            t.op = in.mnemonic == m68k::Mnemonic::Btst ? Op::Btst :
                in.mnemonic == m68k::Mnemonic::Bset    ? Op::Bset :
                in.mnemonic == m68k::Mnemonic::Bclr    ? Op::Bclr :
                                                         Op::Bchg;
            if (in.opcode & 0x0100) {
                t.a.kind = Operand::Kind::Dn;
                t.a.reg = in.reg; // bit number register
            } else {
                t.a.kind = Operand::Kind::Imm;
                t.a.imm = in.immediate & 0xFF;
            }
            t.b = fromEa(in.a, in.size); // data operand
            push(t);
            break;

        case m68k::Mnemonic::Asl:
        case m68k::Mnemonic::Asr:
        case m68k::Mnemonic::Lsl:
        case m68k::Mnemonic::Lsr:
        case m68k::Mnemonic::Rol:
        case m68k::Mnemonic::Ror:
        case m68k::Mnemonic::Roxl:
        case m68k::Mnemonic::Roxr: {
            Op op = in.mnemonic == m68k::Mnemonic::Asl ? Op::Asl :
                in.mnemonic == m68k::Mnemonic::Asr     ? Op::Asr :
                in.mnemonic == m68k::Mnemonic::Lsl     ? Op::Lsl :
                in.mnemonic == m68k::Mnemonic::Lsr     ? Op::Lsr :
                in.mnemonic == m68k::Mnemonic::Rol     ? Op::Rol :
                in.mnemonic == m68k::Mnemonic::Ror     ? Op::Ror :
                in.mnemonic == m68k::Mnemonic::Roxl    ? Op::Roxl :
                                                         Op::Roxr;
            t.op = op;
            t.b = fromEa(in.a, in.size);
            if (in.a.isMemory()) {
                t.imm = 1;
                t.size = 2; // memory shifts are always word-sized
            } else if (in.opcode & 0x0020) {
                t.a.kind = Operand::Kind::Dn;
                t.a.reg = in.reg;
                t.imm = 0;
            } else {
                t.imm = in.immediate;
            }
            push(t);
            break;
        }

        case m68k::Mnemonic::Bra:
            t.op = Op::Bra;
            t.target = in.target;
            push(t);
            terminated = true;
            break;
        case m68k::Mnemonic::Bsr:
            t.op = Op::Jsr;
            t.a.kind = Operand::Kind::Imm;
            t.a.imm = in.target;
            push(t);
            terminated = true;
            break;
        case m68k::Mnemonic::Bcc:
            t.op = Op::Bcc;
            t.cond = in.cond;
            t.target = in.target;
            push(t);
            terminated = true;
            break;
        case m68k::Mnemonic::DBcc:
            t.op = Op::DBcc;
            t.cond = in.cond;
            t.target = in.target;
            t.b = fromEa(in.b, 2);
            push(t);
            terminated = true;
            break;
        case m68k::Mnemonic::Scc:
            t.op = Op::Scc;
            t.cond = in.cond;
            t.size = 1;
            t.b = fromEa(in.a, 1);
            push(t);
            break;

        case m68k::Mnemonic::Jmp:
            t.op = Op::Jmp;
            t.a = addressOf(in.a);
            push(t);
            terminated = true;
            b.hasIndirectControlFlow = in.a.kind != m68k::EaKind::AbsL &&
                in.a.kind != m68k::EaKind::AbsW &&
                in.a.kind != m68k::EaKind::PcDisp &&
                in.a.kind != m68k::EaKind::PcIndex;
            break;
        case m68k::Mnemonic::Jsr:
            t.op = Op::Jsr;
            t.a = addressOf(in.a);
            push(t);
            terminated = true;
            b.hasIndirectControlFlow = in.a.kind != m68k::EaKind::AbsL &&
                in.a.kind != m68k::EaKind::AbsW &&
                in.a.kind != m68k::EaKind::PcDisp &&
                in.a.kind != m68k::EaKind::PcIndex;
            break;
        case m68k::Mnemonic::Rts:
            t.op = Op::Rts;
            push(t);
            terminated = true;
            break;
        case m68k::Mnemonic::Rte:
            t.op = Op::Rte;
            push(t);
            terminated = true;
            break;
        case m68k::Mnemonic::Rtr:
            t.op = Op::Rtr;
            push(t);
            terminated = true;
            break;
        case m68k::Mnemonic::Link:
            t.op = Op::Link;
            t.b.kind = Operand::Kind::An;
            t.b.reg = in.reg;
            t.imm = in.immediate;
            push(t);
            break;
        case m68k::Mnemonic::Unlk:
            t.op = Op::Unlk;
            t.b.kind = Operand::Kind::An;
            t.b.reg = in.reg;
            push(t);
            break;
        case m68k::Mnemonic::Lea:
            t.op = Op::Lea;
            t.a = addressOf(in.a);
            t.b.kind = Operand::Kind::An;
            t.b.reg = in.b.reg;
            push(t);
            break;
        case m68k::Mnemonic::Pea:
            t.op = Op::Pea;
            t.a = addressOf(in.a);
            push(t);
            break;
        case m68k::Mnemonic::MoveM:
            t.op = Op::MoveM;
            t.a = addressOf(in.a);
            t.mask = in.regMask;
            t.toMemory = in.toMemory;
            t.size = in.size;
            if (in.a.kind == m68k::EaKind::PreDec) t.a.mem.preDec = true;
            if (in.a.kind == m68k::EaKind::PostInc) t.a.mem.postInc = true;
            t.a.mem.accessSize = in.size;
            push(t);
            break;
        case m68k::Mnemonic::MoveP:
            t.op = Op::MoveP;
            t.size = in.size;
            t.toMemory = in.toMemory;
            t.a = fromEa(in.a, in.size);
            t.b = fromEa(in.b, in.size);
            push(t);
            break;
        case m68k::Mnemonic::MoveFromSR:
            t.op = Op::MoveFromSR;
            t.size = 2;
            t.b = fromEa(in.a, 2);
            push(t);
            break;
        case m68k::Mnemonic::MoveToSR:
            t.op = Op::MoveToSR;
            t.size = 2;
            t.a = fromEa(in.a, 2);
            push(t);
            break;
        case m68k::Mnemonic::MoveFromCCR:
            t.op = Op::MoveFromCCR;
            t.size = 2;
            t.b = fromEa(in.a, 2);
            push(t);
            break;
        case m68k::Mnemonic::MoveToCCR:
            t.op = Op::MoveToCCR;
            t.size = 2;
            t.a = fromEa(in.a, 2);
            push(t);
            break;
        case m68k::Mnemonic::OrIToSR:
        case m68k::Mnemonic::AndIToSR:
        case m68k::Mnemonic::EorIToSR:
        case m68k::Mnemonic::OrIToCCR:
        case m68k::Mnemonic::AndIToCCR:
        case m68k::Mnemonic::EorIToCCR: {
            const bool ccr = in.mnemonic == m68k::Mnemonic::OrIToCCR ||
                in.mnemonic == m68k::Mnemonic::AndIToCCR ||
                in.mnemonic == m68k::Mnemonic::EorIToCCR;
            u8 sub = 0;
            if (in.mnemonic == m68k::Mnemonic::AndIToSR || in.mnemonic == m68k::Mnemonic::AndIToCCR)
                sub = 1;
            else if (in.mnemonic == m68k::Mnemonic::EorIToSR || in.mnemonic == m68k::Mnemonic::EorIToCCR)
                sub = 2;
            t.op = Op::LogicalStatus;
            t.subop = static_cast<u8>(sub | (ccr ? 4 : 0));
            t.size = ccr ? 1 : 2;
            t.imm = in.immediate & (ccr ? 0xFFu : 0xFFFFu);
            t.a.kind = Operand::Kind::Imm;
            t.a.imm = t.imm;
            push(t);
            break;
        }
        case m68k::Mnemonic::MoveUSP:
            t.op = Op::MoveUSP;
            t.toMemory = in.toMemory;
            t.a.kind = Operand::Kind::An;
            t.a.reg = in.reg;
            push(t);
            break;
        case m68k::Mnemonic::Exg:
            t.op = Op::Exg;
            t.size = 4;
            t.a = fromEa(in.a, 4);
            t.b = fromEa(in.b, 4);
            push(t);
            break;
        case m68k::Mnemonic::Chk:
            t.op = Op::Chk;
            t.size = 2;
            t.a = fromEa(in.a, 2);
            t.b = fromEa(in.b, 4);
            push(t);
            break;
        case m68k::Mnemonic::Trap:
            t.op = Op::Trap;
            t.imm = in.vector;
            push(t);
            terminated = true;
            break;
        case m68k::Mnemonic::LineA:
        case m68k::Mnemonic::LineF:
            t.op = Op::LineException;
            t.imm = in.vector;
            push(t);
            terminated = true;
            break;
        case m68k::Mnemonic::TrapV:
            t.op = Op::TrapV;
            push(t);
            terminated = true;
            break;
        case m68k::Mnemonic::Stop:
            t.op = Op::Stop;
            t.imm = in.immediate;
            push(t);
            terminated = true;
            break;
        case m68k::Mnemonic::Reset:
            t.op = Op::Reset;
            push(t);
            break;
        case m68k::Mnemonic::Illegal:
            t.op = Op::Illegal;
            push(t);
            terminated = true;
            break;

        default:
            result.error = std::string("mnemonic not lowered: ") +
                m68k::mnemonicName(in.mnemonic) + " at " + std::to_string(pc);
            return result;
        }

        pc += len;
        bytes += len;
        b.cycles += in.cycles;
        if (terminated || bytes >= opts.maxBytes) break;
    }

    b.fallthrough = pc;
    b.fallsThrough = !terminated;
    b.guestBytes = bytes;
    result.ok = true;
    if (!b.code.empty() && b.code.back().isTerminator()) {
        switch (b.code.back().op) {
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
            b.fallsThrough = false;
            break;
        default:
            b.fallsThrough = true;
            break;
        }
    }
    return result;
}

} // namespace RetroRecomp::ir
