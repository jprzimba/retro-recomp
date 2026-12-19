#include "megadrive/recompiler/m68k/disasm.h"
#include "megadrive/recompiler/m68k/decoder.h"
#include <cstdio>

namespace RetroRecomp::m68k {
namespace {
std::string eaText(const Insn& in, const Ea& ea) {
    char buf[96];
    switch (ea.kind) {
    case EaKind::Dn: return "D" + std::to_string(ea.reg);
    case EaKind::An: return "A" + std::to_string(ea.reg);
    case EaKind::Indirect: return "(A" + std::to_string(ea.reg) + ")";
    case EaKind::PostInc: return "(A" + std::to_string(ea.reg) + ")+";
    case EaKind::PreDec: return "-(A" + std::to_string(ea.reg) + ")";
    case EaKind::Disp:
        std::snprintf(buf, sizeof buf, "%d(A%d)", ea.disp, ea.reg);
        return buf;
    case EaKind::Index: {
        std::snprintf(buf, sizeof buf, "%d(A%d,%c%d.%c)", ea.disp, ea.reg,
                      ea.indexIsAn ? 'A' : 'D', ea.indexReg, ea.scale >= 8 ? '8' : ea.scale >= 4 ? '4' :
                          ea.scale >= 2                                                          ? '2' :
                                                                                                   '1');
        return buf;
    }
    case EaKind::AbsW:
        std::snprintf(buf, sizeof buf, "$%04X.W", ea.value & 0xFFFF);
        return buf;
    case EaKind::AbsL:
        std::snprintf(buf, sizeof buf, "$%08X", ea.value);
        return buf;
    case EaKind::PcDisp:
        std::snprintf(buf, sizeof buf, "$%08X(PC)", ea.value);
        return buf;
    case EaKind::PcIndex:
        std::snprintf(buf, sizeof buf, "$%08X(PC,%c%d.%c)", ea.value,
                      ea.indexIsAn ? 'A' : 'D', ea.indexReg, ea.scale >= 8 ? '8' : '1');
        return buf;
    case EaKind::Imm:
        if (in.size == 1)
            std::snprintf(buf, sizeof buf, "#$%02X", ea.value & 0xFF);
        else if (in.size == 2)
            std::snprintf(buf, sizeof buf, "#$%04X", ea.value & 0xFFFF);
        else
            std::snprintf(buf, sizeof buf, "#$%08X", ea.value);
        return buf;
    default: return "?";
    }
}
} // namespace

std::string disassemble(const u8* rom, size_t size, u32 addr, u8* lengthOut, u32 memBase) {
    DecodeOutcome o = decode(rom, size, addr, memBase);
    if (lengthOut) *lengthOut = o.insn.length ? o.insn.length : 2;
    if (o.status != DecodeStatus::Ok && o.status != DecodeStatus::Unsupported)
        return o.status == DecodeStatus::Truncated ? "(truncated)" : "(unknown)";
    const Insn& in = o.insn;
    std::string s = mnemonicName(in.mnemonic);
    if (in.sized && sizeSuffix(in.size)) {
        s += '.';
        s += sizeSuffix(in.size);
    }
    if (in.mnemonic == Mnemonic::Bcc || in.mnemonic == Mnemonic::Bra || in.mnemonic == Mnemonic::Bsr) {
        s = in.mnemonic == Mnemonic::Bcc ? std::string("B") + conditionName(in.cond) : mnemonicName(in.mnemonic);
        s += (in.size == 1 ? ".S" : ".W");
        char buf[32];
        std::snprintf(buf, sizeof buf, " $%08X", in.target);
        s += buf;
        return s;
    }
    if (in.mnemonic == Mnemonic::DBcc) {
        char buf[64];
        std::snprintf(buf, sizeof buf, " D%d,$%08X", in.b.reg, in.target);
        s = std::string("DB") + conditionName(in.cond) + buf;
        return s;
    }
    if (in.mnemonic == Mnemonic::Scc) {
        s = std::string("S") + conditionName(in.cond);
        return s + " " + eaText(in, in.a);
    }
    if (in.mnemonic == Mnemonic::Trap) return "TRAP #" + std::to_string(in.vector);
    if (in.mnemonic == Mnemonic::LineA || in.mnemonic == Mnemonic::LineF) {
        char buf[32];
        std::snprintf(buf, sizeof buf, " $%04X", in.opcode);
        return s + buf;
    }
    if (in.mnemonic == Mnemonic::Link) {
        char buf[48];
        std::snprintf(buf, sizeof buf, " A%d,#%d", in.reg, static_cast<s16>(in.immediate));
        return s + buf;
    }
    if (in.mnemonic == Mnemonic::Unlk) return s + " A" + std::to_string(in.reg);
    if (in.mnemonic == Mnemonic::MoveUSP)
        return in.toMemory ? ("MOVE A" + std::to_string(in.reg) + ",USP") : ("MOVE USP,A" + std::to_string(in.reg));
    if (in.mnemonic == Mnemonic::Stop) {
        char buf[24];
        std::snprintf(buf, sizeof buf, " #$%04X", in.immediate & 0xFFFF);
        return s + buf;
    }
    if (in.mnemonic == Mnemonic::MoveQ) {
        char buf[64];
        std::snprintf(buf, sizeof buf, " #%d,D%d", static_cast<s32>(in.immediate), in.b.reg);
        return s + buf;
    }
    if (in.mnemonic == Mnemonic::MoveM) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "#$%04X", in.regMask);
        if (in.toMemory) return s + " " + buf + "," + eaText(in, in.a);
        return s + " " + eaText(in, in.a) + "," + buf;
    }
    if (in.mnemonic == Mnemonic::MoveP) {
        char buf[64];
        std::snprintf(buf, sizeof buf, " d16(A%d),D%d", in.b.reg, in.a.reg);
        return s + buf;
    }
    if (in.mnemonic == Mnemonic::CmpM) {
        return s + " " + eaText(in, in.a) + "," + eaText(in, in.b);
    }
    // Generic two-operand forms.
    switch (in.mnemonic) {
    case Mnemonic::Move:
    case Mnemonic::MoveA:
        return s + " " + eaText(in, in.a) + "," + eaText(in, in.b);
    case Mnemonic::Add:
    case Mnemonic::Sub:
    case Mnemonic::And:
    case Mnemonic::Or:
    case Mnemonic::Eor:
    case Mnemonic::Cmp:
        return s + " " + eaText(in, in.a) + "," + eaText(in, in.b);
    case Mnemonic::AddI:
    case Mnemonic::SubI:
    case Mnemonic::AndI:
    case Mnemonic::OrI:
    case Mnemonic::EorI:
    case Mnemonic::CmpI: {
        char buf[32];
        if (in.size == 1)
            std::snprintf(buf, sizeof buf, "#$%02X,", in.immediate & 0xFF);
        else if (in.size == 2)
            std::snprintf(buf, sizeof buf, "#$%04X,", in.immediate & 0xFFFF);
        else
            std::snprintf(buf, sizeof buf, "#$%08X,", in.immediate);
        return s + " " + buf + eaText(in, in.a);
    }
    default: break;
    }
    if (in.mnemonic == Mnemonic::AddQ || in.mnemonic == Mnemonic::SubQ) {
        char buf[32];
        std::snprintf(buf, sizeof buf, " #%u,", in.immediate);
        return s + buf + eaText(in, in.a);
    }
    if (in.mnemonic == Mnemonic::AddX || in.mnemonic == Mnemonic::SubX ||
        in.mnemonic == Mnemonic::Abcd || in.mnemonic == Mnemonic::Sbcd) {
        return s + " " + eaText(in, in.a) + "," + eaText(in, in.b);
    }
    if (in.mnemonic == Mnemonic::Btst || in.mnemonic == Mnemonic::Bset ||
        in.mnemonic == Mnemonic::Bclr || in.mnemonic == Mnemonic::Bchg) {
        if (in.opcode & 0x0100) return s + " D" + std::to_string((in.opcode >> 9) & 7) + "," + eaText(in, in.a);
        char buf[24];
        std::snprintf(buf, sizeof buf, " #%u,", in.immediate & 0xFF);
        return s + buf + eaText(in, in.a);
    }
    if (in.mnemonic == Mnemonic::Lea || in.mnemonic == Mnemonic::Pea)
        return s + " " + eaText(in, in.a) + (in.mnemonic == Mnemonic::Lea ? "," + eaText(in, in.b) : "");
    if (in.mnemonic == Mnemonic::AddA || in.mnemonic == Mnemonic::SubA ||
        in.mnemonic == Mnemonic::CmpA)
        return s + " " + eaText(in, in.a) + "," + eaText(in, in.b);
    if (in.mnemonic == Mnemonic::Jmp || in.mnemonic == Mnemonic::Jsr)
        return s + " " + eaText(in, in.a);
    if (in.mnemonic == Mnemonic::Tas || in.mnemonic == Mnemonic::Nbcd ||
        in.mnemonic == Mnemonic::Clr || in.mnemonic == Mnemonic::Neg ||
        in.mnemonic == Mnemonic::NegX || in.mnemonic == Mnemonic::Not ||
        in.mnemonic == Mnemonic::Tst)
        return s + " " + eaText(in, in.a);
    if (in.mnemonic == Mnemonic::Ext || in.mnemonic == Mnemonic::Swap)
        return s + " " + eaText(in, in.a);
    if (in.mnemonic == Mnemonic::Chk)
        return s + " " + eaText(in, in.a) + "," + eaText(in, in.b);
    if (in.mnemonic == Mnemonic::MoveFromSR)
        return "MOVE.W SR," + eaText(in, in.a);
    if (in.mnemonic == Mnemonic::MoveToSR)
        return "MOVE.W " + eaText(in, in.a) + ",SR";
    if (in.mnemonic == Mnemonic::MoveFromCCR)
        return "MOVE.W CCR," + eaText(in, in.a);
    if (in.mnemonic == Mnemonic::MoveToCCR)
        return "MOVE.W " + eaText(in, in.a) + ",CCR";
    if (in.mnemonic == Mnemonic::OrIToSR || in.mnemonic == Mnemonic::AndIToSR ||
        in.mnemonic == Mnemonic::EorIToSR) {
        char buf[24];
        std::snprintf(buf, sizeof buf, " #$%04X,SR", in.immediate & 0xFFFF);
        return s + buf;
    }
    if (in.mnemonic == Mnemonic::OrIToCCR || in.mnemonic == Mnemonic::AndIToCCR ||
        in.mnemonic == Mnemonic::EorIToCCR) {
        char buf[24];
        std::snprintf(buf, sizeof buf, " #$%02X,CCR", in.immediate & 0xFF);
        return s + buf;
    }
    return s;
}
} // namespace RetroRecomp::m68k
