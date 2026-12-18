#pragma once
// Architectural state of the SNES 65C816 CPU.
//
// Field order is part of the future generated-code ABI (like M68KState on the
// Mega Drive side): bump kSnesCacheVersion when it changes. The reference
// interpreter and the static analyzer share this declaration.
#include "common/types.h"
#include <cstddef>

namespace RetroRecomp::snes {

class SnesBus;

// Status register bits (P). C Z I D X M V N.
inline constexpr u8 kCpuFlagC = 0x01;
inline constexpr u8 kCpuFlagZ = 0x02;
inline constexpr u8 kCpuFlagI = 0x04;
inline constexpr u8 kCpuFlagD = 0x08;
inline constexpr u8 kCpuFlagX = 0x10; // index registers are 8-bit when set
inline constexpr u8 kCpuFlagM = 0x20; // accumulator is 8-bit when set
inline constexpr u8 kCpuFlagV = 0x40;
inline constexpr u8 kCpuFlagN = 0x80;

// Emulation mode is entered at reset: 8-bit A/X/Y, stack forced to page $01,
// direct page forced to $0000. Clearing E enters native mode.
struct SnesCpuState {
    u16 a = 0;      // 16-bit accumulator: low byte = A, high byte = B
    u16 x = 0;      // index X (high byte ignored/0 while X flag is set)
    u16 y = 0;      // index Y (high byte ignored/0 while X flag is set)
    u16 s = 0x01FF; // stack pointer (offset within bank 0)
    u16 d = 0;      // direct page base (ignored while E=1)
    u16 pc = 0;     // program counter within PBR
    u8 pbr = 0;     // program bank register
    u8 dbr = 0;     // data bank register
    u8 p = kCpuFlagI | kCpuFlagM | kCpuFlagX; // status register
    u8 e = 1;       // emulation flag (1 = emulation mode)
    u8 waiting = 0; // WAI executed, waiting for an interrupt
    u8 stopped = 0; // STP executed
    u8 pad0 = 0;
    u32 cycles = 0; // approximate cycles elapsed in the current slice
    u64 totalCycles = 0;
    SnesBus* bus = nullptr;
    // Native JIT entry point used by generated blocks for helper calls. It is
    // a data pointer (not baked into cached code), so `.snc` caches stay
    // relocatable across process layouts.
    void* execHelper = nullptr;
};

static_assert(offsetof(SnesCpuState, a) == 0, "SnesCpuState ABI");
static_assert(offsetof(SnesCpuState, x) == 2, "SnesCpuState ABI");
static_assert(offsetof(SnesCpuState, y) == 4, "SnesCpuState ABI");
static_assert(offsetof(SnesCpuState, s) == 6, "SnesCpuState ABI");
static_assert(offsetof(SnesCpuState, d) == 8, "SnesCpuState ABI");
static_assert(offsetof(SnesCpuState, pc) == 10, "SnesCpuState ABI");
static_assert(offsetof(SnesCpuState, pbr) == 12, "SnesCpuState ABI");
static_assert(offsetof(SnesCpuState, p) == 14, "SnesCpuState ABI");
static_assert(offsetof(SnesCpuState, e) == 15, "SnesCpuState ABI");
static_assert(offsetof(SnesCpuState, cycles) == 20, "SnesCpuState ABI");
static_assert(offsetof(SnesCpuState, totalCycles) == 24, "SnesCpuState ABI");
static_assert(offsetof(SnesCpuState, bus) == 32, "SnesCpuState ABI");
static_assert(offsetof(SnesCpuState, execHelper) == 40, "SnesCpuState ABI");

// In emulation mode the M and X flags are always set (8-bit registers); the
// hardware ignores writes that try to clear them.
inline void snesCpuEnforceEmulationFlags(SnesCpuState& s) {
    if (s.e) s.p |= kCpuFlagM | kCpuFlagX;
}

// True when A / X,Y operate on 16 bits. Always false in emulation mode.
inline bool snesCpuM16(const SnesCpuState& s) { return (s.p & kCpuFlagM) == 0; }
inline bool snesCpuX16(const SnesCpuState& s) { return (s.p & kCpuFlagX) == 0; }

inline u16 snesCpuReadA(const SnesCpuState& s, bool wide) {
    return wide ? s.a : static_cast<u16>(s.a & 0x00FF);
}
inline void snesCpuWriteA(SnesCpuState& s, u16 value, bool wide) {
    s.a = wide ? value : static_cast<u16>((s.a & 0xFF00) | (value & 0x00FF));
}
inline u16 snesCpuReadX(const SnesCpuState& s, bool wide) {
    const u16 v = wide ? s.x : static_cast<u16>(s.x & 0x00FF);
    return v;
}
inline u16 snesCpuReadY(const SnesCpuState& s, bool wide) {
    const u16 v = wide ? s.y : static_cast<u16>(s.y & 0x00FF);
    return v;
}
inline void snesCpuWriteX(SnesCpuState& s, u16 value, bool wide) {
    s.x = wide ? value : static_cast<u16>(value & 0x00FF);
}
inline void snesCpuWriteY(SnesCpuState& s, u16 value, bool wide) {
    s.y = wide ? value : static_cast<u16>(value & 0x00FF);
}

// Status byte as pushed by interrupts/BRK/COP. In emulation mode bits 4 and 5
// in the pushed copy are the B and (unused, always 1) flags: BRK/COP set B,
// hardware IRQ/NMI clear it. In native mode bit 4 is the real X flag, so P is
// pushed unchanged (there is no separate B flag to report).
inline u8 snesCpuStatusForPush(const SnesCpuState& s, bool softwareBreak) {
    u8 p = s.p;
    if (s.e) {
        p |= kCpuFlagM;
        if (softwareBreak) p |= kCpuFlagX;
        else p &= static_cast<u8>(~kCpuFlagX);
    }
    return p;
}

} // namespace RetroRecomp::snes
