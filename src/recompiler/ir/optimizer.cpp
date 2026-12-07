#include "recompiler/ir/optimizer.h"
#include <algorithm>
#include <array>
#include <optional>

namespace md::ir {
namespace {

constexpr u8 F_C = 1, F_V = 2, F_Z = 4, F_N = 8, F_X = 16;

u8 flagsWritten(const Insn& in) {
    switch (in.op) {
    case Op::Mov:
        // MOVEA (destination address register) does not affect flags.
        return in.b.kind == Operand::Kind::An ? 0 : (F_C | F_V | F_Z | F_N);
    case Op::Add: case Op::Sub: case Op::And: case Op::Or: case Op::Eor:
    case Op::AddQ: case Op::SubQ: case Op::Neg: case Op::Not: case Op::Clr:
    case Op::Tst: case Op::Ext: case Op::Swap: case Op::MulU: case Op::MulS:
        return F_C | F_V | F_Z | F_N | F_X;
    default: return 0;
    }
}

u8 flagsRead(Op op) {
    switch (op) {
    case Op::Bcc: case Op::DBcc: case Op::Scc:
        return F_C | F_V | F_Z | F_N;
    case Op::TrapV:
        return F_V;
    case Op::AddX: case Op::SubX: case Op::NegX: case Op::Roxl: case Op::Roxr:
        return F_X;
    default: return 0;
    }
}

bool suppressible(Op op) {
    switch (op) {
    case Op::Mov: case Op::Add: case Op::Sub: case Op::And: case Op::Or:
    case Op::Eor: case Op::AddQ: case Op::SubQ: case Op::Neg: case Op::Not:
    case Op::Clr: case Op::Tst: case Op::Ext: case Op::Swap:
    case Op::MulU: case Op::MulS:
        return true;
    default:
        return false;
    }
}

bool writesDn(const Insn& in, int& reg) {
    if ((in.op == Op::Mov || in.op == Op::Add || in.op == Op::Sub ||
         in.op == Op::And || in.op == Op::Or || in.op == Op::Eor ||
         in.op == Op::AddQ || in.op == Op::SubQ || in.op == Op::Neg ||
         in.op == Op::NegX || in.op == Op::Not || in.op == Op::Clr ||
         in.op == Op::Tst || in.op == Op::Ext || in.op == Op::Swap ||
         in.op == Op::MulU || in.op == Op::MulS || in.op == Op::DivU ||
         in.op == Op::DivS || in.op == Op::Abcd || in.op == Op::Sbcd ||
         in.op == Op::Nbcd || in.op == Op::Tas)
        && in.b.kind == Operand::Kind::Dn) {
        reg = in.b.reg;
        return true;
    }
    if (in.op == Op::AddX || in.op == Op::SubX) {
        if (in.b.kind == Operand::Kind::Dn) { reg = in.b.reg; return true; }
    }
    return false;
}

bool readsRegister(const Insn& in, Operand::Kind kind, int reg) {
    if (in.a.kind == kind && in.a.reg == reg) return true;
    if (in.b.kind == kind && in.b.reg == reg) return true;
    if (in.a.kind == Operand::Kind::Mem && in.a.mem.baseReg != 0xFF) {
        if (kind == Operand::Kind::An && in.a.mem.baseReg == reg) return true;
        if (kind == Operand::Kind::Dn && in.a.mem.indexReg == reg && !in.a.mem.indexIsAn) return true;
    }
    if (in.b.kind == Operand::Kind::Mem && in.b.mem.baseReg != 0xFF) {
        if (kind == Operand::Kind::An && in.b.mem.baseReg == reg) return true;
        if (kind == Operand::Kind::Dn && in.b.mem.indexReg == reg && !in.b.mem.indexIsAn) return true;
    }
    return false;
}

} // namespace

OptimizeStats optimize(Block& block) {
    OptimizeStats stats;

    // 1. Remove NOPs.
    block.code.erase(std::remove_if(block.code.begin(), block.code.end(),
        [&](const Insn& in) { if (in.op == Op::Nop) { ++stats.nopsRemoved; return true; } return false; }),
        block.code.end());

    // 2. Backward dead-flag analysis. All flags are live at block exit because
    //    the next block may consume them.
    u8 live = F_C | F_V | F_Z | F_N | F_X;
    for (auto it = block.code.rbegin(); it != block.code.rend(); ++it) {
        live |= flagsRead(it->op);
        u8 writes = flagsWritten(*it);
        if (!writes) continue;
        if ((writes & live) == 0 && suppressible(it->op)) {
            it->suppressFlags = true;
            ++stats.flagsRemoved;
        } else {
            live &= static_cast<u8>(~writes);
        }
    }

    // 3. Constant tracking + folding for data-register destinations whose
    //    condition-code update is dead.
    std::array<std::optional<u32>, 8> known{};
    for (auto& in : block.code) {
        int reg = -1;
        if (in.op == Op::Mov && in.b.kind == Operand::Kind::Dn) {
            reg = in.b.reg;
            if (in.a.kind == Operand::Kind::Imm) known[reg] = in.a.imm;
            else if (in.a.kind == Operand::Kind::Dn) known[reg] = known[in.a.reg];
            else known[reg].reset();
        } else if ((in.op == Op::Add || in.op == Op::Sub || in.op == Op::And ||
                    in.op == Op::Or || in.op == Op::Eor || in.op == Op::AddQ ||
                    in.op == Op::SubQ) && in.b.kind == Operand::Kind::Dn) {
            reg = in.b.reg;
            u32 imm = 0;
            bool hasImm = false;
            if (in.a.kind == Operand::Kind::Imm) { imm = in.a.imm; hasImm = true; }
            if (in.op == Op::AddQ || in.op == Op::SubQ) { imm = in.imm; hasImm = true; }
            if (hasImm && known[reg] && in.suppressFlags) {
                u32 mask = in.size == 1 ? 0xFF : in.size == 2 ? 0xFFFF : 0xFFFFFFFF;
                u32 v = *known[reg] & mask;
                switch (in.op) {
                case Op::Add: case Op::AddQ: v = (v + imm) & mask; break;
                case Op::Sub: case Op::SubQ: v = (v - imm) & mask; break;
                case Op::And: v &= imm; break;
                case Op::Or: v |= imm; break;
                default: v ^= imm; break;
                }
                in.op = Op::Mov;
                in.a = {};
                in.a.kind = Operand::Kind::Imm;
                in.a.imm = v;
                known[reg] = v;
                ++stats.constantsFolded;
            } else {
                known[reg].reset();
            }
        } else if (writesDn(in, reg)) {
            known[reg].reset();
        }
    }

    // 4. Remove an adjacent overwritten register move (no side-effecting read).
    for (size_t i = 0; i + 1 < block.code.size();) {
        const Insn& first = block.code[i];
        const Insn& second = block.code[i + 1];
        bool removable = false;
        if (first.op == Op::Mov && second.op == Op::Mov &&
            first.b.kind == second.b.kind &&
            (first.b.kind == Operand::Kind::Dn || first.b.kind == Operand::Kind::An) &&
            first.b.reg == second.b.reg &&
            first.a.kind != Operand::Kind::Mem &&
            (first.suppressFlags || flagsWritten(second) != 0)) {
            // Ensure the second instruction does not read the first result.
            if (!readsRegister(second, first.b.kind, first.b.reg))
                removable = true;
        }
        if (removable) {
            block.code.erase(block.code.begin() + static_cast<std::ptrdiff_t>(i));
            ++stats.movesFolded;
        } else {
            ++i;
        }
    }

    return stats;
}

} // namespace md::ir
