#include "megadrive/recompiler/ir/ir_interp.h"
#include "megadrive/hardware/memory/bus.h"

namespace RetroRecomp::ir {
namespace {

u32 maskFor(u8 size) { return size == 1 ? 0xFFu : size == 2 ? 0xFFFFu :
                                                              0xFFFFFFFFu; }
u32 signFor(u8 size) { return size == 1 ? 0x80u : size == 2 ? 0x8000u :
                                                              0x80000000u; }

void updateBase(M68KState& s, const MemOperand& m, bool pre) {
    if (m.baseReg == 0xFF) return;
    u32 amount = m.accessSize ? m.accessSize : 1;
    if (m.accessSize == 1 && m.baseReg == 7) amount = 2;
    if (pre)
        s.a[m.baseReg] -= amount;
    else
        s.a[m.baseReg] += amount;
}

u32 effectiveAddress(M68KState& s, const MemOperand& m, bool update) {
    u32 base;
    if (m.baseReg == 0xFF)
        base = static_cast<u32>(m.disp);
    else
        base = s.a[m.baseReg] + static_cast<u32>(m.disp);
    if (update && m.preDec) {
        updateBase(s, m, true);
        base = s.a[m.baseReg] + static_cast<u32>(m.disp);
    }
    if (m.indexReg != 0xFF) {
        u32 idx = m.indexIsAn ? s.a[m.indexReg] : s.d[m.indexReg];
        if (!m.indexIsLong) idx = signExtend16(idx);
        base += static_cast<u32>(static_cast<s32>(idx) * static_cast<s32>(m.scale));
    }
    return base;
}

u32 readOperand(M68KState& s, const Operand& o, u8 size) {
    switch (o.kind) {
    case Operand::Kind::Dn:
        switch (size) {
        case 1: return s.d[o.reg] & 0xFF;
        case 2: return s.d[o.reg] & 0xFFFF;
        default: return s.d[o.reg];
        }
    case Operand::Kind::An: return s.a[o.reg];
    case Operand::Kind::Imm: return o.imm & maskFor(size);
    case Operand::Kind::Mem: {
        u32 addr = effectiveAddress(s, o.mem, true);
        u32 v;
        switch (size) {
        case 1: v = s.bus->read8(addr); break;
        case 2: v = s.bus->read16(addr); break;
        default: v = s.bus->read32(addr); break;
        }
        if (o.mem.postInc) updateBase(s, o.mem, false);
        return v;
    }
    default: return 0;
    }
}

void writeOperand(M68KState& s, const Operand& o, u8 size, u32 value) {
    switch (o.kind) {
    case Operand::Kind::Dn:
        switch (size) {
        case 1: s.d[o.reg] = (s.d[o.reg] & 0xFFFFFF00u) | (value & 0xFF); break;
        case 2: s.d[o.reg] = (s.d[o.reg] & 0xFFFF0000u) | (value & 0xFFFF); break;
        default: s.d[o.reg] = value; break;
        }
        break;
    case Operand::Kind::An: s.a[o.reg] = value; break;
    case Operand::Kind::Mem: {
        u32 addr = effectiveAddress(s, o.mem, true);
        switch (size) {
        case 1: s.bus->write8(addr, static_cast<u8>(value)); break;
        case 2: s.bus->write16(addr, static_cast<u16>(value)); break;
        default: s.bus->write32(addr, value); break;
        }
        if (o.mem.postInc) updateBase(s, o.mem, false);
        break;
    }
    default: break;
    }
}

u32 readAt(M68KState& s, u32 addr, u8 size) {
    switch (size) {
    case 1: return s.bus->read8(addr);
    case 2: return s.bus->read16(addr);
    default: return s.bus->read32(addr);
    }
}

void writeAt(M68KState& s, u32 addr, u8 size, u32 value) {
    switch (size) {
    case 1: s.bus->write8(addr, static_cast<u8>(value)); break;
    case 2: s.bus->write16(addr, static_cast<u16>(value)); break;
    default: s.bus->write32(addr, value); break;
    }
}

// Read-modify-write destination: the effective address must be captured
// exactly once. readOperand() on a postincrement operand already advances
// the base register, so a following writeOperand() would recompute the
// address from the advanced base (and advance it again), corrupting both
// the target slot and the register. Predecrement is symmetric: the base
// must be decremented once, before the access.
struct RmwDest {
    bool isMem = false;
    u32 addr = 0;
    u32 begin(M68KState& s, const Operand& o, u8 size) {
        if (o.kind != Operand::Kind::Mem) return readOperand(s, o, size);
        isMem = true;
        addr = effectiveAddress(s, o.mem, true); // applies predecrement once
        return readAt(s, addr, size);
    }
    void finish(M68KState& s, const Operand& o, u8 size, u32 value) {
        if (!isMem) {
            writeOperand(s, o, size, value);
            return;
        }
        writeAt(s, addr, size, value);
        if (o.mem.postInc) updateBase(s, o.mem, false);
    }
};

u32 addressOfOperand(M68KState& s, const Operand& o) {
    if (o.kind == Operand::Kind::Mem) return effectiveAddress(s, o.mem, false);
    if (o.kind == Operand::Kind::Imm) return o.imm;
    if (o.kind == Operand::Kind::An) return s.a[o.reg];
    if (o.kind == Operand::Kind::Dn) return s.d[o.reg];
    return 0;
}

void setLogicFlags(M68KState& s, u32 result, u8 size) {
    u32 v = result & maskFor(size);
    s.flagN = (v & signFor(size)) ? 1 : 0;
    s.flagZ = v == 0 ? 1 : 0;
    s.flagV = 0;
    s.flagC = 0;
}

void setAddFlags(M68KState& s, u32 dst, u32 src, u32 result, u8 size, bool withX, bool setX = true) {
    u32 mask = maskFor(size);
    u32 sign = signFor(size);
    u32 x = withX ? s.flagX : 0;
    u64 full = static_cast<u64>(dst & mask) + (src & mask) + x;
    u32 r = static_cast<u32>(full) & mask;
    s.flagC = (full > mask) ? 1 : 0;
    if (setX) s.flagX = s.flagC;
    s.flagV = ((((dst & mask) ^ r) & ((src & mask) ^ r) & sign) != 0) ? 1 : 0;
    s.flagN = (r & sign) ? 1 : 0;
    if (withX) {
        if (r != 0) s.flagZ = 0;
    } else
        s.flagZ = r == 0 ? 1 : 0;
    (void)result;
}

void setSubFlags(M68KState& s, u32 dst, u32 src, u32 result, u8 size, bool withX, bool setX = true) {
    u32 mask = maskFor(size);
    u32 sign = signFor(size);
    u32 x = withX ? s.flagX : 0;
    u64 sub = static_cast<u64>(src & mask) + x;
    u32 r = (dst - static_cast<u32>(sub)) & mask;
    s.flagC = (static_cast<u64>(dst & mask) < sub) ? 1 : 0;
    if (setX) s.flagX = s.flagC;
    s.flagV = ((((dst & mask) ^ (src & mask)) & ((dst & mask) ^ r) & sign) != 0) ? 1 : 0;
    s.flagN = (r & sign) ? 1 : 0;
    if (withX) {
        if (r != 0) s.flagZ = 0;
    } else
        s.flagZ = r == 0 ? 1 : 0;
    (void)result;
}

void setNegFlags(M68KState& s, u32 dst, u32 result, u8 size, bool withX) {
    u32 mask = maskFor(size);
    u32 sign = signFor(size);
    u32 x = withX ? s.flagX : 0;
    u64 sub = x;
    s.flagC = ((dst & mask) != 0 || x) ? 1 : 0;
    s.flagX = s.flagC;
    u32 r = result & mask;
    s.flagV = (((dst & mask) & r & sign) != 0) ? 1 : 0;
    s.flagN = (r & sign) ? 1 : 0;
    if (withX) {
        if (r != 0) s.flagZ = 0;
    } else
        s.flagZ = r == 0 ? 1 : 0;
    (void)sub;
}

void movemTransfer(M68KState& s, const Insn& in) {
    u32 base = addressOfOperand(s, in.a);
    u32 count = 0;
    for (int i = 0; i < 16; ++i)
        if (in.mask & (1u << i)) ++count;
    u8 sz = in.size;
    if (in.toMemory) {
        bool pre = in.a.mem.preDec;
        u32 addr = pre ? base - static_cast<u32>(count * sz) : base;
        if (pre) {
            // Predecrement: memory ascending order is A7..A0,D7..D0, i.e. the
            // mask bit i maps to bit15-i of the normal register order.
            for (int bit = 15; bit >= 0; --bit) {
                if (!(in.mask & (1u << bit))) continue;
                u32 regIndex = 15 - bit;
                u32 value;
                if (regIndex < 8)
                    value = s.d[regIndex];
                else
                    value = s.a[regIndex - 8];
                if (sz == 4)
                    s.bus->write32(addr, value);
                else
                    s.bus->write16(addr, static_cast<u16>(value));
                addr += sz;
            }
        } else {
            for (int bit = 0; bit < 16; ++bit) {
                if (!(in.mask & (1u << bit))) continue;
                u32 value = bit < 8 ? s.d[bit] : s.a[bit - 8];
                if (sz == 4)
                    s.bus->write32(addr, value);
                else
                    s.bus->write16(addr, static_cast<u16>(value));
                addr += sz;
            }
        }
        if (in.a.mem.baseReg != 0xFF) {
            if (in.a.mem.preDec)
                s.a[in.a.mem.baseReg] = base - static_cast<u32>(count * sz);
            else if (in.a.mem.postInc)
                s.a[in.a.mem.baseReg] = base + static_cast<u32>(count * sz);
        }
    } else {
        u32 addr = base;
        for (int bit = 0; bit < 16; ++bit) {
            if (!(in.mask & (1u << bit))) continue;
            u32 v = sz == 4 ? s.bus->read32(addr) : s.bus->read16(addr);
            if (bit < 8) {
                // The original 68000 sign-extends MOVEM.W loads into data
                // registers too (68010+ preserves the high word). Golden
                // Axe's player-select setup restores a $FFC1A0 pointer held
                // in D5 across a MOVEQ #0,D5 and relies on the extension.
                if (sz == 4)
                    s.d[bit] = v;
                else
                    s.d[bit] = signExtend16(v);
            } else {
                s.a[bit - 8] = sz == 4 ? v : signExtend16(v);
            }
            addr += sz;
        }
        if (in.a.mem.baseReg != 0xFF && in.a.mem.postInc)
            s.a[in.a.mem.baseReg] = base + static_cast<u32>(count * sz);
    }
}

} // namespace

bool evaluateCondition(m68k::Condition c, const M68KState& s) {
    bool n = s.flagN, z = s.flagZ, v = s.flagV, cc = s.flagC;
    switch (c) {
    case m68k::Condition::T: return true;
    case m68k::Condition::F: return false;
    case m68k::Condition::HI: return !cc && !z;
    case m68k::Condition::LS: return cc || z;
    case m68k::Condition::CC: return !cc;
    case m68k::Condition::CS: return cc;
    case m68k::Condition::NE: return !z;
    case m68k::Condition::EQ: return z;
    case m68k::Condition::VC: return !v;
    case m68k::Condition::VS: return v;
    case m68k::Condition::PL: return !n;
    case m68k::Condition::MI: return n;
    case m68k::Condition::GE: return n == v;
    case m68k::Condition::LT: return n != v;
    case m68k::Condition::GT: return !z && (n == v);
    case m68k::Condition::LE: return z || (n != v);
    }
    return false;
}

void executeInsn(M68KState& s, const Insn& in, u32 fallthrough) {
    M68KFlagsSnapshot saved = snapshotFlags(s);
    u8 size = in.size ? in.size : 4;
    u32 a = 0, b = 0, result = 0;
    switch (in.op) {
    case Op::Nop: break;
    case Op::Mov:
        a = readOperand(s, in.a, size);
        if (in.b.kind == Operand::Kind::An) {
            if (size == 2) a = signExtend16(a);
            s.a[in.b.reg] = a;
        } else {
            writeOperand(s, in.b, size, a);
            setLogicFlags(s, a, size);
        }
        break;
    case Op::Add:
    case Op::Sub:
    case Op::And:
    case Op::Or:
    case Op::Eor:
    case Op::Cmp: {
        a = readOperand(s, in.a, size);
        RmwDest dst;
        b = in.op == Op::Cmp ? readOperand(s, in.b, size) : dst.begin(s, in.b, size);
        if (in.op == Op::Add) {
            result = (b + a) & maskFor(size);
            setAddFlags(s, b, a, result, size, false);
        } else if (in.op == Op::Sub) {
            result = (b - a) & maskFor(size);
            setSubFlags(s, b, a, result, size, false);
        } else if (in.op == Op::Cmp) {
            result = (b - a) & maskFor(size);
            setSubFlags(s, b, a, result, size, false, false);
        } else if (in.op == Op::And) {
            result = b & a;
            setLogicFlags(s, result, size);
        } else if (in.op == Op::Or) {
            result = b | a;
            setLogicFlags(s, result, size);
        } else {
            result = b ^ a;
            setLogicFlags(s, result, size);
        }
        if (in.op != Op::Cmp) dst.finish(s, in.b, size, result);
        break;
    }
    case Op::AddA:
    case Op::SubA:
    case Op::CmpA: {
        a = readOperand(s, in.a, size);
        if (size == 2) a = signExtend16(a);
        b = s.a[in.b.reg];
        if (in.op == Op::AddA) {
            s.a[in.b.reg] = b + a;
        } else if (in.op == Op::SubA) {
            s.a[in.b.reg] = b - a;
        } else {
            result = b - a;
            s.flagC = (b < a) ? 1 : 0;
            s.flagV = (((b ^ a) & (b ^ result)) & 0x80000000u) ? 1 : 0;
            s.flagN = (result & 0x80000000u) ? 1 : 0;
            s.flagZ = result == 0 ? 1 : 0;
        }
        break;
    }
    case Op::AddQ:
    case Op::SubQ: {
        RmwDest dst;
        b = dst.begin(s, in.b, size);
        a = in.imm;
        if (in.op == Op::AddQ) {
            result = (b + a) & maskFor(size);
            setAddFlags(s, b, a, result, size, false);
        } else {
            result = (b - a) & maskFor(size);
            setSubFlags(s, b, a, result, size, false);
        }
        dst.finish(s, in.b, size, result);
        break;
    }
    case Op::AddAn:
        s.a[in.b.reg] += in.imm;
        break;
    case Op::SubAn:
        s.a[in.b.reg] -= in.imm;
        break;
    case Op::AddX:
    case Op::SubX: {
        a = readOperand(s, in.a, size);
        RmwDest dst;
        b = dst.begin(s, in.b, size);
        if (in.op == Op::AddX) {
            result = (b + a + s.flagX) & maskFor(size);
            setAddFlags(s, b, a, result, size, true);
        } else {
            result = (b - a - s.flagX) & maskFor(size);
            setSubFlags(s, b, a, result, size, true);
        }
        dst.finish(s, in.b, size, result);
        break;
    }
    case Op::Neg: {
        RmwDest dst;
        b = dst.begin(s, in.b, size);
        result = (0 - b) & maskFor(size);
        setNegFlags(s, b, result, size, false);
        dst.finish(s, in.b, size, result);
        break;
    }
    case Op::NegX: {
        RmwDest dst;
        b = dst.begin(s, in.b, size);
        result = (0 - b - s.flagX) & maskFor(size);
        setNegFlags(s, b, result, size, true);
        dst.finish(s, in.b, size, result);
        break;
    }
    case Op::Not: {
        RmwDest dst;
        b = dst.begin(s, in.b, size);
        result = (~b) & maskFor(size);
        setLogicFlags(s, result, size);
        dst.finish(s, in.b, size, result);
        break;
    }
    case Op::Clr:
        writeOperand(s, in.b, size, 0);
        s.flagN = s.flagV = s.flagC = 0;
        s.flagZ = 1;
        break;
    case Op::Tst:
        b = readOperand(s, in.b, size);
        setLogicFlags(s, b, size);
        break;
    case Op::Ext: {
        RmwDest dst;
        b = dst.begin(s, in.b, in.srcSize);
        u32 ext = in.srcSize == 1 ? signExtend8(b) : signExtend16(b);
        result = ext & maskFor(in.size);
        dst.finish(s, in.b, in.size, result);
        setLogicFlags(s, result, in.size);
        break;
    }
    case Op::Swap: {
        b = s.d[in.b.reg];
        result = (b << 16) | (b >> 16);
        s.d[in.b.reg] = result;
        setLogicFlags(s, result, 4);
        break;
    }
    case Op::Abcd:
    case Op::Sbcd: {
        a = readOperand(s, in.a, 1);
        RmwDest dst;
        b = dst.begin(s, in.b, 1);
        result = m68k_abcd(&s, b, a, in.op == Op::Sbcd);
        dst.finish(s, in.b, 1, result);
        break;
    }
    case Op::Nbcd: {
        RmwDest dst;
        b = dst.begin(s, in.b, 1);
        result = m68k_nbcd(&s, b);
        dst.finish(s, in.b, 1, result);
        break;
    }
    case Op::Tas: {
        RmwDest dst;
        b = dst.begin(s, in.b, 1);
        result = m68k_tas(&s, b);
        dst.finish(s, in.b, 1, result);
        break;
    }
    case Op::MulU:
    case Op::MulS:
        a = readOperand(s, in.a, 2);
        b = s.d[in.b.reg];
        result = in.op == Op::MulU ? m68k_mulu_value(&s, a, b) : m68k_muls_value(&s, a, b);
        s.d[in.b.reg] = result;
        break;
    case Op::DivU:
    case Op::DivS:
        a = readOperand(s, in.a, 2);
        b = s.d[in.b.reg];
        result = in.op == Op::DivU ? m68k_divu(&s, b, a) : m68k_divs(&s, b, a);
        if (s.exc == 0) s.d[in.b.reg] = result;
        break;
    case Op::Asl:
    case Op::Asr:
    case Op::Lsl:
    case Op::Lsr:
    case Op::Rol:
    case Op::Ror:
    case Op::Roxl:
    case Op::Roxr: {
        RmwDest dst;
        b = dst.begin(s, in.b, size);
        u32 count = in.imm;
        if (in.a.kind == Operand::Kind::Dn) count = s.d[in.a.reg] & 63;
        u8 op = in.op == Op::Asl ? 0 : in.op == Op::Asr ? 1 :
            in.op == Op::Lsl                            ? 2 :
            in.op == Op::Lsr                            ? 3 :
            in.op == Op::Rol                            ? 4 :
            in.op == Op::Ror                            ? 5 :
            in.op == Op::Roxl                           ? 6 :
                                                          7;
        result = m68k_shift(&s, op, size, b, count);
        dst.finish(s, in.b, size, result);
        break;
    }
    case Op::Btst:
    case Op::Bset:
    case Op::Bclr:
    case Op::Bchg: {
        RmwDest dst;
        b = in.op == Op::Btst ? readOperand(s, in.b, size) : dst.begin(s, in.b, size);
        u32 bit = in.a.kind == Operand::Kind::Dn ? s.d[in.a.reg] : in.a.imm;
        u8 op = in.op == Op::Btst ? 0 : in.op == Op::Bset ? 1 :
            in.op == Op::Bclr                             ? 2 :
                                                            3;
        result = m68k_bitop(&s, op, b, bit, size);
        if (in.op != Op::Btst) dst.finish(s, in.b, size, result);
        break;
    }
    case Op::Lea:
        s.a[in.b.reg] = addressOfOperand(s, in.a);
        break;
    case Op::Pea:
        m68k_push32(s, addressOfOperand(s, in.a));
        break;
    case Op::Bcc:
        s.pc = evaluateCondition(in.cond, s) ? in.target : fallthrough;
        return;
    case Op::Bra:
        s.pc = in.target;
        return;
    case Op::Jmp:
        s.pc = addressOfOperand(s, in.a);
        return;
    case Op::Jsr:
        m68k_push32(s, fallthrough);
        s.pc = addressOfOperand(s, in.a);
        return;
    case Op::Rts: m68k_rts(&s); return;
    case Op::Rte: m68k_rte(&s); return;
    case Op::Rtr: m68k_rtr(&s); return;
    case Op::DBcc: {
        if (!evaluateCondition(in.cond, s)) {
            u32 v = s.d[in.b.reg] & 0xFFFF;
            v = (v - 1) & 0xFFFF;
            s.d[in.b.reg] = (s.d[in.b.reg] & 0xFFFF0000u) | v;
            if (v != 0xFFFF) {
                s.pc = in.target;
                return;
            }
        }
        s.pc = fallthrough;
        return;
    }
    case Op::Scc:
        writeOperand(s, in.b, 1, evaluateCondition(in.cond, s) ? 0xFF : 0x00);
        break;
    case Op::Link:
        m68k_link(&s, in.b.reg, static_cast<s16>(in.imm));
        break;
    case Op::Unlk:
        m68k_unlk(&s, in.b.reg);
        break;
    case Op::MoveM:
        movemTransfer(s, in);
        break;
    case Op::MoveP:
        if (in.toMemory) {
            u32 v = s.d[in.a.reg];
            m68k_movep_write(&s, addressOfOperand(s, in.b), size, v);
        } else {
            u32 v = m68k_movep_read(&s, addressOfOperand(s, in.b), size);
            if (size == 2)
                s.d[in.a.reg] = (s.d[in.a.reg] & 0xFFFF0000u) | (v & 0xFFFF);
            else
                s.d[in.a.reg] = v;
        }
        break;
    case Op::MoveFromSR: {
        u32 sr = composeSR(s);
        writeOperand(s, in.b, 2, sr);
        break;
    }
    case Op::MoveToSR:
        m68k_move_to_sr(&s, readOperand(s, in.a, 2));
        break;
    case Op::MoveFromCCR: {
        u32 ccr = ccrFromFlags(s);
        writeOperand(s, in.b, 2, ccr);
        break;
    }
    case Op::MoveToCCR:
        m68k_move_to_ccr(&s, readOperand(s, in.a, 2));
        break;
    case Op::LogicalStatus:
        m68k_logical_status(&s, in.imm, in.subop);
        break;
    case Op::MoveUSP:
        m68k_move_usp(&s, in.a.reg, in.toMemory);
        break;
    case Op::Exg: {
        u32 av = in.a.kind == Operand::Kind::An ? s.a[in.a.reg] : s.d[in.a.reg];
        u32 bv = in.b.kind == Operand::Kind::An ? s.a[in.b.reg] : s.d[in.b.reg];
        if (in.a.kind == Operand::Kind::An)
            s.a[in.a.reg] = bv;
        else
            s.d[in.a.reg] = bv;
        if (in.b.kind == Operand::Kind::An)
            s.a[in.b.reg] = av;
        else
            s.d[in.b.reg] = av;
        break;
    }
    case Op::Chk:
        a = readOperand(s, in.a, 2);
        m68k_chk(&s, s.d[in.b.reg], a, static_cast<u16>(in.b.reg));
        break;
    case Op::Trap:
        s.pc = fallthrough;
        m68k_trap(&s, in.imm);
        return;
    case Op::LineException:
        // Line-A/Line-F push the instruction's own address (handlers
        // resume at the next instruction by adjusting the stacked PC),
        // unlike TRAP which pushes the fallthrough address.
        s.pc = in.guestAddress;
        m68k_take_exception(s, static_cast<u16>(in.imm));
        return;
    case Op::TrapV:
        s.pc = fallthrough;
        if (s.flagV) m68k_trap(&s, 7);
        return;
    case Op::Stop:
        s.pc = fallthrough;
        setSR(s, static_cast<u16>(in.imm));
        s.stopped = 1;
        return;
    case Op::Reset:
        break;
    case Op::Illegal:
        s.pc = fallthrough;
        m68k_illegal(&s);
        return;
    }
    if (in.suppressFlags) restoreFlags(s, saved);
}

bool executeBlock(M68KState& state, const Block& block) {
    for (const auto& in : block.code) {
        executeInsn(state, in, block.fallthrough);
        if (state.exc != 0) return false;
        if (state.stopped) return true;
        if (in.isTerminator()) return true;
        if (state.pc != block.start && in.isTerminator()) return true;
    }
    if (block.fallsThrough) state.pc = block.fallthrough;
    return true;
}

} // namespace RetroRecomp::ir
