#pragma once
// SNES machine: 65C816 (native JIT or reference interpreter) + PPU + APU
// mailbox/IPL + DMA + memory map. This is the runtime target the `snesgame`
// host drives one frame at a time.
#include "snes/apu.h"
#include "common/audio_mixer.h"
#include "snes/bus.h"
#include "snes/cpu/state.h"
#include "snes/ppu.h"
#include "snes/recompiler/jit.h"
#include "snes/rom.h"
#include <string>
#include <vector>

namespace RetroRecomp::snes {

// Approximate NTSC frame budget in CPU cycles (~3.58 MHz / 59.92 Hz).
inline constexpr u32 kSnesFrameCpuCycles = 59736;
inline constexpr u32 kSnesVisibleCpuCycles = 50000;
// PAL 50 Hz console: 312 scanlines * 1364 master clocks / 6 = 70,928 CPU
// cycles per frame; the visible portion scales from the NTSC 224/262 ratio.
inline constexpr u32 kSnesPalFrameCpuCycles = 70928;
inline constexpr u32 kSnesPalVisibleCpuCycles = 50922;

// Auto-joypad bit layout as seen in JOY1L/JOY1H ($4218/$4219).
inline constexpr u16 kSnesPadB = 0x8000;
inline constexpr u16 kSnesPadY = 0x4000;
inline constexpr u16 kSnesPadSelect = 0x2000;
inline constexpr u16 kSnesPadStart = 0x1000;
inline constexpr u16 kSnesPadUp = 0x0800;
inline constexpr u16 kSnesPadDown = 0x0400;
inline constexpr u16 kSnesPadLeft = 0x0200;
inline constexpr u16 kSnesPadRight = 0x0100;
inline constexpr u16 kSnesPadA = 0x0080;
inline constexpr u16 kSnesPadX = 0x0040;
inline constexpr u16 kSnesPadL = 0x0020;
inline constexpr u16 kSnesPadR = 0x0010;

class SnesMachine : public SnesIo {
public:
    SnesMachine();

    bool loadRom(const SnesRom& rom);
    bool loadRomData(std::vector<u8> rawImage, bool hiRom, u32 sramSize, bool pal = false);
    void reset();

    // Advances one frame: visible period, VBlank + NMI, renders the PPU
    // framebuffer. `joypad` uses the kSnesPad* bit layout.
    void runFrame(u16 joypad = 0, u16 joypad2 = 0);

    // SnesIo (hardware registers at $2000-$5FFF).
    u8 read(u32 addr) override;
    void write(u32 addr, u8 value) override;

    void setUseJit(bool v) { useJit_ = v; }
    bool useJit() const { return useJit_; }
    bool pal() const { return pal_; }
    double frameRate() const { return pal_ ? 50.0 : 59.92; }
    // Host audio balance/quality options (same controls as the Mega Drive
    // launcher/Extras panel).
    void setSoundVolumes(int musicPercent, int sfxPercent);
    void setHighQualityAudio(bool on) { apu_.setHighQualityAudio(on); }
    void setBassBoost(bool on) { apu_.setBassBoost(on); }
    u8 hdmaEn() const { return hdmaen_; }
    u8 nmiEn() const { return nmitimen_; }
    bool vblankFlag() const { return vblankFlag_; }
    bool nmiFlag() const { return nmiFlag_; }
    u8 dmaReg(int ch, int reg) const { return dmaRegs_[ch & 7][reg & 15]; }

    SnesCpuState& cpu() { return cpu_; }
    const SnesCpuState& cpu() const { return cpu_; }
    SnesBus& bus() { return bus_; }
    const SnesBus& bus() const { return bus_; }
    SnesPpu& ppu() { return ppu_; }
    SnesApu& apu() { return apu_; }
    SnesJit& jit() { return jit_; }
    SnesFramebuffer& framebuffer() { return framebuffer_; }
    const SnesFramebuffer& framebuffer() const { return framebuffer_; }
    AudioMixer& audioMixer() { return audioMixer_; }
    const AudioMixer& audioMixer() const { return audioMixer_; }
    u32 lastAudioSamples() const { return lastAudioSamples_; }
    u64 droppedAudioSamples() const { return apu_.droppedAudioFrames(); }
    const SnesJitStats& jitStats() const { return jit_.stats(); }
    u64 frameCount() const { return frames_; }
    u64 totalCycles() const { return totalCycles_; }
    const SnesRom& rom() const { return rom_; }

    bool saveScreenshotPpm(const std::string& path) const;

private:
    void runCpuTo(u32 targetCycles);
    void runDma(u8 mask);
    void prepareHdmaLineStates();
    void loadJoypad(u16 pad, u16 pad2 = 0);
    void syncApu(u32 mainCpuCycles);

    SnesRom rom_;
    SnesBus bus_;
    SnesPpu ppu_;
    AudioMixer audioMixer_;
    SnesApu apu_;
    SnesCpuState cpu_;
    SnesJit jit_;
    SnesFramebuffer framebuffer_;
    u32 frameApuMainCycles_ = 0;
    double apuCycleAccumulator_ = 0.0;
    u32 lastAudioSamples_ = 0;
    bool useJit_ = true;
    bool pal_ = false;

    u8 nmitimen_ = 0;
    u8 wrio_ = 0xFF;
    bool vblankFlag_ = false;
    bool nmiFlag_ = false;
    u8 mpyA_ = 0xFF, mpyB_ = 0xFF;
    u16 mpyResult_ = 0;
    u16 dividend_ = 0;
    u8 divisor_ = 0xFF;
    u16 quotient_ = 0, remResult_ = 0;
    u8 htime_[2]{};
    u8 vtime_[2]{};
    u8 hdmaen_ = 0;
    u8 memsel_ = 0;
    u8 dmaRegs_[8][16]{};
    u32 wmAddr_ = 0;
    u16 pad_ = 0;
    u8 joyRegs_[8]{};
    u16 serialData_ = 0;
    int serialBit_ = 0;
    bool serialLatch_ = false;
    // Per-scanline PPU register snapshots produced by HDMA for the current
    // frame. Reused every frame (no per-frame allocation).
    SnesPpuRegSnapshot hdmaLineStates_[SnesFramebuffer::kHeight]{};
    u64 frames_ = 0;
    u64 totalCycles_ = 0;
};

} // namespace RetroRecomp::snes
