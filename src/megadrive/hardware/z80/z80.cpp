// Zilog Z80 interpreter used for the Mega Drive sound subsystem.
//
// The core implements the documented Z80 instruction set (base, CB, ED and
// common DD/FD forms). Timing is approximate but sufficient for sound-driver
// synchronization. Undocumented opcodes are treated as NOP; coverage is
// documented in docs/Z80.md.
#include "megadrive/hardware/z80/z80.h"
#include "megadrive/hardware/memory/bus.h"
#include "common/log.h"
#include <cstring>
#include <utility>
#include <deque>

namespace RetroRecomp {
namespace {
constexpr u8 FC = 0x01, FN = 0x02, FP = 0x04, FX = 0x08, FH = 0x10;
constexpr u8 FY = 0x20, FZ = 0x40, FS = 0x80;

u8 parity(u8 v) {
    v ^= static_cast<u8>(v >> 4);
    v ^= static_cast<u8>(v >> 2);
    v ^= static_cast<u8>(v >> 1);
    return (v & 1) ? 0 : FP;
}
} // namespace

void Z80::init(Bus* bus) {
    bus_ = bus;
    reset();
}

void Z80::reset() {
    a_ = f_ = b_ = c_ = d_ = e_ = h_ = l_ = 0;
    a2_ = f2_ = b2_ = c2_ = d2_ = e2_ = h2_ = l2_ = 0;
    ix_ = iy_ = 0;
    sp_ = 0xDFF0;
    pc_ = 0;
    i_ = r_ = 0;
    iff1_ = iff2_ = false;
    im_ = 1;
    halted_ = false;
    irq_ = false;
    nmiPending_ = false;
    cycles_ = 0;
    instructions_ = 0;
    error_ = nullptr;
    prefix_ = 0;
    recentPc_.clear();
    reportedInvalidPc_ = false;
}

u8 Z80::getR(int idx) {
    switch (idx) {
    case 0: return b_;
    case 1: return c_;
    case 2: return d_;
    case 3: return e_;
    case 4: return prefix_ == 0xDD ? static_cast<u8>(ix_ >> 8) : prefix_ == 0xFD ? static_cast<u8>(iy_ >> 8) :
                                                                                   h_;
    case 5: return prefix_ == 0xDD ? static_cast<u8>(ix_) : prefix_ == 0xFD ? static_cast<u8>(iy_) :
                                                                              l_;
    case 6: {
        if (prefix_ == 0xDD) return read8(static_cast<u16>(ix_ + static_cast<s8>(ixDisp_)));
        if (prefix_ == 0xFD) return read8(static_cast<u16>(iy_ + static_cast<s8>(ixDisp_)));
        return read8(static_cast<u16>((h_ << 8) | l_));
    }
    default: return a_;
    }
}

void Z80::setR(int idx, u8 v) {
    switch (idx) {
    case 0: b_ = v; break;
    case 1: c_ = v; break;
    case 2: d_ = v; break;
    case 3: e_ = v; break;
    case 4:
        if (prefix_ == 0xDD)
            ix_ = static_cast<u16>((ix_ & 0x00FF) | (v << 8));
        else if (prefix_ == 0xFD)
            iy_ = static_cast<u16>((iy_ & 0x00FF) | (v << 8));
        else
            h_ = v;
        break;
    case 5:
        if (prefix_ == 0xDD)
            ix_ = static_cast<u16>((ix_ & 0xFF00) | v);
        else if (prefix_ == 0xFD)
            iy_ = static_cast<u16>((iy_ & 0xFF00) | v);
        else
            l_ = v;
        break;
    case 6:
        if (prefix_ == 0xDD)
            write8(static_cast<u16>(ix_ + static_cast<s8>(ixDisp_)), v);
        else if (prefix_ == 0xFD)
            write8(static_cast<u16>(iy_ + static_cast<s8>(ixDisp_)), v);
        else
            write8(static_cast<u16>((h_ << 8) | l_), v);
        break;
    default: a_ = v; break;
    }
}

u8 Z80::fetch8() {
    r_ = static_cast<u8>((r_ & 0x80) | ((r_ + 1) & 0x7F));
    return read8(pc_++);
}

u16 Z80::fetch16() {
    u16 lo = fetch8();
    u16 hi = fetch8();
    return static_cast<u16>(lo | (hi << 8));
}

u8 Z80::fetchDisp() {
    ixDisp_ = fetch8();
    return ixDisp_;
}

void Z80::push16(u16 v) {
    sp_ = static_cast<u16>(sp_ - 1);
    write8(sp_, static_cast<u8>(v >> 8));
    sp_ = static_cast<u16>(sp_ - 1);
    write8(sp_, static_cast<u8>(v));
}

u16 Z80::pop16() {
    u16 lo = read8(sp_);
    sp_ = static_cast<u16>(sp_ + 1);
    u16 hi = read8(sp_);
    sp_ = static_cast<u16>(sp_ + 1);
    return static_cast<u16>(lo | (hi << 8));
}

u8 Z80::read8(u16 addr) { return bus_ ? bus_->z80Read(addr) : 0xFF; }
void Z80::write8(u16 addr, u8 v) {
    if (bus_) bus_->z80Write(addr, v);
}

void Z80::setFlagsSZP(u8 v) {
    f_ = static_cast<u8>((f_ & (FC | FH)) | (v & (FS | FY | FX)) | (v == 0 ? FZ : 0) | parity(v));
}

bool Z80::cond(int cc) const {
    switch (cc & 7) {
    case 0: return !flag(FZ);
    case 1: return flag(FZ);
    case 2: return !flag(FC);
    case 3: return flag(FC);
    case 4: return !flag(FP);
    case 5: return flag(FP);
    case 6: return !flag(FS);
    default: return flag(FS);
    }
}

void Z80::add8(u8 value, bool carry) {
    u8 c = (carry && flag(FC)) ? 1 : 0;
    unsigned sum = a_ + value + c;
    u8 r = static_cast<u8>(sum);
    u8 h = static_cast<u8>(((a_ ^ value ^ r) & FH));
    u8 v = static_cast<u8>((((a_ ^ r) & (value ^ r) & 0x80) ? FP : 0));
    f_ = static_cast<u8>((r & (FS | FY | FX)) | (r == 0 ? FZ : 0) | h | v |
                         (sum > 0xFF ? FC : 0));
    a_ = r;
    opCycles_ = 4;
}

void Z80::sub8(u8 value, bool carry) {
    u8 c = (carry && flag(FC)) ? 1 : 0;
    int diff = static_cast<int>(a_) - value - c;
    u8 r = static_cast<u8>(diff);
    u8 h = static_cast<u8>(((a_ ^ value ^ r) & FH));
    u8 v = static_cast<u8>((((a_ ^ value) & (a_ ^ r) & 0x80) ? FP : 0));
    f_ = static_cast<u8>((r & (FS | FY | FX)) | (r == 0 ? FZ : 0) | h | v | FN |
                         (diff < 0 ? FC : 0));
    a_ = r;
    opCycles_ = 4;
}

void Z80::logic(u8 op, u8 value) {
    switch (op) {
    case 4: a_ &= value; break;
    case 5: a_ ^= value; break;
    case 6: a_ |= value; break;
    default: {
        int diff = static_cast<int>(a_) - value;
        u8 r = static_cast<u8>(diff);
        f_ = static_cast<u8>((r & (FS | FY | FX)) | (r == 0 ? FZ : 0) |
                             ((((a_ ^ value) & (a_ ^ r)) & 0x80) ? FP : 0) | FN |
                             (diff < 0 ? FC : 0) | (((a_ ^ value ^ r) & 0x10) ? FH : 0));
        opCycles_ = 4;
        return;
    }
    }
    f_ = static_cast<u8>((a_ & (FS | FY | FX)) | (a_ == 0 ? FZ : 0) | parity(a_) |
                         (op == 4 ? FH : 0));
    opCycles_ = 4;
}

void Z80::alu(u8 op, u8 value) {
    switch (op & 7) {
    case 0: add8(value, false); break;
    case 1: add8(value, true); break;
    case 2: sub8(value, false); break;
    case 3: sub8(value, true); break;
    default: logic(op & 7, value); break;
    }
}

void Z80::inc8(u8& reg) {
    u8 r = static_cast<u8>(reg + 1);
    f_ = static_cast<u8>((f_ & FC) | (r & (FS | FY | FX)) | (r == 0 ? FZ : 0) |
                         ((r & 0x0F) == 0 ? FH : 0));
    reg = r;
    opCycles_ = 4;
}
void Z80::dec8(u8& reg) {
    u8 r = static_cast<u8>(reg - 1);
    f_ = static_cast<u8>((f_ & FC) | (r & (FS | FY | FX)) | (r == 0 ? FZ : 0) | FN |
                         ((r & 0x0F) == 0x0F ? FH : 0));
    reg = r;
    opCycles_ = 4;
}
void Z80::inc16(u16& reg) {
    ++reg;
    opCycles_ = 6;
}
void Z80::dec16(u16& reg) {
    --reg;
    opCycles_ = 6;
}

void Z80::doRet() {
    pc_ = pop16();
    opCycles_ = 10;
}
void Z80::doCall(u16 addr) {
    push16(pc_);
    pc_ = addr;
    opCycles_ = 17;
}

int Z80::run(int cyclesBudget) {
    if (!bus_) return cyclesBudget;
    u64 start = cycles_;
    u64 target = cycles_ + static_cast<u64>(cyclesBudget);
    while (cycles_ < target) {
        if (nmiPending_) {
            nmiPending_ = false;
            halted_ = false;
            iff1_ = false;
            push16(pc_);
            pc_ = 0x66;
            cycles_ += 11;
            continue;
        }
        if (irq_ && iff1_) {
            halted_ = false;
            iff1_ = iff2_ = false;
            push16(pc_);
            if (im_ == 2)
                pc_ = static_cast<u16>((i_ << 8) | 0xFF);
            else
                pc_ = 0x38;
            cycles_ += 13;
            irq_ = false;
            continue;
        }
        if (halted_) {
            cycles_ += 4;
            continue;
        }
        if (pc_ >= 0x2000 && pc_ < 0x8000) {
            if (!reportedInvalidPc_) {
                reportedInvalidPc_ = true;
                std::string trail;
                for (u16 p : recentPc_) {
                    char b[8];
                    std::snprintf(b, sizeof b, "%04X ", p);
                    trail += b;
                }
                logWarn("Z80 jumped to unmapped address $%04X; recent PCs: %s", pc_, trail.c_str());
            }
            cycles_ += 4;
            continue;
        }
        recentPc_.push_back(pc_);
        if (recentPc_.size() > 512) recentPc_.pop_front();
        resetPrefix();
        executeOne();
        cycles_ += static_cast<u64>(opCycles_);
        ++instructions_;
    }
    return static_cast<int>(cycles_ - start);
}

void Z80::requestInterrupt(bool state) { irq_ = state; }
void Z80::nmi() { nmiPending_ = true; }

void Z80::executeOne() {
    u8 op = fetch8();
    opCycles_ = 4;
    switch (op) {
    case 0x00: break;
    case 0x01: {
        u16 v = fetch16();
        b_ = static_cast<u8>(v >> 8);
        c_ = static_cast<u8>(v);
        opCycles_ = 10;
        break;
    }
    case 0x11: {
        u16 v = fetch16();
        d_ = static_cast<u8>(v >> 8);
        e_ = static_cast<u8>(v);
        opCycles_ = 10;
        break;
    }
    case 0x21: {
        u16 v = fetch16();
        h_ = static_cast<u8>(v >> 8);
        l_ = static_cast<u8>(v);
        opCycles_ = 10;
        break;
    }
    case 0x31:
        sp_ = fetch16();
        opCycles_ = 10;
        break;
    case 0x02: write8(static_cast<u16>((b_ << 8) | c_), a_); break;
    case 0x12: write8(static_cast<u16>((d_ << 8) | e_), a_); break;
    case 0x0A: a_ = read8(static_cast<u16>((b_ << 8) | c_)); break;
    case 0x1A: a_ = read8(static_cast<u16>((d_ << 8) | e_)); break;
    case 0x22: {
        u16 a = fetch16();
        write8(a, l_);
        write8(static_cast<u16>(a + 1), h_);
        opCycles_ = 16;
        break;
    }
    case 0x2A: {
        u16 a = fetch16();
        l_ = read8(a);
        h_ = read8(static_cast<u16>(a + 1));
        opCycles_ = 16;
        break;
    }
    case 0x32: {
        u16 a = fetch16();
        write8(a, a_);
        opCycles_ = 13;
        break;
    }
    case 0x3A: {
        u16 a = fetch16();
        a_ = read8(a);
        opCycles_ = 13;
        break;
    }
    case 0x03:
        ++c_;
        if (!c_) ++b_;
        opCycles_ = 6;
        break;
    case 0x13:
        ++e_;
        if (!e_) ++d_;
        opCycles_ = 6;
        break;
    case 0x23:
        ++l_;
        if (!l_) ++h_;
        opCycles_ = 6;
        break;
    case 0x33:
        ++sp_;
        opCycles_ = 6;
        break;
    case 0x0B:
        if (!c_) --b_;
        --c_;
        opCycles_ = 6;
        break;
    case 0x1B:
        if (!e_) --d_;
        --e_;
        opCycles_ = 6;
        break;
    case 0x2B:
        if (!l_) --h_;
        --l_;
        opCycles_ = 6;
        break;
    case 0x3B:
        --sp_;
        opCycles_ = 6;
        break;
    case 0x07: {
        u8 c = static_cast<u8>(a_ >> 7);
        a_ = static_cast<u8>((a_ << 1) | c);
        f_ = static_cast<u8>((f_ & (FS | FZ | FP)) | (a_ & (FY | FX)) | (c ? FC : 0));
        break;
    }
    case 0x0F: {
        u8 c = a_ & 1;
        a_ = static_cast<u8>((a_ >> 1) | (c << 7));
        f_ = static_cast<u8>((f_ & (FS | FZ | FP)) | (a_ & (FY | FX)) | (c ? FC : 0));
        break;
    }
    case 0x17: {
        u8 c = static_cast<u8>(a_ >> 7);
        a_ = static_cast<u8>((a_ << 1) | (flag(FC) ? 1 : 0));
        f_ = static_cast<u8>((f_ & (FS | FZ | FP)) | (a_ & (FY | FX)) | (c ? FC : 0));
        break;
    }
    case 0x1F: {
        u8 c = a_ & 1;
        a_ = static_cast<u8>((a_ >> 1) | (flag(FC) ? 0x80 : 0));
        f_ = static_cast<u8>((f_ & (FS | FZ | FP)) | (a_ & (FY | FX)) | (c ? FC : 0));
        break;
    }
    case 0x08: {
        std::swap(a_, a2_);
        std::swap(f_, f2_);
        opCycles_ = 4;
        break;
    }
    case 0x10: {
        u8 d = fetch8();
        --b_;
        if (b_) {
            pc_ = static_cast<u16>(pc_ + static_cast<s8>(d));
            opCycles_ = 13;
        } else
            opCycles_ = 8;
        break;
    }
    case 0x18: {
        u8 d = fetch8();
        pc_ = static_cast<u16>(pc_ + static_cast<s8>(d));
        opCycles_ = 12;
        break;
    }
    case 0x20:
    case 0x28:
    case 0x30:
    case 0x38: {
        u8 d = fetch8();
        if (cond(static_cast<int>((op >> 3) & 3))) {
            pc_ = static_cast<u16>(pc_ + static_cast<s8>(d));
            opCycles_ = 12;
        } else
            opCycles_ = 7;
        break;
    }
    case 0x27: {
        int t = a_;
        int corr = 0;
        bool carry = flag(FC);
        if (flag(FH) || (a_ & 0x0F) > 9) corr |= 0x06;
        if (carry || a_ > 0x99) {
            corr |= 0x60;
            carry = true;
        }
        if (flag(FN))
            t -= corr;
        else
            t += corr;
        a_ = static_cast<u8>(t);
        f_ = static_cast<u8>((f_ & (FN | FH)) | (a_ & (FS | FY | FX)) | (a_ == 0 ? FZ : 0) |
                             (carry ? FC : 0) | parity(a_));
        break;
    }
    case 0x2F:
        a_ = static_cast<u8>(~a_);
        f_ = static_cast<u8>((f_ & (FS | FZ | FP | FC)) | FH | FN | (a_ & (FY | FX)));
        break;
    case 0x37: f_ = static_cast<u8>((f_ & (FS | FZ | FP)) | FC | (a_ & (FY | FX))); break;
    case 0x3F: f_ = static_cast<u8>((f_ & (FS | FZ | FP)) | (flag(FC) ? 0 : FC) | (a_ & (FY | FX))); break;
    case 0x09:
    case 0x19:
    case 0x29:
    case 0x39: {
        u32 hl = (static_cast<u32>(h_) << 8) | l_;
        u32 rr = op == 0x09 ? ((b_ << 8) | c_) : op == 0x19 ? ((d_ << 8) | e_) :
            op == 0x29                                      ? hl :
                                                              sp_;
        u32 sum = hl + rr;
        f_ = static_cast<u8>((f_ & (FS | FZ | FP)) | ((sum > 0xFFFF) ? FC : 0) |
                             (((hl ^ rr ^ sum) & 0x1000) ? FH : 0));
        h_ = static_cast<u8>(sum >> 8);
        l_ = static_cast<u8>(sum);
        opCycles_ = 11;
        break;
    }
    case 0x04:
    case 0x0C:
    case 0x14:
    case 0x1C:
    case 0x24:
    case 0x2C:
    case 0x34:
    case 0x3C: {
        int idx = (op >> 3) & 7;
        u8 v = getR(idx);
        inc8(v);
        setR(idx, v);
        break;
    }
    case 0x05:
    case 0x0D:
    case 0x15:
    case 0x1D:
    case 0x25:
    case 0x2D:
    case 0x35:
    case 0x3D: {
        int idx = (op >> 3) & 7;
        u8 v = getR(idx);
        dec8(v);
        setR(idx, v);
        break;
    }
    case 0x06:
    case 0x0E:
    case 0x16:
    case 0x1E:
    case 0x26:
    case 0x2E:
    case 0x3E: {
        int idx = (op >> 3) & 7;
        setR(idx, fetch8());
        opCycles_ = idx == 6 ? 10 : 7;
        break;
    }
    case 0x36: {
        u8 n = fetch8();
        write8(static_cast<u16>((h_ << 8) | l_), n);
        opCycles_ = 10;
        break;
    }
    default:
        break;
    }

    if (op >= 0x40 && op <= 0x7F) {
        int dst = (op >> 3) & 7, src = op & 7;
        if (op == 0x76) {
            halted_ = true;
            opCycles_ = 4;
            return;
        }
        u8 v = getR(src);
        setR(dst, v);
        opCycles_ = (dst == 6 || src == 6) ? 7 : 4;
        return;
    }
    if (op >= 0x80 && op <= 0xBF) {
        int src = op & 7;
        alu(static_cast<u8>((op >> 3) & 7), getR(src));
        if (src == 6) opCycles_ = 7;
        return;
    }
    if (op >= 0xC0 && op <= 0xFF) {
        int cc = (op >> 3) & 7;
        switch (op) {
        case 0xC0:
        case 0xC8:
        case 0xD0:
        case 0xD8:
        case 0xE0:
        case 0xE8:
        case 0xF0:
        case 0xF8:
            if (cond(cc))
                doRet();
            else
                opCycles_ = 5;
            return;
        case 0xC1: {
            u16 v = pop16();
            b_ = static_cast<u8>(v >> 8);
            c_ = static_cast<u8>(v);
            opCycles_ = 10;
            return;
        }
        case 0xD1: {
            u16 v = pop16();
            d_ = static_cast<u8>(v >> 8);
            e_ = static_cast<u8>(v);
            opCycles_ = 10;
            return;
        }
        case 0xE1: {
            u16 v = pop16();
            h_ = static_cast<u8>(v >> 8);
            l_ = static_cast<u8>(v);
            opCycles_ = 10;
            return;
        }
        case 0xF1: {
            u16 v = pop16();
            a_ = static_cast<u8>(v >> 8);
            f_ = static_cast<u8>(v);
            opCycles_ = 10;
            return;
        }
        case 0xC5:
            push16(static_cast<u16>((b_ << 8) | c_));
            opCycles_ = 11;
            return;
        case 0xD5:
            push16(static_cast<u16>((d_ << 8) | e_));
            opCycles_ = 11;
            return;
        case 0xE5:
            push16(static_cast<u16>((h_ << 8) | l_));
            opCycles_ = 11;
            return;
        case 0xF5:
            push16(static_cast<u16>((a_ << 8) | f_));
            opCycles_ = 11;
            return;
        case 0xC3:
            pc_ = fetch16();
            opCycles_ = 10;
            return;
        case 0xC2:
        case 0xCA:
        case 0xD2:
        case 0xDA:
        case 0xE2:
        case 0xEA:
        case 0xF2:
        case 0xFA: {
            u16 addr = fetch16();
            if (cond(cc)) {
                pc_ = addr;
                opCycles_ = 10;
            } else
                opCycles_ = 7;
            return;
        }
        case 0xCD: {
            u16 addr = fetch16();
            doCall(addr);
            return;
        }
        case 0xC4:
        case 0xCC:
        case 0xD4:
        case 0xDC:
        case 0xE4:
        case 0xEC:
        case 0xF4:
        case 0xFC: {
            u16 addr = fetch16();
            if (cond(cc))
                doCall(addr);
            else
                opCycles_ = 10;
            return;
        }
        case 0xC6:
        case 0xCE:
        case 0xD6:
        case 0xDE:
        case 0xE6:
        case 0xEE:
        case 0xF6:
        case 0xFE:
            alu(static_cast<u8>((op >> 3) & 7), fetch8());
            opCycles_ = 7;
            return;
        case 0xC7:
        case 0xCF:
        case 0xD7:
        case 0xDF:
        case 0xE7:
        case 0xEF:
        case 0xF7:
        case 0xFF:
            doCall(static_cast<u16>(op & 0x38));
            opCycles_ = 11;
            return;
        case 0xC9: doRet(); return;
        case 0xCB: executeCB(); return;
        case 0xD3: {
            u8 n = fetch8();
            bus_->z80Out(static_cast<u16>((a_ << 8) | n), a_);
            opCycles_ = 11;
            return;
        }
        case 0xDB: {
            u8 n = fetch8();
            a_ = bus_->z80In(static_cast<u16>((a_ << 8) | n));
            opCycles_ = 11;
            return;
        }
        case 0xD9: {
            std::swap(b_, b2_);
            std::swap(c_, c2_);
            std::swap(d_, d2_);
            std::swap(e_, e2_);
            std::swap(h_, h2_);
            std::swap(l_, l2_);
            opCycles_ = 4;
            return;
        }
        case 0xE3: {
            u16 v = pop16();
            push16(static_cast<u16>((h_ << 8) | l_));
            h_ = static_cast<u8>(v >> 8);
            l_ = static_cast<u8>(v);
            opCycles_ = 19;
            return;
        }
        case 0xE9:
            pc_ = static_cast<u16>((h_ << 8) | l_);
            opCycles_ = 4;
            return;
        case 0xEB: {
            std::swap(d_, h_);
            std::swap(e_, l_);
            opCycles_ = 4;
            return;
        }
        case 0xF3:
            iff1_ = iff2_ = false;
            opCycles_ = 4;
            return;
        case 0xFB:
            iff1_ = iff2_ = true;
            opCycles_ = 4;
            return;
        case 0xF9:
            sp_ = static_cast<u16>((h_ << 8) | l_);
            opCycles_ = 6;
            return;
        case 0xDD: executeDD(false); return;
        case 0xFD: executeDD(true); return;
        case 0xED: executeED(); return;
        default: return;
        }
    }
}

int Z80::executeCB() {
    u8 op = fetch8();
    int idx = op & 7;
    int bit = (op >> 3) & 7;
    u8 value = getR(idx);
    int group = op >> 6;
    if (group == 0) {
        u8 c = 0;
        switch ((op >> 3) & 7) {
        case 0:
            c = static_cast<u8>(value >> 7);
            value = static_cast<u8>((value << 1) | c);
            break;
        case 1:
            c = value & 1;
            value = static_cast<u8>((value >> 1) | (c << 7));
            break;
        case 2: {
            u8 old = static_cast<u8>(value >> 7);
            value = static_cast<u8>((value << 1) | (flag(FC) ? 1 : 0));
            c = old;
            break;
        }
        case 3: {
            u8 old = value & 1;
            value = static_cast<u8>((value >> 1) | (flag(FC) ? 0x80 : 0));
            c = old;
            break;
        }
        case 4:
            c = static_cast<u8>(value >> 7);
            value = static_cast<u8>(value << 1);
            break;
        case 5:
            c = value & 1;
            value = static_cast<u8>((value >> 1) | (value & 0x80));
            break;
        case 6:
            c = static_cast<u8>(value >> 7);
            value = static_cast<u8>((value << 1) | 1);
            break;
        default:
            c = value & 1;
            value = static_cast<u8>(value >> 1);
            break;
        }
        setFlagsSZP(value);
        f_ = static_cast<u8>((f_ & ~(FC | FH | FN)) | (c ? FC : 0));
        setR(idx, value);
        opCycles_ = idx == 6 ? 15 : 8;
    } else if (group == 1) {
        bool set = (value & (1u << bit)) != 0;
        f_ = static_cast<u8>((f_ & FC) | FH | (!set ? FZ : 0) |
                             ((bit == 7 && set) ? FS : 0) |
                             (value & (FY | FX)));
        opCycles_ = idx == 6 ? 12 : 8;
    } else if (group == 2) {
        value = static_cast<u8>(value & ~(1u << bit));
        setR(idx, value);
        opCycles_ = idx == 6 ? 15 : 8;
    } else {
        value = static_cast<u8>(value | (1u << bit));
        setR(idx, value);
        opCycles_ = idx == 6 ? 15 : 8;
    }
    return opCycles_;
}

int Z80::executeED() {
    u8 op = fetch8();
    opCycles_ = 8;
    switch (op) {
    case 0x40: b_ = bus_->z80In(static_cast<u16>((b_ << 8) | c_)); break;
    case 0x48: c_ = bus_->z80In(static_cast<u16>((b_ << 8) | c_)); break;
    case 0x50: d_ = bus_->z80In(static_cast<u16>((b_ << 8) | c_)); break;
    case 0x58: e_ = bus_->z80In(static_cast<u16>((b_ << 8) | c_)); break;
    case 0x60: h_ = bus_->z80In(static_cast<u16>((b_ << 8) | c_)); break;
    case 0x68: l_ = bus_->z80In(static_cast<u16>((b_ << 8) | c_)); break;
    case 0x78: a_ = bus_->z80In(static_cast<u16>((b_ << 8) | c_)); break;
    case 0x41: bus_->z80Out(static_cast<u16>((b_ << 8) | c_), b_); break;
    case 0x49: bus_->z80Out(static_cast<u16>((b_ << 8) | c_), c_); break;
    case 0x51: bus_->z80Out(static_cast<u16>((b_ << 8) | c_), d_); break;
    case 0x59: bus_->z80Out(static_cast<u16>((b_ << 8) | c_), e_); break;
    case 0x61: bus_->z80Out(static_cast<u16>((b_ << 8) | c_), h_); break;
    case 0x69: bus_->z80Out(static_cast<u16>((b_ << 8) | c_), l_); break;
    case 0x79: bus_->z80Out(static_cast<u16>((b_ << 8) | c_), a_); break;
    case 0x42:
    case 0x52:
    case 0x62:
    case 0x72: {
        u32 hl = (static_cast<u32>(h_) << 8) | l_;
        u32 rr = op == 0x42 ? ((b_ << 8) | c_) : op == 0x52 ? ((d_ << 8) | e_) :
            op == 0x62                                      ? hl :
                                                              sp_;
        u32 sub = rr + (flag(FC) ? 1 : 0);
        u32 res = hl - sub;
        f_ = static_cast<u8>(((res & 0x8000) ? FS : 0) | ((res & 0xFFFF) == 0 ? FZ : 0) |
                             (((hl ^ rr) & (hl ^ res) & 0x8000) ? FP : 0) | FN |
                             (res > 0xFFFF ? FC : 0) | (((hl ^ rr ^ res) & 0x1000) ? FH : 0) |
                             (static_cast<u8>(res >> 8) & (FY | FX)));
        h_ = static_cast<u8>(res >> 8);
        l_ = static_cast<u8>(res);
        opCycles_ = 15;
        break;
    }
    case 0x4A:
    case 0x5A:
    case 0x6A:
    case 0x7A: {
        u32 hl = (static_cast<u32>(h_) << 8) | l_;
        u32 rr = op == 0x4A ? ((b_ << 8) | c_) : op == 0x5A ? ((d_ << 8) | e_) :
            op == 0x6A                                      ? hl :
                                                              sp_;
        u32 sum = hl + rr + (flag(FC) ? 1 : 0);
        f_ = static_cast<u8>(((sum & 0x8000) ? FS : 0) | ((sum & 0xFFFF) == 0 ? FZ : 0) |
                             (((hl ^ rr) & (hl ^ sum) & 0x8000) ? FP : 0) |
                             (sum > 0xFFFF ? FC : 0) | (((hl ^ rr ^ sum) & 0x1000) ? FH : 0) |
                             (static_cast<u8>(sum >> 8) & (FY | FX)));
        h_ = static_cast<u8>(sum >> 8);
        l_ = static_cast<u8>(sum);
        opCycles_ = 15;
        break;
    }
    case 0x43:
    case 0x53:
    case 0x63:
    case 0x73: {
        u16 addr = fetch16();
        u16 val = op == 0x43 ? static_cast<u16>((b_ << 8) | c_) :
            op == 0x53       ? static_cast<u16>((d_ << 8) | e_) :
            op == 0x63       ? static_cast<u16>((h_ << 8) | l_) :
                               sp_;
        write8(addr, static_cast<u8>(val));
        write8(static_cast<u16>(addr + 1), static_cast<u8>(val >> 8));
        opCycles_ = 20;
        break;
    }
    case 0x4B:
    case 0x5B:
    case 0x6B:
    case 0x7B: {
        u16 addr = fetch16();
        u16 val = static_cast<u16>(read8(addr) | (read8(static_cast<u16>(addr + 1)) << 8));
        if (op == 0x4B) {
            b_ = static_cast<u8>(val >> 8);
            c_ = static_cast<u8>(val);
        } else if (op == 0x5B) {
            d_ = static_cast<u8>(val >> 8);
            e_ = static_cast<u8>(val);
        } else if (op == 0x6B) {
            h_ = static_cast<u8>(val >> 8);
            l_ = static_cast<u8>(val);
        } else
            sp_ = val;
        opCycles_ = 20;
        break;
    }
    case 0x44:
    case 0x4C:
    case 0x54:
    case 0x5C:
    case 0x64:
    case 0x6C:
    case 0x74:
    case 0x7C: {
        u8 old = a_;
        a_ = 0;
        sub8(old, false);
        break;
    }
    case 0x45:
    case 0x4D:
    case 0x55:
    case 0x5D:
    case 0x65:
    case 0x6D:
    case 0x75:
    case 0x7D:
        iff1_ = iff2_;
        doRet();
        opCycles_ = 14;
        break;
    case 0x46: im_ = 0; break;
    case 0x4E: im_ = 1; break;
    case 0x56:
    case 0x76: im_ = 1; break;
    case 0x5E:
    case 0x7E: im_ = 2; break;
    case 0x47:
        i_ = a_;
        opCycles_ = 9;
        break;
    case 0x4F:
        r_ = a_;
        opCycles_ = 9;
        break;
    case 0x57:
        a_ = i_;
        f_ = static_cast<u8>((f_ & FC) | (a_ & (FS | FY | FX)) | (a_ == 0 ? FZ : 0) | (iff2_ ? FP : 0));
        opCycles_ = 9;
        break;
    case 0x5F:
        a_ = r_;
        f_ = static_cast<u8>((f_ & FC) | (a_ & (FS | FY | FX)) | (a_ == 0 ? FZ : 0) | (iff2_ ? FP : 0));
        opCycles_ = 9;
        break;
    case 0x67: { // RRD
        u16 hl = static_cast<u16>((h_ << 8) | l_);
        u8 m = read8(hl);
        u8 newm = static_cast<u8>((a_ << 4) | (m >> 4));
        a_ = static_cast<u8>((a_ & 0xF0) | (m & 0x0F));
        write8(hl, newm);
        f_ = static_cast<u8>((f_ & FC) | (a_ & (FS | FY | FX)) | (a_ == 0 ? FZ : 0) | parity(a_));
        opCycles_ = 18;
        break;
    }
    case 0x6F: { // RLD
        u16 hl = static_cast<u16>((h_ << 8) | l_);
        u8 m = read8(hl);
        u8 newm = static_cast<u8>((m << 4) | (a_ & 0x0F));
        a_ = static_cast<u8>((a_ & 0xF0) | (m >> 4));
        write8(hl, newm);
        f_ = static_cast<u8>((f_ & FC) | (a_ & (FS | FY | FX)) | (a_ == 0 ? FZ : 0) | parity(a_));
        opCycles_ = 18;
        break;
    }
    case 0xA0:
    case 0xA8:
    case 0xB0:
    case 0xB8:
    case 0xA1:
    case 0xA9:
    case 0xB1:
    case 0xB9:
        blockOp(op);
        break;
    default:
        break;
    }
    return opCycles_;
}

void Z80::blockOp(u8 op) {
    u16 hl = static_cast<u16>((h_ << 8) | l_);
    u16 de = static_cast<u16>((d_ << 8) | e_);
    u16 bc = static_cast<u16>((b_ << 8) | c_);
    bool decrement = (op & 0x08) != 0;
    bool repeat = (op & 0x10) != 0;
    if (op == 0xA0 || op == 0xA8 || op == 0xB0 || op == 0xB8) { // LDI/LDD/LDIR/LDDR
        u8 v = read8(hl);
        write8(de, v);
        u16 delta = decrement ? 0xFFFF : 1;
        hl = static_cast<u16>(hl + delta);
        de = static_cast<u16>(de + delta);
        --bc;
        b_ = static_cast<u8>(bc >> 8);
        c_ = static_cast<u8>(bc);
        h_ = static_cast<u8>(hl >> 8);
        l_ = static_cast<u8>(hl);
        d_ = static_cast<u8>(de >> 8);
        e_ = static_cast<u8>(de);
        f_ = static_cast<u8>((f_ & (FS | FZ | FC)) | (bc ? FP : 0) | (v & (FY | FX)));
        opCycles_ = 16;
        if (repeat && bc) {
            pc_ = static_cast<u16>(pc_ - 2);
            opCycles_ = 21;
        }
    } else if (op == 0xA1 || op == 0xA9 || op == 0xB1 || op == 0xB9) {
        // CPI/CPD/CPIR/CPDR
        u8 v = read8(hl);
        int diff = static_cast<int>(a_) - v;
        u8 r = static_cast<u8>(diff);
        u16 delta = decrement ? 0xFFFF : 1;
        hl = static_cast<u16>(hl + delta);
        --bc;
        b_ = static_cast<u8>(bc >> 8);
        c_ = static_cast<u8>(bc);
        h_ = static_cast<u8>(hl >> 8);
        l_ = static_cast<u8>(hl);
        f_ = static_cast<u8>((f_ & FC) | (r & FS) | (r == 0 ? FZ : 0) | FN |
                             (((a_ ^ v ^ r) & 0x10) ? FH : 0) | (bc ? FP : 0) |
                             (r & (FY | FX)));
        opCycles_ = 16;
        if (repeat && bc && r != 0) {
            pc_ = static_cast<u16>(pc_ - 2);
            opCycles_ = 21;
        }
    } else {
        opCycles_ = 16; // unsupported block I/O opcode: no side effects
    }
}

int Z80::executeDD(bool iy) {
    u8 op = fetch8();
    u16& index = iy ? iy_ : ix_;
    prefix_ = iy ? 0xFD : 0xDD;
    opCycles_ = 8;
    auto needsMem = [&](u8 o) -> bool {
        if (o >= 0x40 && o <= 0x7F) return ((o >> 3) & 7) == 6 || (o & 7) == 6;
        if (o >= 0x80 && o <= 0xBF) return (o & 7) == 6;
        return o == 0x34 || o == 0x35 || o == 0x36;
    };
    if (needsMem(op)) fetchDisp();

    if (op == 0x21) {
        index = fetch16();
        opCycles_ = 14;
    } else if (op == 0x22) {
        u16 a = fetch16();
        write8(a, static_cast<u8>(index));
        write8(static_cast<u16>(a + 1), static_cast<u8>(index >> 8));
        opCycles_ = 20;
    } else if (op == 0x2A) {
        u16 a = fetch16();
        index = static_cast<u16>(read8(a) | (read8(static_cast<u16>(a + 1)) << 8));
        opCycles_ = 20;
    } else if (op == 0x23) {
        ++index;
        opCycles_ = 10;
    } else if (op == 0x2B) {
        --index;
        opCycles_ = 10;
    } else if (op == 0x09 || op == 0x19 || op == 0x29 || op == 0x39) {
        u32 rr = op == 0x09 ? ((b_ << 8) | c_) : op == 0x19 ? ((d_ << 8) | e_) :
            op == 0x29                                      ? index :
                                                              sp_;
        u32 sum = index + rr;
        f_ = static_cast<u8>((f_ & (FS | FZ | FP)) | ((sum > 0xFFFF) ? FC : 0) |
                             (((index ^ rr ^ sum) & 0x1000) ? FH : 0));
        index = static_cast<u16>(sum);
        opCycles_ = 15;
    } else if (op == 0x26)
        index = static_cast<u16>((index & 0x00FF) | (fetch8() << 8));
    else if (op == 0x2E)
        index = static_cast<u16>((index & 0xFF00) | fetch8());
    else if (op == 0x36) {
        u8 n = fetch8();
        write8(static_cast<u16>(index + static_cast<s8>(ixDisp_)), n);
        opCycles_ = 19;
    } else if (op == 0x34 || op == 0x35) {
        u16 addr = static_cast<u16>(index + static_cast<s8>(ixDisp_));
        u8 v = read8(addr);
        if (op == 0x34)
            inc8(v);
        else
            dec8(v);
        write8(addr, v);
        opCycles_ = 23;
    } else if (op == 0xE1) {
        index = pop16();
        opCycles_ = 14;
    } else if (op == 0xE5) {
        push16(index);
        opCycles_ = 15;
    } else if (op == 0xE3) {
        u16 v = pop16();
        push16(index);
        index = v;
        opCycles_ = 23;
    } else if (op == 0xE9) {
        pc_ = index;
        opCycles_ = 8;
    } else if (op == 0xF9) {
        sp_ = index;
        opCycles_ = 10;
    } else if (op == 0xCB) {
        // DD CB encoding is DD CB <displacement> <cb-opcode>: the displacement
        // byte comes before the CB opcode byte.
        fetchDisp();
        u8 cb = fetch8();
        int bit = (cb >> 3) & 7;
        int group = cb >> 6;
        u16 addr = static_cast<u16>(index + static_cast<s8>(ixDisp_));
        u8 value = read8(addr);
        if (group == 1) {
            bool set = (value & (1u << bit)) != 0;
            f_ = static_cast<u8>((f_ & FC) | FH | (!set ? FZ : 0) | (value & (FY | FX)) |
                                 ((bit == 7 && set) ? FS : 0));
            opCycles_ = 20;
        } else if (group == 2) {
            write8(addr, static_cast<u8>(value & ~(1u << bit)));
            opCycles_ = 23;
        } else if (group == 3) {
            write8(addr, static_cast<u8>(value | (1u << bit)));
            opCycles_ = 23;
        } else {
            u8 c = 0;
            switch ((cb >> 3) & 7) {
            case 0:
                c = static_cast<u8>(value >> 7);
                value = static_cast<u8>((value << 1) | c);
                break;
            case 1:
                c = value & 1;
                value = static_cast<u8>((value >> 1) | (c << 7));
                break;
            case 2: {
                u8 o = static_cast<u8>(value >> 7);
                value = static_cast<u8>((value << 1) | (flag(FC) ? 1 : 0));
                c = o;
                break;
            }
            case 3: {
                u8 o = value & 1;
                value = static_cast<u8>((value >> 1) | (flag(FC) ? 0x80 : 0));
                c = o;
                break;
            }
            case 4:
                c = static_cast<u8>(value >> 7);
                value = static_cast<u8>(value << 1);
                break;
            case 5:
                c = value & 1;
                value = static_cast<u8>((value >> 1) | (value & 0x80));
                break;
            case 6:
                c = static_cast<u8>(value >> 7);
                value = static_cast<u8>((value << 1) | 1);
                break;
            default:
                c = value & 1;
                value = static_cast<u8>(value >> 1);
                break;
            }
            setFlagsSZP(value);
            f_ = static_cast<u8>((f_ & ~(FC | FH | FN)) | (c ? FC : 0));
            write8(addr, value);
            opCycles_ = 23;
        }
    } else if ((op & 0xC7) == 0x04 || (op & 0xC7) == 0x05) {
        // INC/DEC r with DD/FD prefix: H/L here are IXH/IXL (the (IX+d)
        // forms 0x34/0x35 are handled above).
        int idx = (op >> 3) & 7;
        u8 v = getR(idx);
        if (op & 1)
            dec8(v);
        else
            inc8(v);
        setR(idx, v);
        opCycles_ = 8;
    } else if ((op & 0xC7) == 0x06 && op != 0x36) {
        int idx = (op >> 3) & 7;
        setR(idx, fetch8());
        opCycles_ = 11;
    } else if (op >= 0x40 && op <= 0x7F) {
        int dst = (op >> 3) & 7, src = op & 7;
        if (src == 6) {
            // LD r,(IX+d): the register operand is the real register (H/L
            // are not IXH/IXL when an (IX+d) operand is present).
            const u8 saved = prefix_;
            u8 v = read8(static_cast<u16>(index + static_cast<s8>(ixDisp_)));
            prefix_ = 0;
            setR(dst, v);
            prefix_ = saved;
        } else if (dst == 6) {
            const u8 saved = prefix_;
            prefix_ = 0;
            u8 v = getR(src);
            prefix_ = saved;
            write8(static_cast<u16>(index + static_cast<s8>(ixDisp_)), v);
        } else {
            setR(dst, getR(src));
        }
        opCycles_ = (dst == 6 || src == 6) ? 19 : 8;
    } else if (op >= 0x80 && op <= 0xBF) {
        alu(static_cast<u8>((op >> 3) & 7), getR(op & 7));
        opCycles_ = (op & 7) == 6 ? 19 : 8;
    } else {
        // Fall back to the unprefixed opcode for less common DD/FD forms.
        // Sound drivers rarely use them; documented in docs/Z80.md.
        if (op == 0x01) {
            u16 v = fetch16();
            b_ = static_cast<u8>(v >> 8);
            c_ = static_cast<u8>(v);
        } else if (op == 0x11) {
            u16 v = fetch16();
            d_ = static_cast<u8>(v >> 8);
            e_ = static_cast<u8>(v);
        } else if (op == 0x31)
            sp_ = fetch16();
        else if (op == 0x18) {
            u8 d = fetch8();
            pc_ = static_cast<u16>(pc_ + static_cast<s8>(d));
        } else if (op == 0x10) {
            u8 d = fetch8();
            --b_;
            if (b_) pc_ = static_cast<u16>(pc_ + static_cast<s8>(d));
        } else if (op >= 0x20 && op <= 0x38 && (op & 7) == 0) {
            u8 d = fetch8();
            if (cond((op >> 3) & 3)) pc_ = static_cast<u16>(pc_ + static_cast<s8>(d));
        } else if (op == 0xC3)
            pc_ = fetch16();
    }
    resetPrefix();
    return opCycles_;
}

void Z80::setFlag(u8 bit, bool on) {
    if (on)
        f_ |= bit;
    else
        f_ &= static_cast<u8>(~bit);
}
bool Z80::flag(u8 bit) const { return (f_ & bit) != 0; }

Z80::Regs Z80::save() const {
    Regs r{};
    r.af = static_cast<u16>((a_ << 8) | f_);
    r.bc = static_cast<u16>((b_ << 8) | c_);
    r.de = static_cast<u16>((d_ << 8) | e_);
    r.hl = static_cast<u16>((h_ << 8) | l_);
    r.ix = ix_;
    r.iy = iy_;
    r.sp = sp_;
    r.pc = pc_;
    r.af2 = static_cast<u16>((a2_ << 8) | f2_);
    r.bc2 = static_cast<u16>((b2_ << 8) | c2_);
    r.de2 = static_cast<u16>((d2_ << 8) | e2_);
    r.hl2 = static_cast<u16>((h2_ << 8) | l2_);
    r.i = i_;
    r.r = r_;
    r.iff1 = iff1_ ? 1 : 0;
    r.iff2 = iff2_ ? 1 : 0;
    r.im = im_;
    r.halted = halted_;
    return r;
}

void Z80::load(const Regs& r) {
    a_ = static_cast<u8>(r.af >> 8);
    f_ = static_cast<u8>(r.af);
    b_ = static_cast<u8>(r.bc >> 8);
    c_ = static_cast<u8>(r.bc);
    d_ = static_cast<u8>(r.de >> 8);
    e_ = static_cast<u8>(r.de);
    h_ = static_cast<u8>(r.hl >> 8);
    l_ = static_cast<u8>(r.hl);
    ix_ = r.ix;
    iy_ = r.iy;
    sp_ = r.sp;
    pc_ = r.pc;
    a2_ = static_cast<u8>(r.af2 >> 8);
    f2_ = static_cast<u8>(r.af2);
    b2_ = static_cast<u8>(r.bc2 >> 8);
    c2_ = static_cast<u8>(r.bc2);
    d2_ = static_cast<u8>(r.de2 >> 8);
    e2_ = static_cast<u8>(r.de2);
    h2_ = static_cast<u8>(r.hl2 >> 8);
    l2_ = static_cast<u8>(r.hl2);
    i_ = r.i;
    r_ = r.r;
    iff1_ = r.iff1 != 0;
    iff2_ = r.iff2 != 0;
    im_ = r.im;
    halted_ = r.halted;
}

} // namespace RetroRecomp
