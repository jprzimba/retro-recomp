#include "megadrive/recompiler/m68k/state.h"
#include "megadrive/hardware/memory/bus.h"
#include "common/log.h"
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace RetroRecomp {
namespace {

inline u32 maskFor(u8 size) {
    switch (size) {
    case 1: return 0xFF;
    case 2: return 0xFFFF;
    default: return 0xFFFFFFFF;
    }
}
inline u32 signFor(u8 size) {
    switch (size) {
    case 1: return 0x80;
    case 2: return 0x8000;
    default: return 0x80000000u;
    }
}
inline void setNZ(M68KState& s, u32 value, u8 size) {
    u32 v = value & maskFor(size);
    s.flagN = (v & signFor(size)) ? 1 : 0;
    s.flagZ = v == 0 ? 1 : 0;
}

// The 68000 aliases A7: the active stack pointer is the SSP in
// supervisor mode and the USP in user mode, with the inactive
// value kept in `usp`. Every S-bit transition must swap them.
// Nakajima Satoru F1 Grand Prix runs cooperative user-mode tasks
// whose TRAP #0 handler RTS-returns on the supervisor stack to
// the dispatcher; with one merged stack the handler popped the
// task's wait count ($012C) as a return address and derailed
// into the ROM header at frame 19.
inline void swapStacks(M68KState& s) { std::swap(s.a[7], s.usp); }
inline bool supervisor(const M68KState& s) { return (s.sr & 0x2000) != 0; }

void takeException(M68KState& s, u16 vector) {
    // Diagnostic: report every CPU exception with its vector and PC. The ROM
    // points all CPU-fault vectors at the boot code, so any spurious exception
    // restarts the game (black screen).
    static const bool trace = std::getenv("MD_EXC") != nullptr;
    if (trace) {
        std::printf("EXC vector=%u pc=$%06X sr=%04X\n", vector, s.pc, composeSR(s));
        std::fflush(stdout);
    }
    if (!supervisor(s)) swapStacks(s); // exception frame goes on the SSP
    u16 sr = composeSR(s);
    u32 pc = s.pc;
    m68k_push32(s, pc);
    m68k_push16(s, sr);
    s.sr = static_cast<u16>((s.sr | 0x2000) & ~0x8000);
    s.flagN = s.flagZ = s.flagV = s.flagC = 0;
    s.stopped = 0;
    // The handler address arrives over the 24-bit bus: mask the vector
    // fetch. Tecmo Super Hockey stores the vector number in the top
    // byte of every entry (vector 30 = $1E000802) and relies on this
    // truncation to land at $000802; unmasked, the PC misses the ROM
    // image, block building fails, and the guest loops on vector 4.
    if (s.bus)
        s.pc = s.bus->read32(static_cast<u32>(vector) * 4) & 0xFFFFFFu;
    else
        s.pc = 0;
}

} // namespace

void m68k_take_exception(M68KState& s, u16 vector) { takeException(s, vector); }

u16 getSR(const M68KState& s) { return composeSR(s); }

void setCCRFromSR(M68KState& s, u16 sr) {
    s.flagC = (sr & 1) ? 1 : 0;
    s.flagV = (sr & 2) ? 1 : 0;
    s.flagZ = (sr & 4) ? 1 : 0;
    s.flagN = (sr & 8) ? 1 : 0;
    s.flagX = (sr & 16) ? 1 : 0;
}

void setSR(M68KState& s, u16 value) {
    if (((value & 0x2000) != 0) != supervisor(s)) swapStacks(s);
    s.sr = static_cast<u16>(value & 0xFFE0);
    setCCRFromSR(s, value);
}

u16 m68k_read16(M68KState& s, u32 addr) { return s.bus ? s.bus->read16(addr) : 0xFFFF; }
u32 m68k_read32(M68KState& s, u32 addr) { return s.bus ? s.bus->read32(addr) : 0xFFFFFFFF; }
void m68k_write16(M68KState& s, u32 addr, u16 v) {
    if (s.bus) s.bus->write16(addr, v);
}
void m68k_write32(M68KState& s, u32 addr, u32 v) {
    if (s.bus) s.bus->write32(addr, v);
}

void m68k_push16(M68KState& s, u16 v) {
    s.a[7] -= 2;
    m68k_write16(s, s.a[7], v);
}
void m68k_push32(M68KState& s, u32 v) {
    s.a[7] -= 4;
    m68k_write32(s, s.a[7], v);
}
u16 m68k_pop16(M68KState& s) {
    u16 v = m68k_read16(s, s.a[7]);
    s.a[7] += 2;
    return v;
}
u32 m68k_pop32(M68KState& s) {
    u32 v = m68k_read32(s, s.a[7]);
    s.a[7] += 4;
    return v;
}

u32 m68k_read8(M68KState* s, u32 addr) { return s->bus ? s->bus->read8(addr) : 0xFF; }
u32 m68k_read16(M68KState* s, u32 addr) { return s->bus ? s->bus->read16(addr) : 0xFFFF; }
u32 m68k_read32(M68KState* s, u32 addr) { return s->bus ? s->bus->read32(addr) : 0xFFFFFFFF; }
void m68k_write8(M68KState* s, u32 addr, u32 v) {
    if (s->bus) s->bus->write8(addr, static_cast<u8>(v));
}
void m68k_write16(M68KState* s, u32 addr, u32 v) {
    if (s->bus) s->bus->write16(addr, static_cast<u16>(v));
}
void m68k_write32(M68KState* s, u32 addr, u32 v) {
    if (s->bus) s->bus->write32(addr, v);
}

u32 m68k_divu(M68KState* s, u32 dividend, u32 divisor) {
    if (divisor == 0) {
        s->exc = 5;
        s->flagC = 0;
        return dividend;
    }
    u32 q = dividend / divisor;
    u32 r = dividend % divisor;
    if (q > 0xFFFF) {
        s->flagV = 1;
        s->flagC = 0;
        setNZ(*s, q, 4);
        return dividend;
    }
    u32 result = (r << 16) | q;
    s->flagV = 0;
    s->flagC = 0;
    s->flagN = (q & 0x8000) ? 1 : 0;
    s->flagZ = q == 0 ? 1 : 0;
    return result;
}

u32 m68k_divs(M68KState* s, u32 dividend, u32 divisor) {
    if (divisor == 0) {
        s->exc = 5;
        s->flagC = 0;
        return dividend;
    }
    s32 dv = static_cast<s32>(dividend);
    s32 dr = static_cast<s16>(divisor & 0xFFFF);
    if (dr == 0) {
        s->exc = 5;
        return dividend;
    }
    s32 q = dv / dr;
    s32 r = dv % dr;
    if (q < -32768 || q > 32767) {
        s->flagV = 1;
        s->flagC = 0;
        return dividend;
    }
    u32 result = (static_cast<u32>(r & 0xFFFF) << 16) | static_cast<u32>(q & 0xFFFF);
    s->flagV = 0;
    s->flagC = 0;
    s->flagN = q < 0 ? 1 : 0;
    s->flagZ = q == 0 ? 1 : 0;
    return result;
}

u32 m68k_mulu_value(M68KState* s, u32 src, u32 dst) {
    u32 result = static_cast<u32>(static_cast<u16>(src)) * static_cast<u32>(static_cast<u16>(dst));
    setNZ(*s, result, 4);
    s->flagV = 0;
    s->flagC = 0;
    return result;
}
u32 m68k_muls_value(M68KState* s, u32 src, u32 dst) {
    s32 result = static_cast<s32>(static_cast<s16>(src)) * static_cast<s32>(static_cast<s16>(dst));
    setNZ(*s, static_cast<u32>(result), 4);
    s->flagV = 0;
    s->flagC = 0;
    return static_cast<u32>(result);
}
void m68k_mulu(M68KState* s, u16 src, u16 dst) { s->d[0] = m68k_mulu_value(s, src, dst); }
void m68k_muls(M68KState* s, u16 src, u16 dst) { s->d[0] = m68k_muls_value(s, src, dst); }

u32 m68k_shift(M68KState* s, u8 op, u8 size, u32 value, u32 count) {
    const u32 mask = maskFor(size);
    const u32 msb = signFor(size);
    value &= mask;
    if (count == 0) return value;
    bool x = s->flagX != 0;
    bool c = s->flagC != 0;
    bool v = false;
    u32 result = value;
    switch (op) {
    case 0: // ASL
        for (u32 i = 0; i < count; ++i) {
            bool oldMsb = (result & msb) != 0;
            c = oldMsb;
            x = c;
            result = (result << 1) & mask;
            bool newMsb = (result & msb) != 0;
            if (oldMsb != newMsb) v = true;
        }
        break;
    case 1: // ASR
        for (u32 i = 0; i < count; ++i) {
            c = (result & 1) != 0;
            x = c;
            result = (result >> 1) | (result & msb);
        }
        v = false;
        break;
    case 2: // LSL
        for (u32 i = 0; i < count; ++i) {
            c = (result & msb) != 0;
            x = c;
            result = (result << 1) & mask;
        }
        v = false;
        break;
    case 3: // LSR
        for (u32 i = 0; i < count; ++i) {
            c = (result & 1) != 0;
            x = c;
            result = (result >> 1) & mask;
        }
        v = false;
        break;
    case 4: // ROL
        for (u32 i = 0; i < count; ++i) {
            c = (result & msb) != 0;
            result = ((result << 1) | (c ? 1 : 0)) & mask;
        }
        v = false;
        break;
    case 5: // ROR
        for (u32 i = 0; i < count; ++i) {
            c = (result & 1) != 0;
            result = (result >> 1) | (c ? msb : 0);
        }
        v = false;
        break;
    case 6: // ROXL
        for (u32 i = 0; i < count; ++i) {
            bool newX = (result & msb) != 0;
            c = newX;
            result = ((result << 1) | (x ? 1 : 0)) & mask;
            x = newX;
        }
        v = false;
        break;
    case 7: // ROXR
        for (u32 i = 0; i < count; ++i) {
            bool newX = (result & 1) != 0;
            c = newX;
            result = (result >> 1) | (x ? msb : 0);
            x = newX;
        }
        v = false;
        break;
    default:
        break;
    }
    s->flagC = c ? 1 : 0;
    s->flagX = x ? 1 : 0;
    s->flagV = v ? 1 : 0;
    setNZ(*s, result, size);
    return result & mask;
}

u32 m68k_abcd(M68KState* s, u32 dst, u32 src, bool subtract) {
    u32 lo = 0, hi = 0;
    bool carry = s->flagX != 0;
    u8 a = static_cast<u8>(dst);
    u8 b = static_cast<u8>(src);
    if (!subtract) {
        lo = (a & 0xF) + (b & 0xF) + (carry ? 1 : 0);
        hi = ((a >> 4) & 0xF) + ((b >> 4) & 0xF);
        if (lo > 9) {
            lo -= 10;
            ++hi;
        }
        if (hi > 9) {
            hi -= 10;
            carry = true;
        } else
            carry = false;
    } else {
        s32 l = static_cast<s32>(a & 0xF) - static_cast<s32>(b & 0xF) - (carry ? 1 : 0);
        s32 h = static_cast<s32>((a >> 4) & 0xF) - static_cast<s32>((b >> 4) & 0xF);
        if (l < 0) {
            l += 10;
            --h;
        }
        if (h < 0) {
            h += 10;
            carry = true;
        } else
            carry = false;
        lo = static_cast<u32>(l);
        hi = static_cast<u32>(h);
    }
    u32 result = ((hi & 0xF) << 4) | (lo & 0xF);
    s->flagC = carry ? 1 : 0;
    s->flagX = carry ? 1 : 0;
    if (result != 0) s->flagZ = 0; // Z is only cleared by ABCD/SBCD
    return result;
}

u32 m68k_nbcd(M68KState* s, u32 value) {
    return m68k_abcd(s, 0, value, true);
}

u32 m68k_tas(M68KState* s, u32 value) {
    u8 v = static_cast<u8>(value);
    setNZ(*s, v, 1);
    s->flagV = 0;
    s->flagC = 0;
    return v | 0x80;
}

u32 m68k_bitop(M68KState* s, u8 op, u32 value, u32 bit, u8 size) {
    u32 bits = (size == 4) ? 32 : 8;
    bit %= bits;
    u32 mask = 1u << bit;
    bool wasSet = (value & mask) != 0;
    s->flagZ = wasSet ? 0 : 1;
    switch (op) {
    case 0: break; // BTST
    case 1: value |= mask; break; // BSET
    case 2: value &= ~mask; break; // BCLR
    case 3: value ^= mask; break; // BCHG
    default: break;
    }
    return value;
}

void m68k_chk(M68KState* s, u32 value, u32 bound, u16 dregIndex) {
    s32 v = static_cast<s16>(value & 0xFFFF);
    s32 b = static_cast<s16>(bound & 0xFFFF);
    if (v < 0) {
        s->flagN = 1;
        s->exc = 6;
    } else if (v > b) {
        s->flagN = 0;
        s->exc = 6;
    } else {
        s->flagN = 0;
        s->flagZ = 0;
        s->flagV = 0;
    }
    (void)dregIndex;
}

u32 m68k_movep_read(M68KState* s, u32 addr, u8 size) {
    u32 v = m68k_read8(s, addr) << 8;
    v |= m68k_read8(s, addr + 2);
    if (size == 4) {
        v <<= 16;
        v |= m68k_read8(s, addr + 4) << 8;
        v |= m68k_read8(s, addr + 6);
    }
    return v;
}

void m68k_movep_write(M68KState* s, u32 addr, u8 size, u32 value) {
    if (size == 4) {
        m68k_write8(s, addr, (value >> 24) & 0xFF);
        m68k_write8(s, addr + 2, (value >> 16) & 0xFF);
        m68k_write8(s, addr + 4, (value >> 8) & 0xFF);
        m68k_write8(s, addr + 6, value & 0xFF);
    } else {
        m68k_write8(s, addr, (value >> 8) & 0xFF);
        m68k_write8(s, addr + 2, value & 0xFF);
    }
}

void m68k_link(M68KState* s, u32 areg, s16 disp) {
    areg &= 7;
    m68k_push32(*s, s->a[areg]);
    s->a[areg] = s->a[7];
    s->a[7] = static_cast<u32>(static_cast<s32>(s->a[7]) + disp);
}
void m68k_unlk(M68KState* s, u32 areg) {
    areg &= 7;
    s->a[7] = s->a[areg];
    s->a[areg] = m68k_pop32(*s);
}
void m68k_rts(M68KState* s) { s->pc = m68k_pop32(*s); }
void m68k_rte(M68KState* s) {
    u16 sr = m68k_pop16(*s);
    s->pc = m68k_pop32(*s);
    setSR(*s, sr);
}
void m68k_rtr(M68KState* s) {
    u16 ccr = m68k_pop16(*s);
    setCCRFromSR(*s, ccr);
    s->pc = m68k_pop32(*s);
}

void m68k_trap(M68KState* s, u32 vector) {
    takeException(*s, static_cast<u16>(32 + vector));
}
void m68k_illegal(M68KState* s) { takeException(*s, 4); }
void m68k_trace_check(M68KState* s) { (void)s; }

void m68k_move_to_sr(M68KState* s, u32 value) {
    if (!(s->sr & 0x2000)) {
        takeException(*s, 8);
        return;
    }
    setSR(*s, static_cast<u16>(value));
}

void m68k_move_from_sr(M68KState* s, u32* out) { *out = composeSR(*s); }
void m68k_move_to_ccr(M68KState* s, u32 value) { setCCRFromSR(*s, static_cast<u16>(value)); }

void m68k_move_usp(M68KState* s, u32 areg, bool toUsp) {
    areg &= 7;
    if (!(s->sr & 0x2000)) {
        takeException(*s, 8);
        return;
    }
    if (toUsp)
        s->usp = s->a[areg];
    else
        s->a[areg] = s->usp;
}

u32 m68k_readmovem(M68KState* s, u32 addr, u8 size) {
    return size == 4 ? m68k_read32(*s, addr) : m68k_read16(*s, addr);
}
void m68k_writemovem(M68KState* s, u32 addr, u32 value, u8 size) {
    if (size == 4)
        m68k_write32(*s, addr, value);
    else
        m68k_write16(*s, addr, static_cast<u16>(value));
}

bool m68k_take_interrupt(M68KState& s, int level, u32 vector) {
    int mask = (getSR(s) >> 8) & 7;
    if (level <= mask) return false;
    if (!supervisor(s)) swapStacks(s); // interrupt frame goes on the SSP
    u16 sr = composeSR(s);
    m68k_push32(s, s.pc);
    m68k_push16(s, sr);
    s.sr = static_cast<u16>((s.sr | 0x2000) & ~0x8000);
    s.sr = static_cast<u16>((s.sr & ~0x0700) | ((level & 7) << 8));
    s.stopped = 0;
    // Same 24-bit truncation as takeException: the vector must reach
    // the handler the bus sees, not the raw table long.
    s.pc = s.bus ? (s.bus->read32(vector * 4) & 0xFFFFFFu) : 0;
    return true;
}

M68KFlagsSnapshot snapshotFlags(const M68KState& s) {
    return { s.flagN, s.flagZ, s.flagV, s.flagC, s.flagX };
}
void restoreFlags(M68KState& s, const M68KFlagsSnapshot& f) {
    s.flagN = f.n;
    s.flagZ = f.z;
    s.flagV = f.v;
    s.flagC = f.c;
    s.flagX = f.x;
}

u32 m68k_shift_call(M68KState* s, u32 packed, u32 value) {
    u8 op = static_cast<u8>(packed & 0xFF);
    u8 size = static_cast<u8>((packed >> 8) & 0xFF);
    u32 count = packed >> 16;
    return m68k_shift(s, op, size, value, count);
}

u32 m68k_bitop_call(M68KState* s, u32 packed, u32 value) {
    u8 op = static_cast<u8>(packed & 0xFF);
    u8 size = static_cast<u8>((packed >> 8) & 0xFF);
    u32 bit = packed >> 16;
    return m68k_bitop(s, op, value, bit, size);
}

u32 m68k_addx_call(M68KState* s, u32 dst, u32 src, u32 size) {
    u32 mask = maskFor(static_cast<u8>(size));
    u32 sign = signFor(static_cast<u8>(size));
    u32 x = s->flagX;
    u64 full = static_cast<u64>(dst & mask) + (src & mask) + x;
    u32 r = static_cast<u32>(full) & mask;
    s->flagC = full > mask ? 1 : 0;
    s->flagX = s->flagC;
    s->flagV = ((((dst & mask) ^ r) & ((src & mask) ^ r) & sign) != 0) ? 1 : 0;
    s->flagN = (r & sign) ? 1 : 0;
    if (r != 0) s->flagZ = 0;
    return r;
}

u32 m68k_subx_call(M68KState* s, u32 dst, u32 src, u32 size) {
    u32 mask = maskFor(static_cast<u8>(size));
    u32 sign = signFor(static_cast<u8>(size));
    u64 sub = static_cast<u64>(src & mask) + s->flagX;
    u32 r = static_cast<u32>(dst - static_cast<u32>(sub)) & mask;
    s->flagC = static_cast<u64>(dst & mask) < sub ? 1 : 0;
    s->flagX = s->flagC;
    s->flagV = ((((dst & mask) ^ (src & mask)) & ((dst & mask) ^ r) & sign) != 0) ? 1 : 0;
    s->flagN = (r & sign) ? 1 : 0;
    if (r != 0) s->flagZ = 0;
    return r;
}

int m68k_test_condition(M68KState* s, int c) {
    bool n = s->flagN, z = s->flagZ, v = s->flagV, cc = s->flagC;
    switch (c & 15) {
    case 0: return 1;
    case 1: return 0;
    case 2: return !cc && !z;
    case 3: return cc || z;
    case 4: return !cc;
    case 5: return cc;
    case 6: return !z;
    case 7: return z;
    case 8: return !v;
    case 9: return v;
    case 10: return !n;
    case 11: return n;
    case 12: return n == v;
    case 13: return n != v;
    case 14: return !z && (n == v);
    case 15: return z || (n != v);
    }
    return 0;
}

u32 m68k_negx_call(M68KState* s, u32 dst, u32 size) {
    u32 mask = maskFor(static_cast<u8>(size));
    u32 sign = signFor(static_cast<u8>(size));
    u32 x = s->flagX;
    u32 r = (0u - (dst & mask) - x) & mask;
    s->flagC = ((dst & mask) != 0 || x) ? 1 : 0;
    s->flagX = s->flagC;
    s->flagV = (((dst & mask) & r & sign) != 0) ? 1 : 0;
    s->flagN = (r & sign) ? 1 : 0;
    if (r != 0) s->flagZ = 0;
    return r;
}

u32 m68k_get_sr(M68KState* s) { return composeSR(*s); }
void m68k_set_sr(M68KState* s, u32 value) { m68k_move_to_sr(s, value); }
u32 m68k_get_ccr(M68KState* s) { return ccrFromFlags(*s); }
void m68k_set_ccr(M68KState* s, u32 value) { setCCRFromSR(*s, static_cast<u16>(value)); }

void m68k_logical_status(M68KState* s, u32 value, u32 mode) {
    const bool ccrOnly = (mode & 4) != 0;
    const u16 mask = ccrOnly ? 0x00FFu : 0xFFFFu;
    const u16 v = static_cast<u16>(value) & mask;
    const u16 cur = ccrOnly ? ccrFromFlags(*s) : composeSR(*s);
    u16 r = cur;
    switch (mode & 3) {
    case 0: r = static_cast<u16>(cur | v); break;
    case 1: r = static_cast<u16>(cur & v); break;
    default: r = static_cast<u16>(cur ^ v); break;
    }
    if (ccrOnly)
        setCCRFromSR(*s, r);
    else
        setSR(*s, r);
}

} // namespace RetroRecomp
