#pragma once
// SNES machine: 65C816 (native JIT or reference interpreter) + PPU + APU
// mailbox/IPL + DMA + memory map. This is the runtime target the `snesgame`
// host drives one frame at a time.
#include "core/snes/apu.h"
#include "common/audio_mixer.h"
#include "core/snes/bus.h"
#include "core/snes/cx4.h"
#include "core/snes/dsp1.h"
#include "core/snes/gsu.h"
#include "core/snes/cpu/state.h"
#include "core/snes/ppu.h"
#include "core/snes/recompiler/jit.h"
#include "core/snes/rom.h"
#include <string>
#include <vector>

namespace RetroRecomp::snes {

	// Approximate NTSC frame budget in CPU cycles (~3.58 MHz / 59.92 Hz).
	// Visible period ends at V=225 (beginning of VBlank for the 224-line mode),
	// so VBlank lasts the real 37 scanlines (~8,436 cycles), not an artificially
	// long slice. Games polling HVBJOY ($4212 bit7) during VBlank rely on this.
	inline constexpr u32 kSnesFrameCpuCycles = 59736;
	inline constexpr u32 kSnesVisibleCpuCycles = 51300;
	// PAL 50 Hz console: 312 scanlines * 1364 master clocks / 6 = 70,928 CPU
	// cycles per frame; VBlank begins at V=240 (240/312 of the frame).
	inline constexpr u32 kSnesPalFrameCpuCycles = 70928;
	inline constexpr u32 kSnesPalVisibleCpuCycles = 54560;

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

		bool loadRom(const SnesRom &rom);
		bool loadRomData(std::vector<u8> rawImage, bool hiRom, u32 sramSize, bool pal = false);
		void reset();

		// Advances one frame: visible period, VBlank + NMI, renders the PPU
		// framebuffer. `joypad` uses the kSnesPad* bit layout.
		void runFrame(u16 joypad = 0, u16 joypad2 = 0);

		// SnesIo (hardware registers at $2000-$5FFF).
		u8 read(u32 addr) override;
		void write(u32 addr, u8 value) override;

		void setUseJit(bool v) {
			useJit_ = v;
		}
		bool useJit() const {
			return useJit_;
		}
		// Optional Street Fighter Alpha 2 (USA) pre-fight pause fix. The in-memory
		// ROM copy is patched when loadRom runs; the embedded ROM/cache stay intact.
		void setApplySfa2Patches(bool on) {
			applySfa2Patches_ = on;
		}
		bool sfa2PatchesEnabled() const {
			return applySfa2Patches_;
		}
		bool sfa2PatchesActive() const {
			return sfa2PatchesActive_;
		}
		bool pal() const {
			return pal_;
		}
		double frameRate() const {
			return pal_ ? 50.0 : 59.92;
		}
		// Host audio balance/quality options (same controls as the Mega Drive
		// launcher/Extras panel).
		void setSoundVolumes(int musicPercent, int sfxPercent);
		void setHighQualityAudio(bool on) {
			apu_.setHighQualityAudio(on);
		}
		void setBassBoost(bool on) {
			apu_.setBassBoost(on);
		}
		u8 hdmaEn() const {
			return hdmaen_;
		}
		u8 nmiEn() const {
			return nmitimen_;
		}
		bool vblankFlag() const {
			return vblankFlag_;
		}
		bool nmiFlag() const {
			return nmiFlag_;
		}
		u8 dmaReg(int ch, int reg) const {
			return dmaRegs_[ch & 7][reg & 15];
		}

		SnesCpuState &cpu() {
			return cpu_;
		}
		const SnesCpuState &cpu() const {
			return cpu_;
		}
		SnesBus &bus() {
			return bus_;
		}
		const SnesBus &bus() const {
			return bus_;
		}
		SnesPpu &ppu() {
			return ppu_;
		}
		SnesCx4 &cx4() {
			return cx4_;
		}
		const SnesCx4 &cx4() const {
			return cx4_;
		}
		SnesDsp1 &dsp1() {
			return dsp1_;
		}
		const SnesDsp1 &dsp1() const {
			return dsp1_;
		}
		bool dsp1Enabled() const {
			return dsp1Enabled_;
		}
		SnesGsu &gsu() {
			return gsu_;
		}
		const SnesGsu &gsu() const {
			return gsu_;
		}
		bool superFxEnabled() const {
			return superFxEnabled_;
		}
		SnesApu &apu() {
			return apu_;
		}
		SnesJit &jit() {
			return jit_;
		}
		SnesFramebuffer &framebuffer() {
			return framebuffer_;
		}
		const SnesFramebuffer &framebuffer() const {
			return framebuffer_;
		}
		AudioMixer &audioMixer() {
			return audioMixer_;
		}
		const AudioMixer &audioMixer() const {
			return audioMixer_;
		}
		u32 lastAudioSamples() const {
			return lastAudioSamples_;
		}
		u64 droppedAudioSamples() const {
			return apu_.droppedAudioFrames();
		}
		const SnesJitStats &jitStats() const {
			return jit_.stats();
		}
		u64 frameCount() const {
			return frames_;
		}
		u64 totalCycles() const {
			return totalCycles_;
		}
		const SnesRom &rom() const {
			return rom_;
		}

		bool saveScreenshotPpm(const std::string &path) const;

		// Complete SNES machine snapshot (65C816, WRAM/SRAM, PPU, APU/SPC700/
		// S-DSP, DMA/HDMA/timers, coprocessors and timing) keyed to ROM SHA-256.
		bool saveStateToMemory(std::vector<u8> &out, std::string &error) const;
		bool loadStateFromMemory(const u8* data, size_t size, std::string &error);
		bool saveStateToFile(const std::string &path, std::string &error) const;
		bool loadStateFromFile(const std::string &path, std::string &error);

	private:
		void runCpuTo(u32 targetCycles);
		void runDma(u8 mask);
		void prepareHdmaLineStates();
		void advanceGsu(u32 cpuCycles);
		void loadJoypad(u16 pad, u16 pad2 = 0);
		void setAutoJoypadSerialState();
		void syncApu(u32 mainCpuCycles);
		// H/V timer IRQ support ($4200 bits 5-4, $4207-$420B, $4211).
		void rebaseHvIrq();
		bool deliverPendingIrq();
		u32 nextHvEventCycle() const;

		SnesRom rom_;
		SnesBus bus_;
		SnesPpu ppu_;
		SnesCx4 cx4_;
		SnesDsp1 dsp1_;
		SnesGsu gsu_;
		bool superFxEnabled_ = false;
		bool dsp1Enabled_ = false;
		AudioMixer audioMixer_;
		SnesApu apu_;
		SnesCpuState cpu_;
		SnesJit jit_;
		SnesFramebuffer framebuffer_;
		u32 frameApuMainCycles_ = 0;
		double apuCycleAccumulator_ = 0.0;
		u32 lastAudioSamples_ = 0;
		bool useJit_ = true;
		bool applySfa2Patches_ = false;
		bool sfa2PatchesActive_ = false;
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
		u8 htime_[2] {};
		u8 vtime_[2] {};
		bool timeupFlag_ = false;
		bool hvHasLastEvent_ = false;
		u32 hvLastEventCycle_ = 0;
		u8 hdmaen_ = 0;
		u8 memsel_ = 0;
		u8 dmaRegs_[8][16] {};
		u32 wmAddr_ = 0;
		u16 pad_ = 0;
		u16 pad2_ = 0;
		u8 joyRegs_[8] {};
		u16 serialData_[2] {};
		u8 serialIdx_[2] {};
		bool serialLatch_ = false;
		// Per-scanline PPU register snapshots produced by HDMA for the current
		// frame. Reused every frame (no per-frame allocation).
		SnesPpuRegSnapshot hdmaLineStates_[SnesFramebuffer::kHeight] {};
		// Per-scanline CGRAM and OAM snapshots after visible-period CPU/DMA
		// memory writes and HDMA CGRAM updates (resized once).
		std::vector<u16> hdmaLineCgram_;
		std::vector<u8> hdmaLineOam_;
		// PPU memory snapshots for the visible frame, captured after the last
		// visible scanline's active pixels and before its HBlank. Midway titles
		// (UMK3's menu icon, mode selector and character-select preview) start
		// the next frame's OAM DMA during that final HBlank, before VBlank uploads
		// the matching VRAM/CGRAM; rendering with end-of-visible memory paired
		// that next-frame OAM with the current frame's tile data. Writes in that
		// HBlank and VBlank stay in the live PPU state for the next frame.
		std::vector<u8> renderVram_, visibleEndVram_;
		std::vector<u16> renderCgram_, visibleEndCgram_;
		std::vector<u8> renderOam_, visibleEndOam_;
		SnesPpuMemoryPortState frameBaseMemPort_ {};
		SnesPpuMemoryPortState visibleEndMemPort_ {};
		// Visible-frame rendering base (state after the previous VBlank/NMI) and
		// CPU PPU-register writes made during the visible period. The renderer
		// replays these per scanline together with HDMA so raster splits, forced
		// blank windows and mid-frame register writes appear on the right rows.
		struct PpuRegWrite {
			u32 cycle = 0;
			u8 reg = 0;
			u8 value = 0;
		};
		SnesPpuRegSnapshot frameBaseRegs_ {};
		std::vector<PpuRegWrite> framePpuWrites_;
		// HDMA channel setup/enable captured at frame start (end of previous
		// VBlank). Games commonly disable HDMA for the visible period and
		// re-enable it during VBlank, so the live $420C/$43xx state sampled after
		// the visible CPU slice would otherwise lose the whole frame's HDMA.
		// Register writes made during the visible period are replayed by cycle.
		struct DmaRegWrite {
			u32 cycle = 0;
			u16 off = 0;
			u8 value = 0;
		};
		u8 frameBaseHdmaen_ = 0;
		u8 frameBaseDmaRegs_[8][16] {};
		std::vector<DmaRegWrite> frameDmaWrites_;
		// CPU/DMA writes to the stateful PPU memory ports ($2100 force-blank
		// clear, $2102/$2103 OAMADDR, $2104 OAMDATA, $2121 CGADD, $2122 CGDATA)
		// made during the visible period; replayed per scanline so bottom-border
		// sprite/palette uploads do not re-render earlier visible rows.
		struct MemoryPortWrite {
			u32 cycle = 0;
			u8 reg = 0;
			u8 value = 0;
		};
		std::vector<MemoryPortWrite> frameMemoryPortWrites_;
		u64 frames_ = 0;
		u64 totalCycles_ = 0;
	};

} // namespace RetroRecomp::snes
