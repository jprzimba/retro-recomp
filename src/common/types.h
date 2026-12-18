#pragma once
// Basic fixed-width types and small helpers shared by all subsystems.
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>
#include <array>
#include <memory>

namespace RetroRecomp {

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s8 = int8_t;
using s16 = int16_t;
using s32 = int32_t;
using s64 = int64_t;

constexpr u32 kMegaDriveClock = 53693175;           // NTSC master clock (53.693175 MHz)
constexpr u32 kM68kClock = 7670453;                 // NTSC 68000 clock
constexpr u32 kZ80Clock = 3579545;                  // NTSC Z80 clock
constexpr u32 kLinesPerFrameNtsc = 262;
constexpr u32 kLinesPerFramePal = 313;
constexpr u32 kM68kFrameCycles = 128006; // 7670453 Hz / 59.922751 Hz
constexpr u32 kActiveLinesNtsc = 224;
constexpr u32 kScreenWidthMax = 320;
constexpr u32 kScreenHeightMax = 240;
constexpr u32 kAudioSampleRate = 44100;
constexpr double kTargetFrameRate = 59.922751;

constexpr u32 alignUp(u32 v, u32 a) { return (v + a - 1) & ~(a - 1); }

template <typename T>
constexpr T bit(T v, unsigned n) { return static_cast<T>((v >> n) & 1); }

inline u16 readBE16(const u8* p) { return static_cast<u16>((p[0] << 8) | p[1]); }
inline u32 readBE32(const u8* p) {
    return (static_cast<u32>(p[0]) << 24) | (static_cast<u32>(p[1]) << 16) |
           (static_cast<u32>(p[2]) << 8) | p[3];
}
inline void writeBE16(u8* p, u16 v) { p[0] = static_cast<u8>(v >> 8); p[1] = static_cast<u8>(v); }
inline void writeBE32(u8* p, u32 v) {
    p[0] = static_cast<u8>(v >> 24); p[1] = static_cast<u8>(v >> 16);
    p[2] = static_cast<u8>(v >> 8);  p[3] = static_cast<u8>(v);
}

inline u32 signExtend8(u32 v) { return static_cast<u32>(static_cast<s8>(v)); }
inline u32 signExtend16(u32 v) { return static_cast<u32>(static_cast<s16>(v)); }

} // namespace RetroRecomp
