#include "snes/cpu/interp.h"
#include "snes/bus.h"

namespace RetroRecomp::snes {
namespace {

// Effective address: 8-bit data bank + 16-bit offset. All 65C816 multi-byte
// accesses wrap within the bank (offset arithmetic is 16-bit).
struct EAddr {
    u8 bank = 0;
    u16 off = 0;
};

struct Exec {
    SnesCpuState& s;
    SnesBus& bus;
    SnesInsn insn;
    bool m16 = false;
    bool x16 = false;

    Exec(SnesCpuState& state, SnesBus& memory, const SnesInsn& decoded)
        : s(state), bus(memory), insn(decoded) {
        m16 = snesCpuM16(s);
        x16 = snesCpuX16(s);
    }

    // --- memory ---------------------------------------------------------
    u8 read8(u8 bank, u16 off) const { return bus.read((static_cast<u32>(bank) << 16) | off); }
    void write8(u8 bank, u16 off, u8 value) { bus.write((static_cast<u32>(bank) << 16) | off, value); }
    u16 read16(u8 bank, u16 off) const {
        const u16 lo = read8(bank, off);
        const u16 hi = read8(bank, static_cast<u16>(off + 1));
        return static_cast<u16>(lo | (hi << 8));
    }
    u32 read24(u8 bank, u16 off) const {
        const u32 lo = read8(bank, off);
        const u32 mid = read8(bank, static_cast<u16>(off + 1));
        const u32 hi = read8(bank, static_cast<u16>(off + 2));
        return lo | (mid << 8) | (hi << 16);
    }
    u16 readData(EAddr e, bool wide) const {
        const u16 lo = read8(e.bank, e.off);
        if (!wide) return lo;
        return static_cast<u16>(lo | (static_cast<u16>(read8(e.bank, static_cast<u16>(e.off + 1))) << 8));
    }
    void writeData(EAddr e, u16 value, bool wide) {
        write8(e.bank, e.off, static_cast<u8>(value & 0xFF));
        if (wide) write8(e.bank, static_cast<u16>(e.off + 1), static_cast<u8>(value >> 8));
    }

    // --- stack (always bank 0) -------------------------------------------
    void push8(u8 value) {
        write8(0, s.s, value);
        if (s.e) s.s = static_cast<u16>(0x0100 | ((s.s - 1) & 0x00FF));
        else s.s = static_cast<u16>(s.s - 1);
    }
    void push16(u16 value) {
        push8(static_cast<u8>(value >> 8));
        push8(static_cast<u8>(value & 0xFF));
    }
    u8 pull8() {
        if (s.e) s.s = static_cast<u16>(0x0100 | ((s.s + 1) & 0x00FF));
        else s.s = static_cast<u16>(s.s + 1);
        return read8(0, s.s);
    }
    u16 pull16() {
        const u16 lo = pull8();
        const u16 hi = pull8();
        return static_cast<u16>(lo | (hi << 8));
    }

    // --- flags -----------------------------------------------------------
    bool flag(u8 f) const { return (s.p & f) != 0; }
    void setFlag(u8 f, bool v) {
        if (v) s.p |= f;
        else s.p &= static_cast<u8>(~f);
    }
    void setNZ(u16 value, bool wide) {
        if (wide) {
            setFlag(kCpuFlagN, (value & 0x8000) != 0);
            setFlag(kCpuFlagZ, value == 0);
        } else {
            setFlag(kCpuFlagN, (value & 0x0080) != 0);
            setFlag(kCpuFlagZ, (value & 0x00FF) == 0);
        }
    }
    void setNZ16(u16 value) { setNZ(value, true); }
    void setNZ8(u8 value) {
        setFlag(kCpuFlagN, (value & 0x80) != 0);
        setFlag(kCpuFlagZ, value == 0);
    }

    // --- effective address ------------------------------------------------
    EAddr effective(SnesAddrMode mode) const {
        EAddr e;
        const u16 dp = s.e ? 0 : s.d;
        const u16 xv = snesCpuReadX(s, x16);
        const u16 yv = snesCpuReadY(s, x16);
        const u16 op16 = static_cast<u16>(insn.operand & 0xFFFF);
        const u8 op8 = static_cast<u8>(insn.operand & 0xFF);
        switch (mode) {
        case SnesAddrMode::Direct:
            e.bank = 0;
            e.off = static_cast<u16>(dp + op8);
            break;
        case SnesAddrMode::DirectX:
            e.bank = 0;
            e.off = static_cast<u16>(dp + op8 + xv);
            break;
        case SnesAddrMode::DirectY:
            e.bank = 0;
            e.off = static_cast<u16>(dp + op8 + yv);
            break;
        case SnesAddrMode::DirectIndirect:
            e.bank = s.dbr;
            e.off = read16(0, static_cast<u16>(dp + op8));
            break;
        case SnesAddrMode::DirectIndirectX:
            e.bank = s.dbr;
            e.off = read16(0, static_cast<u16>(dp + op8 + xv));
            break;
        case SnesAddrMode::DirectIndirectY:
            e.bank = s.dbr;
            e.off = static_cast<u16>(read16(0, static_cast<u16>(dp + op8)) + yv);
            break;
        case SnesAddrMode::DirectIndirectLong: {
            const u32 ptr = read24(0, static_cast<u16>(dp + op8));
            e.bank = static_cast<u8>(ptr >> 16);
            e.off = static_cast<u16>(ptr & 0xFFFF);
            break;
        }
        case SnesAddrMode::DirectIndirectLongY: {
            const u32 ptr = (read24(0, static_cast<u16>(dp + op8)) + yv) & 0xFFFFFF;
            e.bank = static_cast<u8>(ptr >> 16);
            e.off = static_cast<u16>(ptr & 0xFFFF);
            break;
        }
        case SnesAddrMode::Absolute:
            e.bank = s.dbr;
            e.off = op16;
            break;
        case SnesAddrMode::AbsoluteX:
            e.bank = s.dbr;
            e.off = static_cast<u16>(op16 + xv);
            break;
        case SnesAddrMode::AbsoluteY:
            e.bank = s.dbr;
            e.off = static_cast<u16>(op16 + yv);
            break;
        case SnesAddrMode::AbsoluteLong:
            e.bank = static_cast<u8>((insn.operand >> 16) & 0xFF);
            e.off = op16;
            break;
        case SnesAddrMode::AbsoluteLongX: {
            const u32 addr = (insn.operand + xv) & 0xFFFFFF;
            e.bank = static_cast<u8>(addr >> 16);
            e.off = static_cast<u16>(addr & 0xFFFF);
            break;
        }
        case SnesAddrMode::StackRelative:
            e.bank = 0;
            e.off = static_cast<u16>(s.s + op8);
            break;
        case SnesAddrMode::StackRelativeIndirectY:
            e.bank = s.dbr;
            e.off = static_cast<u16>(read16(0, static_cast<u16>(s.s + op8)) + yv);
            break;
        default:
            break;
        }
        return e;
    }

    // --- ALU helpers ------------------------------------------------------
    static u16 bcdAdd(u16 a, u16 b, bool wide, bool& carry) {
        const int nibbles = wide ? 4 : 2;
        u32 result = 0;
        u32 c = carry ? 1u : 0u;
        for (int i = 0; i < nibbles; ++i) {
            u32 da = (a >> (4 * i)) & 0xF;
            u32 db = (b >> (4 * i)) & 0xF;
            u32 sum = da + db + c;
            if (sum > 9) sum += 6;
            c = (sum > 0xF) ? 1u : 0u;
            result |= (sum & 0xF) << (4 * i);
        }
        carry = c != 0;
        return static_cast<u16>(result);
    }
    static u16 bcdSub(u16 a, u16 b, bool wide, bool& carry) {
        const int nibbles = wide ? 4 : 2;
        u32 result = 0;
        int borrow = carry ? 0 : 1;
        for (int i = 0; i < nibbles; ++i) {
            int d = static_cast<int>((a >> (4 * i)) & 0xF) -
                    static_cast<int>((b >> (4 * i)) & 0xF) - borrow;
            if (d < 0) {
                d += 10;
                borrow = 1;
            } else {
                borrow = 0;
            }
            result |= static_cast<u32>(d) << (4 * i);
        }
        carry = (borrow == 0);
        return static_cast<u16>(result);
    }

    void doAdc(u16 value, bool wide) {
        const u16 mask = wide ? 0xFFFF : 0x00FF;
        const u16 signMask = wide ? 0x8000 : 0x0080;
        const u16 a = static_cast<u16>(s.a & mask);
        const u16 b = static_cast<u16>(value & mask);
        const bool cin = flag(kCpuFlagC);
        u16 res = 0;
        bool cout = false;
        bool vout = false;
        if (flag(kCpuFlagD)) {
            bool c = cin;
            res = bcdAdd(a, b, wide, c);
            cout = c;
            // V is undefined for decimal results; keep the binary-add result
            // so tests and hardware quirks stay deterministic.
            const u16 bres = static_cast<u16>((static_cast<u32>(a) + b + (cin ? 1 : 0)) & mask);
            vout = (((~(a ^ b)) & (a ^ bres)) & signMask) != 0;
        } else {
            const u32 sum = static_cast<u32>(a) + b + (cin ? 1 : 0);
            res = static_cast<u16>(sum & mask);
            cout = sum > mask;
            vout = ((static_cast<u16>(~(a ^ b)) & static_cast<u16>(a ^ res)) & signMask) != 0;
        }
        setFlag(kCpuFlagC, cout);
        setFlag(kCpuFlagV, vout);
        setNZ(res, wide);
        snesCpuWriteA(s, res, wide);
    }

    void doSbc(u16 value, bool wide) {
        const u16 mask = wide ? 0xFFFF : 0x00FF;
        const u16 signMask = wide ? 0x8000 : 0x0080;
        const u16 a = static_cast<u16>(s.a & mask);
        const u16 b = static_cast<u16>(value & mask);
        const bool cin = flag(kCpuFlagC);
        u16 res = 0;
        bool cout = false;
        bool vout = false;
        if (flag(kCpuFlagD)) {
            bool c = cin;
            res = bcdSub(a, b, wide, c);
            cout = c;
            const u32 rhs = static_cast<u32>(b) + (cin ? 0 : 1);
            const u16 bres = static_cast<u16>((static_cast<u32>(a) - rhs) & mask);
            vout = ((static_cast<u16>(a ^ b) & static_cast<u16>(a ^ bres)) & signMask) != 0;
        } else {
            const u32 rhs = static_cast<u32>(b) + (cin ? 0 : 1);
            res = static_cast<u16>((static_cast<u32>(a) - rhs) & mask);
            cout = static_cast<u32>(a) >= rhs;
            vout = ((static_cast<u16>(a ^ b) & static_cast<u16>(a ^ res)) & signMask) != 0;
        }
        setFlag(kCpuFlagC, cout);
        setFlag(kCpuFlagV, vout);
        setNZ(res, wide);
        snesCpuWriteA(s, res, wide);
    }

    void doCompare(u16 reg, u16 value, bool wide) {
        const u16 mask = wide ? 0xFFFF : 0x00FF;
        const u32 a = reg & mask;
        const u32 b = value & mask;
        const u16 res = static_cast<u16>((a - b) & mask);
        setFlag(kCpuFlagC, a >= b);
        setNZ(res, wide);
    }

    u16 readA(bool wide) const { return snesCpuReadA(s, wide); }
    u16 readX(bool wide) const { return snesCpuReadX(s, wide); }
    u16 readY(bool wide) const { return snesCpuReadY(s, wide); }
    void writeA(u16 value, bool wide) { snesCpuWriteA(s, value, wide); }
    void writeX(u16 value, bool wide) { snesCpuWriteX(s, value, wide); }
    void writeY(u16 value, bool wide) { snesCpuWriteY(s, value, wide); }

    void setRegNZ(u16 value, bool wide) { setNZ(value, wide); }
};

void executeInterrupt(SnesCpuState& s, SnesBus& bus, u8 vectorLow, bool softwareBreak) {
    Exec x(s, bus, SnesInsn{});
    if (!s.e) x.push8(s.pbr);
    x.push8(static_cast<u8>(s.pc >> 8));
    x.push8(static_cast<u8>(s.pc & 0xFF));
    x.push8(snesCpuStatusForPush(s, softwareBreak));
    s.p = static_cast<u8>((s.p & ~kCpuFlagD) | kCpuFlagI);
    snesCpuEnforceEmulationFlags(s);
    s.pbr = 0;
    s.pc = bus.read16(0x00FF00u | vectorLow);
    s.waiting = 0;
}

} // namespace

void snesCpuReset(SnesCpuState& cpu, SnesBus& bus) {
    cpu = SnesCpuState{};
    cpu.bus = &bus;
    cpu.e = 1;
    cpu.p = static_cast<u8>(kCpuFlagI | kCpuFlagM | kCpuFlagX);
    cpu.s = 0x01FF;
    cpu.d = 0;
    cpu.dbr = 0;
    cpu.pbr = 0;
    cpu.pc = bus.read16(0x00FFFCu);
}

bool snesCpuNmi(SnesCpuState& cpu, SnesBus& bus) {
    if (cpu.stopped) return false;
    executeInterrupt(cpu, bus, cpu.e ? 0xFA : 0xEA, false);
    return true;
}

bool snesCpuIrq(SnesCpuState& cpu, SnesBus& bus) {
    if (cpu.stopped || (cpu.p & kCpuFlagI)) return false;
    executeInterrupt(cpu, bus, cpu.e ? 0xFE : 0xEE, false);
    return true;
}

SnesStepResult snesCpuStep(SnesCpuState& cpu) {
    SnesStepResult out;
    if (!cpu.bus) {
        out.ok = false;
        out.error = "CPU has no bus";
        return out;
    }
    if (cpu.waiting || cpu.stopped) return out; // resume on interrupt / reset
    SnesBus& bus = *cpu.bus;
    const SnesDecodeOutcome dec = decodeSnesAt(bus, cpu.pbr, cpu.pc, snesCpuM16(cpu), snesCpuX16(cpu));
    if (!dec.ok) {
        out.ok = false;
        out.error = dec.error;
        return out;
    }
    return snesExecuteInsn(cpu, dec.insn);
}

SnesStepResult snesExecuteInsn(SnesCpuState& cpu, const SnesInsn& decoded) {
    SnesStepResult out;
    if (!cpu.bus) {
        out.ok = false;
        out.error = "CPU has no bus";
        return out;
    }
    SnesBus& bus = *cpu.bus;
    const SnesInsn insn = decoded;
    cpu.pc = static_cast<u16>(cpu.pc + insn.length);
    const u16 nextPc = cpu.pc;

    Exec x(cpu, bus, insn);
    const bool m = x.m16;
    const bool xi = x.x16;
    const u16 op16 = static_cast<u16>(insn.operand & 0xFFFF);
    const u8 op8 = static_cast<u8>(insn.operand & 0xFF);

    bool branchTaken = false;
    auto branch = [&](bool take) {
        if (take) {
            branchTaken = true;
            cpu.pc = static_cast<u16>(cpu.pc + insn.displacement);
        }
    };

    switch (insn.mnemonic) {
    // --- loads / stores -------------------------------------------------
    case SnesMnemonic::Lda: {
        u16 value = 0;
        if (insn.mode == SnesAddrMode::Immediate) value = static_cast<u16>(insn.operand & (m ? 0xFFFF : 0xFF));
        else value = x.readData(x.effective(insn.mode), m);
        x.writeA(value, m);
        x.setNZ(value, m);
        break;
    }
    case SnesMnemonic::Ldx: {
        u16 value = 0;
        if (insn.mode == SnesAddrMode::Immediate) value = static_cast<u16>(insn.operand & (xi ? 0xFFFF : 0xFF));
        else value = x.readData(x.effective(insn.mode), xi);
        x.writeX(value, xi);
        x.setNZ(value, xi);
        break;
    }
    case SnesMnemonic::Ldy: {
        u16 value = 0;
        if (insn.mode == SnesAddrMode::Immediate) value = static_cast<u16>(insn.operand & (xi ? 0xFFFF : 0xFF));
        else value = x.readData(x.effective(insn.mode), xi);
        x.writeY(value, xi);
        x.setNZ(value, xi);
        break;
    }
    case SnesMnemonic::Sta:
        x.writeData(x.effective(insn.mode), x.readA(m), m);
        break;
    case SnesMnemonic::Stx:
        x.writeData(x.effective(insn.mode), x.readX(xi), xi);
        break;
    case SnesMnemonic::Sty:
        x.writeData(x.effective(insn.mode), x.readY(xi), xi);
        break;
    case SnesMnemonic::Stz:
        x.writeData(x.effective(insn.mode), 0, m);
        break;

    // --- ALU with accumulator ------------------------------------------
    case SnesMnemonic::Ora: {
        const u16 value = insn.mode == SnesAddrMode::Immediate
                              ? static_cast<u16>(insn.operand & (m ? 0xFFFF : 0xFF))
                              : x.readData(x.effective(insn.mode), m);
        const u16 res = static_cast<u16>((x.readA(m) | value) & (m ? 0xFFFF : 0xFF));
        x.writeA(res, m);
        x.setNZ(res, m);
        break;
    }
    case SnesMnemonic::And: {
        const u16 value = insn.mode == SnesAddrMode::Immediate
                              ? static_cast<u16>(insn.operand & (m ? 0xFFFF : 0xFF))
                              : x.readData(x.effective(insn.mode), m);
        const u16 res = static_cast<u16>((x.readA(m) & value) & (m ? 0xFFFF : 0xFF));
        x.writeA(res, m);
        x.setNZ(res, m);
        break;
    }
    case SnesMnemonic::Eor: {
        const u16 value = insn.mode == SnesAddrMode::Immediate
                              ? static_cast<u16>(insn.operand & (m ? 0xFFFF : 0xFF))
                              : x.readData(x.effective(insn.mode), m);
        const u16 res = static_cast<u16>((x.readA(m) ^ value) & (m ? 0xFFFF : 0xFF));
        x.writeA(res, m);
        x.setNZ(res, m);
        break;
    }
    case SnesMnemonic::Adc: {
        const u16 value = insn.mode == SnesAddrMode::Immediate
                              ? static_cast<u16>(insn.operand & (m ? 0xFFFF : 0xFF))
                              : x.readData(x.effective(insn.mode), m);
        x.doAdc(value, m);
        break;
    }
    case SnesMnemonic::Sbc: {
        const u16 value = insn.mode == SnesAddrMode::Immediate
                              ? static_cast<u16>(insn.operand & (m ? 0xFFFF : 0xFF))
                              : x.readData(x.effective(insn.mode), m);
        x.doSbc(value, m);
        break;
    }
    case SnesMnemonic::Cmp: {
        const u16 value = insn.mode == SnesAddrMode::Immediate
                              ? static_cast<u16>(insn.operand & (m ? 0xFFFF : 0xFF))
                              : x.readData(x.effective(insn.mode), m);
        x.doCompare(x.readA(m), value, m);
        break;
    }
    case SnesMnemonic::Cpx: {
        const u16 value = insn.mode == SnesAddrMode::Immediate
                              ? static_cast<u16>(insn.operand & (xi ? 0xFFFF : 0xFF))
                              : x.readData(x.effective(insn.mode), xi);
        x.doCompare(x.readX(xi), value, xi);
        break;
    }
    case SnesMnemonic::Cpy: {
        const u16 value = insn.mode == SnesAddrMode::Immediate
                              ? static_cast<u16>(insn.operand & (xi ? 0xFFFF : 0xFF))
                              : x.readData(x.effective(insn.mode), xi);
        x.doCompare(x.readY(xi), value, xi);
        break;
    }
    case SnesMnemonic::Bit: {
        const u16 value = insn.mode == SnesAddrMode::Immediate
                              ? static_cast<u16>(insn.operand & (m ? 0xFFFF : 0xFF))
                              : x.readData(x.effective(insn.mode), m);
        const u16 mask = m ? 0xFFFF : 0xFF;
        x.setFlag(kCpuFlagZ, (static_cast<u16>(x.readA(m) & value) & mask) == 0);
        if (insn.mode != SnesAddrMode::Immediate) {
            x.setFlag(kCpuFlagN, (value & (m ? 0x8000 : 0x80)) != 0);
            x.setFlag(kCpuFlagV, (value & (m ? 0x4000 : 0x40)) != 0);
        }
        break;
    }
    case SnesMnemonic::Tsb:
    case SnesMnemonic::Trb: {
        const EAddr e = x.effective(insn.mode);
        const u16 mask = m ? 0xFFFF : 0xFF;
        const u16 mem = x.readData(e, m);
        const u16 a = static_cast<u16>(x.readA(m) & mask);
        x.setFlag(kCpuFlagZ, (a & mem) == 0);
        const u16 res = (insn.mnemonic == SnesMnemonic::Tsb)
                            ? static_cast<u16>(mem | a)
                            : static_cast<u16>(mem & ~a);
        x.writeData(e, res, m);
        break;
    }

    // --- increments / decrements ---------------------------------------
    case SnesMnemonic::Inc: {
        const u16 mask = m ? 0xFFFF : 0xFF;
        if (insn.mode == SnesAddrMode::Accumulator) {
            const u16 res = static_cast<u16>((x.readA(m) + 1) & mask);
            x.writeA(res, m);
            x.setNZ(res, m);
        } else {
            const EAddr e = x.effective(insn.mode);
            const u16 res = static_cast<u16>((x.readData(e, m) + 1) & mask);
            x.writeData(e, res, m);
            x.setNZ(res, m);
        }
        break;
    }
    case SnesMnemonic::Dec: {
        const u16 mask = m ? 0xFFFF : 0xFF;
        if (insn.mode == SnesAddrMode::Accumulator) {
            const u16 res = static_cast<u16>((x.readA(m) - 1) & mask);
            x.writeA(res, m);
            x.setNZ(res, m);
        } else {
            const EAddr e = x.effective(insn.mode);
            const u16 res = static_cast<u16>((x.readData(e, m) - 1) & mask);
            x.writeData(e, res, m);
            x.setNZ(res, m);
        }
        break;
    }
    case SnesMnemonic::Inx: {
        const u16 res = static_cast<u16>((x.readX(xi) + 1) & (xi ? 0xFFFF : 0xFF));
        x.writeX(res, xi);
        x.setNZ(res, xi);
        break;
    }
    case SnesMnemonic::Iny: {
        const u16 res = static_cast<u16>((x.readY(xi) + 1) & (xi ? 0xFFFF : 0xFF));
        x.writeY(res, xi);
        x.setNZ(res, xi);
        break;
    }
    case SnesMnemonic::Dex: {
        const u16 res = static_cast<u16>((x.readX(xi) - 1) & (xi ? 0xFFFF : 0xFF));
        x.writeX(res, xi);
        x.setNZ(res, xi);
        break;
    }
    case SnesMnemonic::Dey: {
        const u16 res = static_cast<u16>((x.readY(xi) - 1) & (xi ? 0xFFFF : 0xFF));
        x.writeY(res, xi);
        x.setNZ(res, xi);
        break;
    }

    // --- shifts / rotates ------------------------------------------------
    case SnesMnemonic::Asl:
    case SnesMnemonic::Lsr:
    case SnesMnemonic::Rol:
    case SnesMnemonic::Ror: {
        const u16 mask = m ? 0xFFFF : 0xFF;
        const u16 msb = m ? 0x8000 : 0x80;
        const bool isAcc = insn.mode == SnesAddrMode::Accumulator;
        EAddr e;
        if (!isAcc) e = x.effective(insn.mode);
        const u16 value = static_cast<u16>((isAcc ? x.readA(m) : x.readData(e, m)) & mask);
        const bool oldC = x.flag(kCpuFlagC);
        u16 res = 0;
        bool newC = false;
        switch (insn.mnemonic) {
        case SnesMnemonic::Asl:
            newC = (value & msb) != 0;
            res = static_cast<u16>((value << 1) & mask);
            break;
        case SnesMnemonic::Lsr:
            newC = (value & 1) != 0;
            res = static_cast<u16>(value >> 1);
            break;
        case SnesMnemonic::Rol:
            newC = (value & msb) != 0;
            res = static_cast<u16>(((value << 1) | (oldC ? 1 : 0)) & mask);
            break;
        case SnesMnemonic::Ror:
            newC = (value & 1) != 0;
            res = static_cast<u16>((value >> 1) | (oldC ? msb : 0));
            break;
        default:
            break;
        }
        x.setFlag(kCpuFlagC, newC);
        x.setNZ(res, m);
        if (isAcc) x.writeA(res, m);
        else x.writeData(e, res, m);
        break;
    }

    // --- flag operations --------------------------------------------------
    case SnesMnemonic::Clc: x.setFlag(kCpuFlagC, false); break;
    case SnesMnemonic::Sec: x.setFlag(kCpuFlagC, true); break;
    case SnesMnemonic::Cli: x.setFlag(kCpuFlagI, false); break;
    case SnesMnemonic::Sei: x.setFlag(kCpuFlagI, true); break;
    case SnesMnemonic::Clv: x.setFlag(kCpuFlagV, false); break;
    case SnesMnemonic::Cld: x.setFlag(kCpuFlagD, false); break;
    case SnesMnemonic::Sed: x.setFlag(kCpuFlagD, true); break;
    case SnesMnemonic::Rep:
        cpu.p = static_cast<u8>(cpu.p & ~op8);
        snesCpuEnforceEmulationFlags(cpu);
        break;
    case SnesMnemonic::Sep:
        cpu.p = static_cast<u8>(cpu.p | op8);
        snesCpuEnforceEmulationFlags(cpu);
        break;

    // --- branches / jumps --------------------------------------------------
    case SnesMnemonic::Bpl: branch(!x.flag(kCpuFlagN)); break;
    case SnesMnemonic::Bmi: branch(x.flag(kCpuFlagN)); break;
    case SnesMnemonic::Bvc: branch(!x.flag(kCpuFlagV)); break;
    case SnesMnemonic::Bvs: branch(x.flag(kCpuFlagV)); break;
    case SnesMnemonic::Bcc: branch(!x.flag(kCpuFlagC)); break;
    case SnesMnemonic::Bcs: branch(x.flag(kCpuFlagC)); break;
    case SnesMnemonic::Bne: branch(!x.flag(kCpuFlagZ)); break;
    case SnesMnemonic::Beq: branch(x.flag(kCpuFlagZ)); break;
    case SnesMnemonic::Bra: branch(true); break;
    case SnesMnemonic::Brl: cpu.pc = static_cast<u16>(cpu.pc + insn.displacement); break;
    case SnesMnemonic::Per:
        x.push16(static_cast<u16>(cpu.pc + insn.displacement));
        break;
    case SnesMnemonic::Pea:
        x.push16(op16);
        break;
    case SnesMnemonic::Pei: {
        const u16 dp = cpu.e ? 0 : cpu.d;
        x.push16(x.read16(0, static_cast<u16>(dp + op8)));
        break;
    }
    case SnesMnemonic::Jmp:
        if (insn.mode == SnesAddrMode::Absolute) {
            cpu.pc = op16;
        } else if (insn.mode == SnesAddrMode::AbsoluteIndirect) {
            cpu.pc = x.read16(0, op16);
        } else { // AbsoluteIndirectX
            cpu.pc = x.read16(cpu.pbr, static_cast<u16>(op16 + x.readX(xi)));
        }
        break;
    case SnesMnemonic::Jml:
        if (insn.mode == SnesAddrMode::AbsoluteLong) {
            cpu.pbr = static_cast<u8>((insn.operand >> 16) & 0xFF);
            cpu.pc = op16;
        } else { // AbsoluteIndirectLong
            const u32 ptr = x.read24(0, op16);
            cpu.pbr = static_cast<u8>(ptr >> 16);
            cpu.pc = static_cast<u16>(ptr & 0xFFFF);
        }
        break;
    case SnesMnemonic::Jsr:
        if (insn.mode == SnesAddrMode::Absolute) {
            x.push16(static_cast<u16>(cpu.pc - 1));
            cpu.pc = op16;
        } else { // AbsoluteIndirectX (JSR (abs,X))
            const u16 target = x.read16(cpu.pbr, static_cast<u16>(op16 + x.readX(xi)));
            x.push16(static_cast<u16>(cpu.pc - 1));
            cpu.pc = target;
        }
        break;
    case SnesMnemonic::Jsl:
        x.push8(cpu.pbr);
        x.push16(static_cast<u16>(cpu.pc - 1));
        cpu.pbr = static_cast<u8>((insn.operand >> 16) & 0xFF);
        cpu.pc = op16;
        break;
    case SnesMnemonic::Rts:
        cpu.pc = static_cast<u16>(x.pull16() + 1);
        break;
    case SnesMnemonic::Rtl:
        cpu.pc = static_cast<u16>(x.pull16() + 1);
        cpu.pbr = x.pull8();
        break;

    // --- stack -------------------------------------------------------------
    case SnesMnemonic::Pha:
        if (m) x.push16(cpu.a);
        else x.push8(static_cast<u8>(cpu.a & 0xFF));
        break;
    case SnesMnemonic::Pla: {
        const u16 v = m ? x.pull16() : x.pull8();
        x.writeA(v, m);
        x.setNZ(v, m);
        break;
    }
    case SnesMnemonic::Phx:
        if (xi) x.push16(cpu.x);
        else x.push8(static_cast<u8>(cpu.x & 0xFF));
        break;
    case SnesMnemonic::Plx: {
        const u16 v = xi ? x.pull16() : x.pull8();
        x.writeX(v, xi);
        x.setNZ(v, xi);
        break;
    }
    case SnesMnemonic::Phy:
        if (xi) x.push16(cpu.y);
        else x.push8(static_cast<u8>(cpu.y & 0xFF));
        break;
    case SnesMnemonic::Ply: {
        const u16 v = xi ? x.pull16() : x.pull8();
        x.writeY(v, xi);
        x.setNZ(v, xi);
        break;
    }
    case SnesMnemonic::Php:
        x.push8(snesCpuStatusForPush(cpu, true));
        break;
    case SnesMnemonic::Plp: {
        cpu.p = x.pull8();
        snesCpuEnforceEmulationFlags(cpu);
        break;
    }
    case SnesMnemonic::Phb:
        x.push8(cpu.dbr);
        break;
    case SnesMnemonic::Plb:
        cpu.dbr = x.pull8();
        x.setNZ(cpu.dbr, false);
        break;
    case SnesMnemonic::Phk:
        x.push8(cpu.pbr);
        break;
    case SnesMnemonic::Phd:
        x.push16(cpu.d);
        break;
    case SnesMnemonic::Pld:
        cpu.d = x.pull16();
        x.setNZ(cpu.d, true);
        break;

    // --- transfers -----------------------------------------------------------
    case SnesMnemonic::Tax:
        x.writeX(cpu.a, xi);
        x.setNZ(x.readX(xi), xi);
        break;
    case SnesMnemonic::Tay:
        x.writeY(cpu.a, xi);
        x.setNZ(x.readY(xi), xi);
        break;
    case SnesMnemonic::Txa:
        x.writeA(xi ? cpu.x : static_cast<u16>(cpu.x & 0xFF), m);
        x.setNZ(x.readA(m), m);
        break;
    case SnesMnemonic::Tya:
        x.writeA(xi ? cpu.y : static_cast<u16>(cpu.y & 0xFF), m);
        x.setNZ(x.readA(m), m);
        break;
    case SnesMnemonic::Txy:
        x.writeY(xi ? cpu.x : static_cast<u16>(cpu.x & 0xFF), xi);
        x.setNZ(x.readY(xi), xi);
        break;
    case SnesMnemonic::Tyx:
        x.writeX(xi ? cpu.y : static_cast<u16>(cpu.y & 0xFF), xi);
        x.setNZ(x.readX(xi), xi);
        break;
    case SnesMnemonic::Tsx:
        x.writeX(xi ? cpu.s : static_cast<u16>(cpu.s & 0xFF), xi);
        x.setNZ(x.readX(xi), xi);
        break;
    case SnesMnemonic::Txs:
        if (xi) cpu.s = cpu.x;
        else cpu.s = static_cast<u16>((cpu.s & 0xFF00) | (cpu.x & 0x00FF));
        if (cpu.e) cpu.s = static_cast<u16>(0x0100 | (cpu.s & 0x00FF));
        break;
    case SnesMnemonic::Tcd:
        cpu.d = cpu.a;
        x.setNZ16(cpu.d);
        break;
    case SnesMnemonic::Tdc:
        cpu.a = cpu.d;
        x.setNZ16(cpu.a);
        break;
    case SnesMnemonic::Tcs:
        cpu.s = cpu.a;
        if (cpu.e) cpu.s = static_cast<u16>(0x0100 | (cpu.s & 0x00FF));
        break;
    case SnesMnemonic::Tsc:
        cpu.a = cpu.s;
        x.setNZ16(cpu.a);
        break;
    case SnesMnemonic::Xba: {
        cpu.a = static_cast<u16>((cpu.a >> 8) | (cpu.a << 8));
        x.setNZ8(static_cast<u8>(cpu.a & 0xFF));
        break;
    }
    case SnesMnemonic::Xce: {
        const bool oldC = x.flag(kCpuFlagC);
        const bool oldE = cpu.e != 0;
        cpu.e = oldC ? 1 : 0;
        x.setFlag(kCpuFlagC, oldE);
        if (cpu.e) {
            cpu.p = static_cast<u8>(cpu.p | kCpuFlagM | kCpuFlagX);
            cpu.s = static_cast<u16>(0x0100 | (cpu.s & 0x00FF));
        }
        break;
    }

    // --- interrupts / control ------------------------------------------------
    case SnesMnemonic::Brk:
        executeInterrupt(cpu, bus, cpu.e ? 0xFE : 0xE6, true);
        break;
    case SnesMnemonic::Cop:
        executeInterrupt(cpu, bus, cpu.e ? 0xF4 : 0xE4, true);
        break;
    case SnesMnemonic::Rti: {
        cpu.p = x.pull8();
        snesCpuEnforceEmulationFlags(cpu);
        cpu.pc = x.pull16();
        if (!cpu.e) cpu.pbr = x.pull8();
        else cpu.pbr = 0;
        break;
    }
    case SnesMnemonic::Wai:
        cpu.waiting = 1;
        break;
    case SnesMnemonic::Stp:
        cpu.stopped = 1;
        break;
    case SnesMnemonic::Wdm:
    case SnesMnemonic::Nop:
        break;

    // --- block moves ---------------------------------------------------------
    case SnesMnemonic::Mvn:
    case SnesMnemonic::Mvp: {
        // Encoded operands: byte 0 = destination bank, byte 1 = source bank.
        const u8 dstBank = static_cast<u8>(insn.operand & 0xFF);
        const u8 srcBank = static_cast<u8>((insn.operand >> 8) & 0xFF);
        const u16 mask = xi ? 0xFFFF : 0xFF;
        const u16 xv = x.readX(xi);
        const u16 yv = x.readY(xi);
        const u8 value = x.read8(srcBank, xv);
        x.write8(dstBank, yv, value);
        cpu.dbr = dstBank;
        if (insn.mnemonic == SnesMnemonic::Mvn) {
            x.writeX(static_cast<u16>((xv + 1) & mask), xi);
            x.writeY(static_cast<u16>((yv + 1) & mask), xi);
        } else {
            x.writeX(static_cast<u16>((xv - 1) & mask), xi);
            x.writeY(static_cast<u16>((yv - 1) & mask), xi);
        }
        cpu.a = static_cast<u16>(cpu.a - 1);
        if (cpu.a != 0xFFFF) cpu.pc = static_cast<u16>(cpu.pc - insn.length);
        break;
    }
    default:
        out.ok = false;
        out.error = std::string("unimplemented mnemonic ") + snesMnemonicName(insn.mnemonic);
        return out;
    }

    // Relative branches cost one extra cycle when taken, plus one more when
    // the target crosses a page (WDC 65C816 timing). The JIT helper receives
    // insn.cycles == 0 (the block prologue charged the base cycles), so only
    // this extra count is added there; the interpreter adds base + extra.
    u8 extraCycles = 0;
    switch (insn.mnemonic) {
    case SnesMnemonic::Bpl: case SnesMnemonic::Bmi: case SnesMnemonic::Bvc:
    case SnesMnemonic::Bvs: case SnesMnemonic::Bcc: case SnesMnemonic::Bcs:
    case SnesMnemonic::Bne: case SnesMnemonic::Beq:
        if (branchTaken) {
            extraCycles = 1;
            if (((nextPc ^ cpu.pc) & 0xFF00u) != 0) ++extraCycles;
        }
        break;
    case SnesMnemonic::Bra:
        if (branchTaken && ((nextPc ^ cpu.pc) & 0xFF00u) != 0) extraCycles = 1;
        break;
    default:
        break;
    }
    const u8 cycles = static_cast<u8>(insn.cycles + extraCycles);
    cpu.cycles += cycles;
    cpu.totalCycles += cycles;
    out.instructions = 1;
    return out;
}

SnesStepResult snesCpuRun(SnesCpuState& cpu, u32 maxInstructions) {
    SnesStepResult total;
    for (u32 i = 0; i < maxInstructions; ++i) {
        if (cpu.waiting || cpu.stopped) break;
        SnesStepResult r = snesCpuStep(cpu);
        if (!r.ok) return r;
        total.instructions += r.instructions;
    }
    return total;
}

} // namespace RetroRecomp::snes
