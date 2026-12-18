#pragma once
#include "common/types.h"
#include <cstddef>

namespace RetroRecomp {
class Bus;

// Architectural state of the emulated 68000. The generated x64 code keeps a
// pointer to this structure in a callee-saved register and accesses fields
// directly, so field order is part of the generated-code ABI. Bump the cache
// version whenever it changes.
struct M68KState {
    u32 d[8]{};
    u32 a[8]{};
    u32 pc = 0;
    u32 usp = 0;
    u32 isp = 0;
    u16 sr = 0x2700;       // system byte; CCR bits are stored separately
    u8 flagN = 0;
    u8 flagZ = 1;
    u8 flagV = 0;
    u8 flagC = 0;
    u8 flagX = 0;
    u8 stopped = 0;
    u8 halted = 0;
    u8 exc = 0;            // pending exception vector (5=div0, 6=chk, 4=illegal)
    u32 cycles = 0;        // cycles elapsed within the current frame/slice
    u64 totalCycles = 0;
    Bus* bus = nullptr;
};

static_assert(offsetof(M68KState, d) == 0, "M68KState ABI");
static_assert(offsetof(M68KState, a) == 32, "M68KState ABI");
static_assert(offsetof(M68KState, pc) == 64, "M68KState ABI");

constexpr u32 kFlagMaskC = 0x0001;
constexpr u32 kFlagMaskV = 0x0002;
constexpr u32 kFlagMaskZ = 0x0004;
constexpr u32 kFlagMaskN = 0x0008;
constexpr u32 kFlagMaskX = 0x0010;

inline u16 ccrFromFlags(const M68KState& s) {
    return static_cast<u16>((s.flagN ? 8 : 0) | (s.flagZ ? 4 : 0) |
                            (s.flagV ? 2 : 0) | (s.flagC ? 1 : 0) |
                            (s.flagX ? 16 : 0));
}
inline u16 composeSR(const M68KState& s) { return static_cast<u16>((s.sr & 0xFFE0) | ccrFromFlags(s)); }
void setCCRFromSR(M68KState& s, u16 sr);
// Update SR system byte and CCR atomically (used by MOVE to SR, RTE, interrupts).
void setSR(M68KState& s, u16 value);
u16 getSR(const M68KState& s);

// Stack helpers using the current A7.
u16 m68k_read16(M68KState& s, u32 addr);
u32 m68k_read32(M68KState& s, u32 addr);
void m68k_write16(M68KState& s, u32 addr, u16 v);
void m68k_write32(M68KState& s, u32 addr, u32 v);
void m68k_push16(M68KState& s, u16 v);
void m68k_push32(M68KState& s, u32 v);
u16 m68k_pop16(M68KState& s);
u32 m68k_pop32(M68KState& s);

// Memory access used by generated code.
u32 m68k_read8(M68KState* s, u32 addr);
u32 m68k_read16(M68KState* s, u32 addr);
u32 m68k_read32(M68KState* s, u32 addr);
void m68k_write8(M68KState* s, u32 addr, u32 v);
void m68k_write16(M68KState* s, u32 addr, u32 v);
void m68k_write32(M68KState* s, u32 addr, u32 v);

// Complex instruction helpers shared by the JIT and IR interpreter.
u32 m68k_shift(M68KState* s, u8 op, u8 size, u32 value, u32 count);
u32 m68k_shift_call(M68KState* s, u32 packed, u32 value);
u32 m68k_bitop_call(M68KState* s, u32 packed, u32 value);
u32 m68k_addx_call(M68KState* s, u32 dst, u32 src, u32 size);
u32 m68k_subx_call(M68KState* s, u32 dst, u32 src, u32 size);
u32 m68k_negx_call(M68KState* s, u32 dst, u32 size);
int m68k_test_condition(M68KState* s, int cond);
u32 m68k_get_sr(M68KState* s);
void m68k_set_sr(M68KState* s, u32 value);
u32 m68k_get_ccr(M68KState* s);
void m68k_set_ccr(M68KState* s, u32 value);
// ORI/ANDI/EORI to CCR or SR. mode bits 0-1 select OR/AND/EOR, bit 2 selects
// the CCR (byte) form instead of the SR (word) form.
void m68k_logical_status(M68KState* s, u32 value, u32 mode);
u32 m68k_divu(M68KState* s, u32 dividend, u32 divisor);
u32 m68k_divs(M68KState* s, u32 dividend, u32 divisor);
u32 m68k_abcd(M68KState* s, u32 dst, u32 src, bool subtract);
u32 m68k_nbcd(M68KState* s, u32 value);
u32 m68k_tas(M68KState* s, u32 value);void m68k_mulu(M68KState* s, u16 src, u16 dst);
void m68k_muls(M68KState* s, u16 src, u16 dst);
u32 m68k_mulu_value(M68KState* s, u32 src, u32 dst);
u32 m68k_muls_value(M68KState* s, u32 src, u32 dst);
u32 m68k_bitop(M68KState* s, u8 op, u32 value, u32 bit, u8 size);
void m68k_chk(M68KState* s, u32 value, u32 bound, u16 dregIndex);
u32 m68k_movep_read(M68KState* s, u32 addr, u8 size);
void m68k_movep_write(M68KState* s, u32 addr, u8 size, u32 value);
void m68k_link(M68KState* s, u32 areg, s16 disp);
void m68k_unlk(M68KState* s, u32 areg);
void m68k_rts(M68KState* s);
void m68k_rte(M68KState* s);
void m68k_rtr(M68KState* s);
void m68k_trap(M68KState* s, u32 vector);
void m68k_move_to_sr(M68KState* s, u32 value);
void m68k_move_from_sr(M68KState* s, u32* out);
void m68k_move_to_ccr(M68KState* s, u32 value);
void m68k_move_usp(M68KState* s, u32 areg, bool toUsp);
u32 m68k_readmovem(M68KState* s, u32 addr, u8 size);
void m68k_writemovem(M68KState* s, u32 addr, u32 value, u8 size);
void m68k_illegal(M68KState* s);
void m68k_trace_check(M68KState* s);

// Interrupt delivery. Returns true when an interrupt was taken.
bool m68k_take_interrupt(M68KState& s, int level, u32 vector);
void m68k_take_exception(M68KState& s, u16 vector);

struct M68KFlagsSnapshot {
    u8 n, z, v, c, x;
};
M68KFlagsSnapshot snapshotFlags(const M68KState& s);
void restoreFlags(M68KState& s, const M68KFlagsSnapshot& f);

} // namespace RetroRecomp
