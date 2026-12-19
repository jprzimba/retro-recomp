#include "megadrive/recompiler/ir/optimizer.h"
#include <algorithm>
#include <array>
#include <optional>
#include <set>

namespace RetroRecomp::ir {
namespace {

constexpr u8 F_C = 1, F_V = 2, F_Z = 4, F_N = 8, F_X = 16;

u8 flagsWritten(const Insn& in) {
    switch (in.op) {
    case Op::Mov:
        // MOVEA (destination address register) does not affect flags.
        return in.b.kind == Operand::Kind::An ? 0 : (F_C | F_V | F_Z | F_N);
    case Op::Add:
    case Op::Sub:
    case Op::And:
    case Op::Or:
    case Op::Eor:
    case Op::AddQ:
    case Op::SubQ:
    case Op::Neg:
    case Op::Not:
    case Op::Clr:
    case Op::Tst:
    case Op::Ext:
    case Op::Swap:
    case Op::MulU:
    case Op::MulS:
        return F_C | F_V | F_Z | F_N | F_X;
    default: return 0;
    }
}

u8 flagsRead(Op op) {
    switch (op) {
    case Op::Bcc:
    case Op::DBcc:
    case Op::Scc:
        return F_C | F_V | F_Z | F_N;
    case Op::TrapV:
        return F_V;
    case Op::AddX:
    case Op::SubX:
    case Op::NegX:
    case Op::Roxl:
    case Op::Roxr:
        return F_X;
    default: return 0;
    }
}

bool suppressible(Op op) {
    switch (op) {
    case Op::Mov:
    case Op::Add:
    case Op::Sub:
    case Op::And:
    case Op::Or:
    case Op::Eor:
    case Op::AddQ:
    case Op::SubQ:
    case Op::Neg:
    case Op::Not:
    case Op::Clr:
    case Op::Tst:
    case Op::Ext:
    case Op::Swap:
    case Op::MulU:
    case Op::MulS:
        return true;
    default:
        return false;
    }
}

bool writesDn(const Insn& in, int& reg) {
    switch (in.op) {
    case Op::Mov:
    case Op::Add:
    case Op::Sub:
    case Op::And:
    case Op::Or:
    case Op::Eor:
    case Op::AddQ:
    case Op::SubQ:
    case Op::Neg:
    case Op::NegX:
    case Op::Not:
    case Op::Clr:
    case Op::Ext:
    case Op::Swap:
    case Op::MulU:
    case Op::MulS:
    case Op::DivU:
    case Op::DivS:
    case Op::Abcd:
    case Op::Sbcd:
    case Op::Nbcd:
    case Op::Tas:
    // Shifts/rotates write their destination too; leaving them out made the
    // constant tracker believe a stale value survived and fold later ALU ops
    // incorrectly (which corrupted the tile decompressor).
    case Op::Asl:
    case Op::Asr:
    case Op::Lsl:
    case Op::Lsr:
    case Op::Rol:
    case Op::Ror:
    case Op::Roxl:
    case Op::Roxr:
    case Op::Bset:
    case Op::Bclr:
    case Op::Bchg:
    case Op::Scc:
    case Op::MoveFromSR:
    case Op::MoveFromCCR:
        if (in.b.kind == Operand::Kind::Dn) {
            reg = in.b.reg;
            return true;
        }
        return false;
    case Op::AddX:
    case Op::SubX:
        if (in.b.kind == Operand::Kind::Dn) {
            reg = in.b.reg;
            return true;
        }
        return false;
    case Op::Exg:
        if (in.b.kind == Operand::Kind::Dn) {
            reg = in.b.reg;
            return true;
        }
        if (in.a.kind == Operand::Kind::Dn) {
            reg = in.a.reg;
            return true;
        }
        return false;
    default:
        return false;
    }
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
    // A backward branch to a mid-block address makes that address a
    // loop head: constants established before the loop must not be
    // assumed inside it on later iterations (Power Monger's name
    // entry folded a tile index from a pre-loop constant under JIT
    // while the interpreter computed it correctly). Reset the
    // tracker at loop heads; constants re-established inside the
    // loop body remain valid.
    std::set<u32> loopHeads;
    for (const auto& in : block.code) {
        if ((in.op == Op::Bcc || in.op == Op::Bra || in.op == Op::DBcc) &&
            in.target >= block.start && in.target < in.guestAddress)
            loopHeads.insert(in.target);
    }
    std::array<std::optional<u32>, 8> known{};
    for (auto& in : block.code) {
        if (loopHeads.count(in.guestAddress)) known.fill(std::nullopt);
        if (in.op == Op::MoveM && !in.toMemory) {
            for (int i = 0; i < 8; ++i)
                if (in.mask & (1u << i)) known[i].reset();
            continue;
        }
        if (in.op == Op::MoveP && !in.toMemory && in.a.kind == Operand::Kind::Dn) {
            known[in.a.reg].reset();
            continue;
        }
        int reg = -1;
        if (in.op == Op::Mov && in.b.kind == Operand::Kind::Dn) {
            reg = in.b.reg;
            if (in.a.kind == Operand::Kind::Imm)
                known[reg] = in.a.imm;
            else if (in.a.kind == Operand::Kind::Dn)
                known[reg] = known[in.a.reg];
            else
                known[reg].reset();
        } else if ((in.op == Op::Add || in.op == Op::Sub || in.op == Op::And ||
                    in.op == Op::Or || in.op == Op::Eor || in.op == Op::AddQ ||
                    in.op == Op::SubQ) &&
                   in.b.kind == Operand::Kind::Dn) {
            reg = in.b.reg;
            u32 imm = 0;
            bool hasImm = false;
            if (in.a.kind == Operand::Kind::Imm) {
                imm = in.a.imm;
                hasImm = true;
            }
            if (in.op == Op::AddQ || in.op == Op::SubQ) {
                imm = in.imm;
                hasImm = true;
            }
            if (hasImm && known[reg] && in.suppressFlags) {
                u32 mask = in.size == 1 ? 0xFF : in.size == 2 ? 0xFFFF :
                                                                0xFFFFFFFF;
                u32 v = *known[reg] & mask;
                switch (in.op) {
                case Op::Add:
                case Op::AddQ: v = (v + imm) & mask; break;
                case Op::Sub:
                case Op::SubQ: v = (v - imm) & mask; break;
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

} // namespace RetroRecomp::ir
