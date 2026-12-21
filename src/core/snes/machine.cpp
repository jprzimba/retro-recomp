#include "core/snes/machine.h"
#include "core/snes/cpu/interp.h"
#include "core/snes/patches.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <cmath>

namespace RetroRecomp::snes {

	namespace {
		// Registers represented by SnesPpuRegSnapshot (excludes OAM/VRAM/CGRAM
		// storage ports, whose memories are global rather than per-scanline).
		bool isSnapshotPpuReg(u8 reg) {
			return reg <= 0x01 || (reg >= 0x05 && reg <= 0x14) || (reg >= 0x1A && reg <= 0x20) || (reg >= 0x23 && reg <= 0x33);
		}
	}

	SnesMachine::SnesMachine() {
		gsu_.attach(&bus_);
		reset();
	}

	bool SnesMachine::loadRom(const SnesRom &rom) {
		rom_ = rom;
		pal_ = rom_.info.pal;
		sfa2PatchesActive_ = applySfa2Patches_ && applySfa2Patches(rom_);
		const u8 cartType = rom_.info.cartType;
		const bool superFx = rom_.info.mapMode == SnesMapMode::LoRom && (cartType == 0x13 || cartType == 0x14 || cartType == 0x15 || cartType == 0x1A);
		superFxEnabled_ = superFx;
		const bool dsp1 = (rom_.info.mapMode == SnesMapMode::LoRom || rom_.info.mapMode == SnesMapMode::HiRom || rom_.info.mapMode == SnesMapMode::ExHiRom) && (cartType == 0x03 || cartType == 0x05);
		dsp1Enabled_ = dsp1;
		if (!bus_.load(rom_)) {
			bus_.setCx4(nullptr);
			bus_.setSuperFx(false);
			bus_.setDsp1(nullptr);
			sfa2PatchesActive_ = false;
			return false;
		}
		// Cartridge type $F3 is Capcom's Cx4 (Mega Man X2/X3).
		bus_.setCx4(rom.info.cartType == 0xF3 && rom.info.mapMode == SnesMapMode::LoRom ? &cx4_ : nullptr);
		// Super FX cartridge types $13/$14/$15/$1A; $15 is the GSU-2 used by
		// Super Mario World 2: Yoshi's Island.
		bus_.setSuperFx(superFx, cartType == 0x15 || cartType == 0x1A);
		// DSP-1 cartridge type $03/$05 baseline (Super Mario Kart). HiROM uses
		// the $7000 I/O boundary; LoROM uses $C000 (<=1 MiB) or $4000 (>1 MiB).
		if (dsp1) {
			u16 boundary = 0xC000;
			if (rom_.info.mapMode == SnesMapMode::HiRom) {
				boundary = 0x7000;
			} else if (rom_.size() > 0x100000u) {
				boundary = 0x4000;
			}
			dsp1_.configure(boundary);
		}
		bus_.setDsp1(dsp1 ? &dsp1_ : nullptr);
		bus_.setIo(this);
		reset();
		return true;
	}

	bool SnesMachine::loadRomData(std::vector<u8> rawImage, bool hiRom, u32 sramSize, bool pal) {
		rom_ = SnesRom {};
		pal_ = pal;
		sfa2PatchesActive_ = false;
		superFxEnabled_ = false;
		dsp1Enabled_ = false;
		rom_.data = rawImage;
		rom_.sha256 = "";
		rom_.info.mapMode = hiRom ? SnesMapMode::HiRom : SnesMapMode::LoRom;
		rom_.info.valid = true;
		if (!bus_.loadRaw(std::move(rawImage), hiRom, sramSize)) {
			bus_.setCx4(nullptr);
			bus_.setSuperFx(false);
			bus_.setDsp1(nullptr);
			return false;
		}
		bus_.setCx4(nullptr);
		bus_.setSuperFx(false);
		bus_.setDsp1(nullptr);
		bus_.setIo(this);
		reset();
		return true;
	}

	void SnesMachine::reset() {
		ppu_.reset();
		ppu_.setPal(pal_);
		cx4_.reset();
		dsp1_.reset();
		gsu_.reset();
		bus_.sdd1().reset();
		audioMixer_.reset();
		apu_.setAudioMixer(&audioMixer_);
		apu_.reset();
		if (!bus_.wram().empty()) {
			std::fill(bus_.wram().begin(), bus_.wram().end(), static_cast<u8>(0));
		}
		// Battery SRAM persists across soft resets; it is only cleared when a
		// new ROM mapping is loaded (SnesBus::load/loadRaw).
		cpu_ = SnesCpuState {};
		jit_.reset();
		jit_.init(&bus_, &cpu_);
		snesCpuReset(cpu_, bus_);
		nmitimen_ = 0;
		wrio_ = 0xFF;
		vblankFlag_ = false;
		nmiFlag_ = false;
		mpyA_ = mpyB_ = 0xFF;
		mpyResult_ = 0;
		dividend_ = 0;
		divisor_ = 0xFF;
		quotient_ = 0;
		remResult_ = 0;
		std::memset(htime_, 0, sizeof htime_);
		std::memset(vtime_, 0, sizeof vtime_);
		timeupFlag_ = false;
		hvHasLastEvent_ = false;
		hvLastEventCycle_ = 0;
		framePpuWrites_.clear();
		framePpuWrites_.reserve(4096);
		frameDmaWrites_.clear();
		frameDmaWrites_.reserve(256);
		frameMemoryPortWrites_.clear();
		frameMemoryPortWrites_.reserve(4096);
		ppu_.saveRegSnapshot(frameBaseRegs_);
		hdmaen_ = 0;
		memsel_ = 0;
		std::memset(dmaRegs_, 0xFF, sizeof dmaRegs_);
		wmAddr_ = 0;
		pad_ = 0;
		pad2_ = 0;
		std::memset(joyRegs_, 0, sizeof joyRegs_);
		std::memset(serialData_, 0, sizeof serialData_);
		std::memset(serialIdx_, 0, sizeof serialIdx_);
		serialLatch_ = false;
		for (auto &line : hdmaLineStates_) {
			line = SnesPpuRegSnapshot {};
		}
		frames_ = 0;
		totalCycles_ = 0;
		frameApuMainCycles_ = 0;
		apuCycleAccumulator_ = 0.0;
		lastAudioSamples_ = 0;
		std::fill(framebuffer_.pixels.begin(), framebuffer_.pixels.end(), 0xFF000000u);
	}

	void SnesMachine::setAutoJoypadSerialState() {
		// Hardware/Snes9x auto-joypad shifts the controller registers to bit
		// 16, so a manual $4016/$4017 read returns bit0=1 until software
		// strobes the latch high. Super Mario All-Stars reads $4016/$4017 once
		// at game start to pick which auto-joypad half belongs to each player;
		// without the auto-joypad position it mis-assigns player 1 to JOY2 and
		// gameplay controls never reach the game engines.
		serialIdx_[0] = 16;
		serialIdx_[1] = 16;
	}

	void SnesMachine::loadJoypad(u16 pad, u16 pad2) {
		pad_ = pad;
		pad2_ = pad2;
		if (nmitimen_ & 0x01) {
			// Hardware auto-joypad layout (verified against the Snes9x 1.63
			// libretro core with a synthetic ROM): $4218 low byte carries
			// A/X/L/R in bits 7..4 with bits 3..0 zero; $4219 high byte carries
			// B/Y/Select/Start and Up/Down/Left/Right in bits 7..0. Idle reads
			// 0x0000. This is the little-endian 16-bit kSnesPad* mask word.
			joyRegs_[0] = static_cast<u8>(pad & 0xFF);
			joyRegs_[1] = static_cast<u8>(pad >> 8);
			joyRegs_[2] = static_cast<u8>(pad2 & 0xFF);
			joyRegs_[3] = static_cast<u8>(pad2 >> 8);
			setAutoJoypadSerialState();
		}
		for (int i = 4; i < 8; ++i) {
			joyRegs_[i] = 0;
		}
	}

	namespace {
		constexpr u32 kNoHvEvent = 0xFFFFFFFFu;
	}

	// CPU H/V timer comparator ($4207-$420A, $4200 bits 5-4). The machine's
	// frame is a fixed CPU-cycle budget; we map that budget onto the PPU's
	// scanlines/dots so V-IRQ at V=vtime/H=0 and H/V-IRQ fire at the matching
	// point of each frame. The rare mid-frame register update is rebased against
	// the current cycle so enabling an IRQ never replays past scanlines.
	void SnesMachine::rebaseHvIrq() {
		const u32 mode = (nmitimen_ >> 4) & 3u;
		if (mode == 0) {
			hvHasLastEvent_ = false;
			hvLastEventCycle_ = 0;
			return;
		}
		const u32 frameCycles = pal_ ? kSnesPalFrameCpuCycles : kSnesFrameCpuCycles;
		const u32 totalLines = pal_ ? 312u : 262u;
		const double lineCycles = static_cast<double>(frameCycles) / static_cast<double>(totalLines);
		const u32 htime = static_cast<u32>(htime_[0]) | ((static_cast<u32>(htime_[1]) & 1u) << 8);
		const u32 vtime = static_cast<u32>(vtime_[0]) | ((static_cast<u32>(vtime_[1]) & 1u) << 8);
		auto eventCycle = [&](u32 line, u32 h) -> u32 {
			const double t = static_cast<double>(line) * lineCycles + static_cast<double>(h) * lineCycles / 341.0;
			if (t >= static_cast<double>(frameCycles)) {
				return kNoHvEvent;
			}
			return static_cast<u32>(std::ceil(t - 1e-9));
		};
		bool found = false;
		u32 best = 0;
		if (mode == 1) {
			for (u32 line = 0; line < totalLines; ++line) {
				const u32 e = eventCycle(line, htime);
				if (e != kNoHvEvent && e <= cpu_.cycles && (!found || e > best)) {
					found = true;
					best = e;
				}
			}
		} else if (vtime < totalLines) {
			const u32 e = eventCycle(vtime, mode == 2 ? 0u : htime);
			if (e != kNoHvEvent && e <= cpu_.cycles) {
				found = true;
				best = e;
			}
		}
		hvHasLastEvent_ = found;
		hvLastEventCycle_ = best;
	}

	u32 SnesMachine::nextHvEventCycle() const {
		const u32 mode = (nmitimen_ >> 4) & 3u;
		if (mode == 0) {
			return kNoHvEvent;
		}
		const u32 frameCycles = pal_ ? kSnesPalFrameCpuCycles : kSnesFrameCpuCycles;
		const u32 totalLines = pal_ ? 312u : 262u;
		const double lineCycles = static_cast<double>(frameCycles) / static_cast<double>(totalLines);
		const u32 htime = static_cast<u32>(htime_[0]) | ((static_cast<u32>(htime_[1]) & 1u) << 8);
		const u32 vtime = static_cast<u32>(vtime_[0]) | ((static_cast<u32>(vtime_[1]) & 1u) << 8);
		auto eventCycle = [&](u32 line, u32 h) -> u32 {
			const double t = static_cast<double>(line) * lineCycles + static_cast<double>(h) * lineCycles / 341.0;
			if (t >= static_cast<double>(frameCycles)) {
				return kNoHvEvent;
			}
			return static_cast<u32>(std::ceil(t - 1e-9));
		};
		auto isNext = [&](u32 e) { return e != kNoHvEvent && (!hvHasLastEvent_ || e > hvLastEventCycle_); };
		if (mode == 1) {
			for (u32 line = 0; line < totalLines; ++line) {
				const u32 e = eventCycle(line, htime);
				if (isNext(e)) {
					return e;
				}
			}
			return kNoHvEvent;
		}
		if (vtime >= totalLines) {
			return kNoHvEvent;
		}
		const u32 e = eventCycle(vtime, mode == 2 ? 0u : htime);
		return isNext(e) ? e : kNoHvEvent;
	}

	bool SnesMachine::deliverPendingIrq() {
		const bool timerPending = timeupFlag_ && (((nmitimen_ >> 4) & 3u) != 0);
		const bool gsuPending = superFxEnabled_ && gsu_.irqPending();
		if (!timerPending && !gsuPending) {
			return false;
		}
		if (cpu_.stopped) {
			return false;
		}
		// WAI wakes on the interrupt request even if the I flag masks the vector.
		if (cpu_.waiting) {
			cpu_.waiting = 0;
		}
		const bool taken = snesCpuIrq(cpu_, bus_);
		return taken;
	}

	void SnesMachine::advanceGsu(u32 cpuCycles) {
		if (superFxEnabled_ && cpuCycles != 0) {
			// SNES master clock is six 65C816 CPU cycles; GSU costs are in
			// master clocks (matching Snes9x's per-scanline master budget).
			gsu_.runBudget(cpuCycles * 6u);
		}
	}

	void SnesMachine::runCpuTo(u32 targetCycles) {
		for (;;) {
			if (cpu_.stopped) {
				return;
			}
			if (deliverPendingIrq()) {
				continue;
			}
			const u32 next = nextHvEventCycle();
			if (next != kNoHvEvent && next <= cpu_.cycles) {
				hvHasLastEvent_ = true;
				hvLastEventCycle_ = next;
				timeupFlag_ = true;
				(void)deliverPendingIrq();
				continue;
			}
			if (!cpu_.waiting && cpu_.cycles >= targetCycles) {
				return;
			}
			if (cpu_.waiting) {
				if (superFxEnabled_ && gsu_.running()) {
					u32 wake = targetCycles;
					if (next != kNoHvEvent && next < wake) {
						wake = next;
					}
					if (wake <= cpu_.cycles) {
						if (targetCycles <= cpu_.cycles) {
							return;
						}
						cpu_.cycles = wake;
						continue;
					}
					const u32 step = std::min<u32>(wake - cpu_.cycles, 228u);
					cpu_.cycles += step;
					advanceGsu(step);
					continue;
				}
				if (next != kNoHvEvent && next <= targetCycles) {
					advanceGsu(next > cpu_.cycles ? next - cpu_.cycles : 0);
					cpu_.cycles = next;
					continue;
				}
				advanceGsu(targetCycles > cpu_.cycles ? targetCycles - cpu_.cycles : 0);
				cpu_.cycles = targetCycles;
				return;
			}
			u32 limit = targetCycles;
			if (next != kNoHvEvent && next < limit) {
				limit = next;
			}
			// Bound a JIT slice to one scanline so an H/V timer enabled in the
			// middle of a slice is observed at its real scanline (not only after
			// the whole visible period). Also prevents missing a timer whose
			// write happened after nextHvEventCycle() was sampled.
			const u32 frameCyclesForLines = pal_ ? kSnesPalFrameCpuCycles : kSnesFrameCpuCycles;
			const double lineCycles = static_cast<double>(frameCyclesForLines) / static_cast<double>(pal_ ? 312u : 262u);
			const double curLine = static_cast<double>(cpu_.cycles) / lineCycles;
			u32 lineEnd = static_cast<u32>(std::ceil((std::floor(curLine) + 1.0) * lineCycles));
			if (lineEnd <= cpu_.cycles) {
				lineEnd = cpu_.cycles + 1;
			}
			if (lineEnd < limit) {
				limit = lineEnd;
			}
			if (limit <= cpu_.cycles) {
				if (next == kNoHvEvent) {
					advanceGsu(targetCycles > cpu_.cycles ? targetCycles - cpu_.cycles : 0);
					cpu_.cycles = targetCycles;
					return;
				}
				advanceGsu(next > cpu_.cycles ? next - cpu_.cycles : 0);
				cpu_.cycles = next;
				continue;
			}
			const u32 sliceStart = cpu_.cycles;
			if (useJit_) {
				jit_.run(limit);
			} else {
				while (!cpu_.waiting && !cpu_.stopped && cpu_.cycles < limit) {
					const SnesStepResult r = snesCpuStep(cpu_);
					if (!r.ok) {
						cpu_.stopped = 1;
						break;
					}
				}
			}
			advanceGsu(cpu_.cycles > sliceStart ? cpu_.cycles - sliceStart : 0);
			if (cpu_.stopped) {
				return;
			}
			if (next != kNoHvEvent && cpu_.cycles >= next) {
				continue;
			}
			if (cpu_.waiting) {
				continue;
			}
			if (cpu_.cycles >= targetCycles) {
				return;
			}
		}
	}

	void SnesMachine::runDma(u8 mask) {
		static const int kUnitBytes[8] = { 1, 2, 2, 4, 4, 4, 2, 4 };
		static const u8 kPattern[8][4] = {
			{ 0, 0, 0, 0 },
			{ 0, 1, 0, 0 },
			{ 0, 0, 0, 0 },
			{ 0, 0, 1, 1 },
			{ 0, 1, 2, 3 },
			{ 0, 1, 0, 1 },
			{ 0, 0, 0, 0 },
			{ 0, 0, 1, 1 },
		};
		for (int ch = 0; ch < 8; ++ch) {
			if (!(mask & (1u << ch))) {
				continue;
			}
			const u8 ctrl = dmaRegs_[ch][0];
			const u8 bbad = dmaRegs_[ch][1];
			// A1T is a 16-bit offset inside the fixed A1B bank: the A-bus
			// address wraps within the 64 KiB bank instead of carrying into
			// A1B. F-Zero's title upload DMAs $0C:FF40..$0C:FFFF with a length
			// ending exactly at $10000; carrying into A1B changed the bank
			// register to $0D and made every following OBJ tile upload read
			// 32 KiB too far in ROM (garbled title sprites).
			const u8 bank = dmaRegs_[ch][4];
			u32 offset = static_cast<u32>(dmaRegs_[ch][2]) | (static_cast<u32>(dmaRegs_[ch][3]) << 8);
			u32 addr = (static_cast<u32>(bank) << 16) | offset;
			u32 remaining = static_cast<u32>(dmaRegs_[ch][5]) | (static_cast<u32>(dmaRegs_[ch][6]) << 8);
			if (remaining == 0) {
				remaining = 0x10000;
			}
			const u32 dmaBytes = remaining;
			const int mode = ctrl & 7;
			const int unit = kUnitBytes[mode];
			const int step = (ctrl >> 3) & 3; // 0 increment, 2 decrement, 1/3 fixed
			const bool toCpu = (ctrl & 0x80) != 0; // DMAP bit7: B-bus -> CPU memory
			if (toCpu) {
				// Reverse DMA (e.g. Chrono Trigger's Dma_ZeroFill reads MPYL at
				// $2134 and writes the bytes into WRAM): A1T is the CPU memory
				// destination and BBAD is the B-bus source.
				while (remaining > 0) {
					for (int j = 0; j < unit && remaining > 0; ++j) {
						const u8 bbus = static_cast<u8>((bbad + kPattern[mode][j]) & 0xFF);
						const u8 value = bus_.read(0x2100u | bbus);
						bus_.write(addr, value);
						if (step == 0) {
							offset = (offset + 1) & 0xFFFF;
						} else if (step == 2) {
							offset = (offset - 1) & 0xFFFF;
						}
						addr = (static_cast<u32>(bank) << 16) | offset;
						--remaining;
					}
				}
			} else {
				while (remaining > 0) {
					for (int j = 0; j < unit && remaining > 0; ++j) {
						const u8 value = bus_.read(addr);
						const u8 bbus = static_cast<u8>((bbad + kPattern[mode][j]) & 0xFF);
						write(0x2100u | bbus, value);
						if (step == 0) {
							offset = (offset + 1) & 0xFFFF;
						} else if (step == 2) {
							offset = (offset - 1) & 0xFFFF;
						}
						addr = (static_cast<u32>(bank) << 16) | offset;
						--remaining;
					}
				}
			}
			dmaRegs_[ch][2] = static_cast<u8>(offset & 0xFF);
			dmaRegs_[ch][3] = static_cast<u8>((offset >> 8) & 0xFF);
			dmaRegs_[ch][4] = bank;
			dmaRegs_[ch][5] = static_cast<u8>(remaining & 0xFF);
			dmaRegs_[ch][6] = static_cast<u8>((remaining >> 8) & 0xFF);
			// DMA halts the CPU while the bus transfers one byte per 8 master
			// clocks (8/6 = 4/3 CPU cycles per byte). F-Zero's per-frame
			// OAM/VRAM DMA is large enough that skipping this stall shifted its
			// raster IRQ handlers earlier, desynchronising camera scrolling.
			const u32 stall = (dmaBytes * 4u + 2u) / 3u;
			cpu_.cycles += stall;
			cpu_.totalCycles += stall;
		}
	}

	void SnesMachine::setSoundVolumes(int musicPercent, int sfxPercent) {
		apu_.setMusicVolume(musicPercent);
		apu_.setSfxVolume(sfxPercent);
	}

	void SnesMachine::syncApu(u32 mainCpuCycles) {
		if (mainCpuCycles <= frameApuMainCycles_) {
			return;
		}
		const u32 delta = mainCpuCycles - frameApuMainCycles_;
		frameApuMainCycles_ = mainCpuCycles;
		// SNES SPC700 CPU cycle is 1.024 MHz (2.048 MHz / 2); the 65C816 core
		// runs at ~3.579545 MHz. 32 SPC cycles produce one 32 kHz DSP sample.
		constexpr double kSpcCpuHz = 1024000.0;
		const double mainCpuHz = pal_ ? 3546895.0 : 3579545.0;
		apuCycleAccumulator_ += static_cast<double>(delta) * (kSpcCpuHz / mainCpuHz);
		const u32 spcCycles = static_cast<u32>(apuCycleAccumulator_);
		if (spcCycles == 0) {
			return;
		}
		apuCycleAccumulator_ -= static_cast<double>(spcCycles);
		apu_.runSpcCycles(spcCycles);
	}

	void SnesMachine::runFrame(u16 joypad, u16 joypad2) {
		loadJoypad(joypad, joypad2);
		cpu_.cycles = 0;
		hvHasLastEvent_ = false;
		hvLastEventCycle_ = 0;
		framePpuWrites_.clear();
		frameDmaWrites_.clear();
		frameMemoryPortWrites_.clear();
		ppu_.saveRegSnapshot(frameBaseRegs_);
		frameBaseHdmaen_ = hdmaen_;
		std::memcpy(frameBaseDmaRegs_, dmaRegs_, sizeof dmaRegs_);
		if (renderVram_.size() != ppu_.vram().size()) {
			renderVram_.resize(ppu_.vram().size());
			visibleEndVram_.resize(ppu_.vram().size());
			renderCgram_.resize(ppu_.cgram().size());
			visibleEndCgram_.resize(ppu_.cgram().size());
			renderOam_.resize(ppu_.oam().size());
			visibleEndOam_.resize(ppu_.oam().size());
		}
		// Frame-start CGRAM/OAM and memory-port latches are the base for this
		// frame's scanout; visible-period writes are replayed per scanline by
		// prepareHdmaLineStates so bottom-border OAM/palette uploads (Street
		// Fighter) do not retroactively replace earlier rows.
		frameBaseMemPort_ = ppu_.saveMemoryPortState();
		std::memcpy(renderCgram_.data(), ppu_.cgram().data(), renderCgram_.size() * sizeof(u16));
		std::memcpy(renderOam_.data(), ppu_.oam().data(), renderOam_.size());
		frameApuMainCycles_ = 0;
		// Visible display period: the game prepares the current frame right
		// after the previous NMI (HDMA tables, palettes, scrolls) and then idles.
		// Render before VBlank/NMI so the framebuffer reflects the state that the
		// PPU scanned out instead of an in-progress next-frame update.
		const u32 visibleCycles = pal_ ? kSnesPalVisibleCpuCycles : kSnesVisibleCpuCycles;
		const u32 frameCycles = pal_ ? kSnesPalFrameCpuCycles : kSnesFrameCpuCycles;
		const u32 totalLines = pal_ ? 312u : 262u;
		// End of the active pixels of the last rendered row (V=224).
		const u32 activeEndCycles = static_cast<u32>((static_cast<u64>(SnesFramebuffer::kHeight) * frameCycles) / totalLines);
		runCpuTo(activeEndCycles);
		std::memcpy(renderVram_.data(), ppu_.vram().data(), renderVram_.size());
		runCpuTo(visibleCycles);
		std::memcpy(visibleEndVram_.data(), ppu_.vram().data(), visibleEndVram_.size());
		std::memcpy(visibleEndCgram_.data(), ppu_.cgram().data(), visibleEndCgram_.size() * sizeof(u16));
		std::memcpy(visibleEndOam_.data(), ppu_.oam().data(), visibleEndOam_.size());
		visibleEndMemPort_ = ppu_.saveMemoryPortState();
		std::memcpy(ppu_.vram().data(), renderVram_.data(), renderVram_.size());
		std::memcpy(ppu_.cgram().data(), renderCgram_.data(), renderCgram_.size() * sizeof(u16));
		std::memcpy(ppu_.oam().data(), renderOam_.data(), renderOam_.size());
		ppu_.restoreMemoryPortState(frameBaseMemPort_);
		ppu_.setVBlank(false);
		prepareHdmaLineStates();
		if (hdmaLineCgram_.size() < static_cast<size_t>(SnesFramebuffer::kHeight) * 256) {
			hdmaLineCgram_.resize(static_cast<size_t>(SnesFramebuffer::kHeight) * 256, 0);
		}
		if (hdmaLineOam_.size() < static_cast<size_t>(SnesFramebuffer::kHeight) * 544) {
			hdmaLineOam_.resize(static_cast<size_t>(SnesFramebuffer::kHeight) * 544, 0);
		}
		ppu_.render(framebuffer_, hdmaLineStates_, hdmaLineCgram_.data(), hdmaLineOam_.data());
		std::memcpy(ppu_.vram().data(), visibleEndVram_.data(), visibleEndVram_.size());
		std::memcpy(ppu_.cgram().data(), visibleEndCgram_.data(), visibleEndCgram_.size() * sizeof(u16));
		std::memcpy(ppu_.oam().data(), visibleEndOam_.data(), visibleEndOam_.size());
		ppu_.restoreMemoryPortState(visibleEndMemPort_);

		// VBlank / NMI for the following frame.
		ppu_.setVBlank(true);
		vblankFlag_ = true;
		if (cpu_.waiting) {
			cpu_.cycles = visibleCycles;
		}
		if (nmitimen_ & 0x80) {
			nmiFlag_ = true;
			if (!cpu_.stopped) {
				// Hardware asserts the VBlank NMI a few master clocks after the
				// RDNMI ($4210) flag becomes readable, so the instruction in
				// flight can observe bit7 set before the NMI vector is taken.
				// That ordering matters for games whose NMI handler
				// acknowledges $4210 while the main thread polls it for VBlank
				// (Street Fighter Alpha 2's WaitVBlank otherwise spins forever
				// because the handler clears the flag first).
				if (!cpu_.waiting) {
					runCpuTo(cpu_.cycles + 4);
				}
				if (!cpu_.stopped) {
					snesCpuNmi(cpu_, bus_);
				}
			}
		}
		runCpuTo(frameCycles);
		const u32 apuTarget = cpu_.cycles > frameCycles ? cpu_.cycles : frameCycles;
		const u64 framesBefore = apu_.audioFrames();
		syncApu(apuTarget);
		lastAudioSamples_ = static_cast<u32>(apu_.audioFrames() - framesBefore);
		ppu_.setVBlank(false);
		// RDNMI/VBlank flags auto-clear at V=0 (end of VBlank).
		vblankFlag_ = false;
		nmiFlag_ = false;
		++frames_;
		totalCycles_ += cpu_.cycles;
	}

	void SnesMachine::prepareHdmaLineStates() {
		// HDMA is evaluated per visible scanline. Snapshot the register file once
		// as the base, replay each enabled channel's transfers for every line into
		// the real PPU registers (so write-twice scroll latches behave normally),
		// snapshot the line, then restore the base state. VRAM/OAM storage ports
		// are excluded because those memories are not part of the per-line register
		// snapshot; CGRAM data writes are replayed and snapshotted per line below
		// (Mortal Kombat II's HDMA-animated portrait palettes).
		//
		// Per-channel state follows the hardware/Snes9x model: channels enabled at
		// frame start (or by setup writes in the first scanline) are initialized
		// from their $43x2/$43x3 start address, while channels disabled at that
		// point keep the current table cursor/NTRL state written by the CPU. A
		// later $420C write can enable such a channel mid-frame: it resumes from the
		// preloaded $43x8/$43x9 (A2A) cursor and $43xA (NTRL) line counter without
		// re-reading the first header. Street Fighter II (Fight Again) preloads
		// A2A/NTRL during VBlank with HDMA disabled, enables channels 1-4 during
		// forced blank just before the visible band and disables them after it.
		SnesPpuRegSnapshot live {};
		ppu_.saveRegSnapshot(live);
		ppu_.restoreRegSnapshot(frameBaseRegs_);
		const u32 frameCycles = pal_ ? kSnesPalFrameCpuCycles : kSnesFrameCpuCycles;
		const u32 totalLines = pal_ ? 312u : 262u;
		size_t nextWrite = 0;
		struct Channel {
			bool indirect = false;
			bool repeatPause = true; // true: transfer once then pause for count-1 lines
			int mode = 0;
			int unit = 1;
			int lineCount = 0;
			bool doTransfer = false;
			u8 bbad = 0;
			u8 tableBank = 0;
			u16 tableAddr = 0;
			u8 dataBankFixed = 0;
			u8 dataBank = 0;
			u16 dataAddr = 0;
		};
		static const int kUnit[8] = { 1, 2, 2, 4, 4, 4, 2, 4 };
		static const u8 kPattern[8][4] = {
			{ 0, 0, 0, 0 },
			{ 0, 1, 0, 0 },
			{ 0, 0, 0, 0 },
			{ 0, 0, 1, 1 },
			{ 0, 1, 2, 3 },
			{ 0, 1, 0, 1 },
			{ 0, 0, 0, 0 },
			{ 0, 0, 1, 1 },
		};
		u8 hdmaen = frameBaseHdmaen_;
		u8 endedMask = 0;
		u8 dmaRegs[8][16];
		std::memcpy(dmaRegs, frameBaseDmaRegs_, sizeof dmaRegs);
		size_t nextDmaWrite = 0;
		Channel channels[8] {};
		// DMA/HDMA control writes during PPU line V=y take effect at that
		// line's HBlank, so they are available when building snapshot row y
		// (output row y samples PPU V=y+1). CPU PPU register writes on line
		// V=y+1 affect the pixels of that same output row, so their replay
		// boundary is one line later.
		auto rowEndCycle = [&](int y) -> u32 {
			return static_cast<u32>((static_cast<u64>(y + 1) * frameCycles) / totalLines);
		};
		// HDMA transfers happen at H-counter ~1106 (dot ~276) of each scanline,
		// near the start of HBlank, before the CPU continues writing later in
		// HBlank. A $420C/DMA-register write after that point applies to the
		// next scanline's HDMA transfer, not the current one (Yoshi's Island
		// enables HDMA late in line V=12, expecting its table's first entry on
		// output row 14 rather than row 13).
		const u32 hdmaStartOffset = static_cast<u32>((static_cast<u64>(frameCycles) * 1106u) / (1364u * totalLines));
		auto hdmaStartCycle = [&](int y) -> u32 {
			return static_cast<u32>((static_cast<u64>(y) * frameCycles) / totalLines) + hdmaStartOffset;
		};
		// HBlank starts around dot 274 of 341. A CPU register write during the
		// active portion of line V affects that line's pixels; a write in
		// HBlank of line V takes effect on line V+1. Output row y samples line
		// V=y+1, so its register snapshot spans the interval from HBlank of
		// line y to HBlank of line y+1.
		const u32 hblankOffset = static_cast<u32>((static_cast<u64>(frameCycles) * 274u) / (341u * totalLines));
		auto cpuWriteEndCycle = [&](int y) -> u32 {
			return static_cast<u32>((static_cast<u64>(y + 1) * frameCycles) / totalLines) + hblankOffset;
		};
		auto configureChannel = [&](int ch, bool startOfFrame) {
			Channel &c = channels[ch];
			const u8 ctrl = dmaRegs[ch][0];
			c.bbad = dmaRegs[ch][1];
			c.indirect = (ctrl & 0x40) != 0;
			c.mode = ctrl & 7;
			c.unit = kUnit[c.mode];
			c.tableBank = dmaRegs[ch][4];
			c.dataBankFixed = dmaRegs[ch][7];
			c.dataBank = c.indirect ? c.dataBankFixed : c.tableBank;
			c.doTransfer = false;
			if (startOfFrame) {
				c.tableAddr = static_cast<u16>(dmaRegs[ch][2] | (dmaRegs[ch][3] << 8));
			} else {
				// A channel that was disabled at frame start keeps the
				// CPU-written A2A cursor and NTRL line counter until $420C
				// enables it mid-frame.
				c.tableAddr = static_cast<u16>(dmaRegs[ch][8] | (dmaRegs[ch][9] << 8));
				c.dataAddr = static_cast<u16>(dmaRegs[ch][5] | (dmaRegs[ch][6] << 8));
				const u8 nltr = dmaRegs[ch][0x0A];
				if (nltr & 0x7F) {
					c.lineCount = nltr & 0x7F;
					c.repeatPause = (nltr & 0x80) == 0;
				} else {
					c.lineCount = 128;
					c.repeatPause = (nltr & 0x80) != 0;
				}
			}
		};
		auto readLineCount = [&](Channel &c) -> bool {
			const u8 hdr = bus_.read((static_cast<u32>(c.tableBank) << 16) | c.tableAddr);
			++c.tableAddr;
			if (hdr == 0) {
				// 00h terminates this channel until the next frame.
				c.repeatPause = false;
				c.lineCount = 128;
				c.doTransfer = false;
				return false;
			}
			// HDMA header: 01h..80h transfers one unit on the first line then
			// pauses for count-1 lines; 81h..FFh repeats one unit per line for
			// count lines. 80h is non-repeat 128, not repeat 128 (Contra III's
			// title keeps BGMODE/TM constant for 128 rows).
			if (hdr == 0x80) {
				c.repeatPause = true;
				c.lineCount = 128;
			} else {
				c.repeatPause = (hdr & 0x80) == 0;
				c.lineCount = hdr & 0x7F;
			}
			c.doTransfer = true;
			if (c.indirect) {
				const u8 lo = bus_.read((static_cast<u32>(c.tableBank) << 16) | c.tableAddr);
				++c.tableAddr;
				const u8 hi = bus_.read((static_cast<u32>(c.tableBank) << 16) | c.tableAddr);
				++c.tableAddr;
				c.dataAddr = static_cast<u16>(lo | (hi << 8));
				c.dataBank = c.dataBankFixed;
			} else {
				c.dataAddr = c.tableAddr;
				c.dataBank = c.tableBank;
			}
			return true;
		};
		const auto updateChannelFromWrite = [&](int ch, int reg, u8 value) {
			Channel &c = channels[ch];
			switch (reg) {
				case 0x0:
					c.indirect = (value & 0x40) != 0;
					c.mode = value & 7;
					c.unit = kUnit[c.mode];
					c.dataBank = c.indirect ? c.dataBankFixed : c.tableBank;
					break;
				case 0x1:
					c.bbad = value;
					break;
				case 0x4:
					c.tableBank = value;
					if (!c.indirect) {
						c.dataBank = value;
					}
					break;
				case 0x5:
					c.dataAddr = static_cast<u16>((c.dataAddr & 0xFF00) | value);
					break;
				case 0x6:
					c.dataAddr = static_cast<u16>((c.dataAddr & 0x00FF) | (static_cast<u16>(value) << 8));
					break;
				case 0x7:
					c.dataBankFixed = value;
					if (c.indirect) {
						c.dataBank = value;
					}
					break;
				case 0x8:
					c.tableAddr = static_cast<u16>((c.tableAddr & 0xFF00) | value);
					break;
				case 0x9:
					c.tableAddr = static_cast<u16>((c.tableAddr & 0x00FF) | (static_cast<u16>(value) << 8));
					break;
				case 0xA:
					if (value & 0x7F) {
						c.lineCount = value & 0x7F;
						c.repeatPause = (value & 0x80) == 0;
					} else {
						c.lineCount = 128;
						c.repeatPause = (value & 0x80) != 0;
					}
					break;
				default:
					break;
			}
		};
		auto applyDmaWrites = [&](u32 endCycle) {
			while (nextDmaWrite < frameDmaWrites_.size() && frameDmaWrites_[nextDmaWrite].cycle <= endCycle) {
				const DmaRegWrite &w = frameDmaWrites_[nextDmaWrite++];
				if (w.off == 0x420C) {
					// PPU.HDMA = written value minus channels that already
					// terminated this frame; enabling a bit mid-frame resumes
					// that channel's preloaded A2A/NTRL state.
					hdmaen = static_cast<u8>(w.value & ~endedMask);
				} else if (w.off >= 0x4300 && w.off < 0x4380) {
					const int ch = (w.off - 0x4300) >> 4;
					const int reg = w.off & 0x0F;
					dmaRegs[ch][reg] = w.value;
					updateChannelFromWrite(ch, reg, w.value);
				}
			}
		};
		// Apply setup writes that occurred early in the visible slice (the first
		// frame starts executing its HDMA setup at reset) before initializing the
		// per-channel table cursors, so first-scanline setup enables HDMA for the
		// same frame. This also leaves disabled channels with any preloaded
		// A2A/NTRL state written just after reset.
		applyDmaWrites(hdmaStartCycle(0));
		for (int ch = 0; ch < 8; ++ch) {
			const bool startEnabled = (hdmaen & (1u << ch)) != 0;
			configureChannel(ch, startEnabled);
			if (startEnabled && !readLineCount(channels[ch])) {
				endedMask |= static_cast<u8>(1u << ch);
				hdmaen &= static_cast<u8>(~(1u << ch));
			}
		}
		// OAM/VRAM data ports are storage FIFOs rather than scalar register
		// state and are excluded from per-line replay. CGRAM data ($2122) is
		// preserved through per-line CGRAM snapshots below, because games such as
		// Mortal Kombat II upload/animate OBJ palette entries via HDMA during the
		// visible frame (writing the CGRAM address $2121 followed by two $2122
		// data bytes).
		auto isMemoryPort = [](u8 reg) {
			return reg == 0x04 || reg == 0x18 || reg == 0x19;
		};
		if (hdmaLineCgram_.size() < static_cast<size_t>(SnesFramebuffer::kHeight) * 256) {
			hdmaLineCgram_.resize(static_cast<size_t>(SnesFramebuffer::kHeight) * 256, 0);
		}
		if (hdmaLineOam_.size() < static_cast<size_t>(SnesFramebuffer::kHeight) * 544) {
			hdmaLineOam_.resize(static_cast<size_t>(SnesFramebuffer::kHeight) * 544, 0);
		}
		size_t nextMemWrite = 0;
		bool memForcedBlank = (frameBaseRegs_.inidisp & 0x80) != 0;
		auto applyMemoryPortWrites = [&](u32 endCycle) {
			while (nextMemWrite < frameMemoryPortWrites_.size() && frameMemoryPortWrites_[nextMemWrite].cycle <= endCycle) {
				const MemoryPortWrite &w = frameMemoryPortWrites_[nextMemWrite++];
				if (w.reg == 0x00) {
					const bool nowForced = (w.value & 0x80) != 0;
					if (memForcedBlank && !nowForced) {
						ppu_.reloadOamAddress();
					}
					memForcedBlank = nowForced;
				} else {
					ppu_.writeReg(w.reg, w.value);
				}
			}
		};
		for (int y = 0; y < SnesFramebuffer::kHeight; ++y) {
			// Memory writes take effect on the scanline whose active pixels are
			// sampled by output row y (PPU V=y+1); writes after that line start
			// appear on later rows (bottom-border uploads land on black rows and
			// persist into the next frame).
			const u32 rowMemoryStart = static_cast<u32>((static_cast<u64>(y + 1) * frameCycles) / totalLines);
			applyMemoryPortWrites(rowMemoryStart);
			applyDmaWrites(hdmaStartCycle(y));
			for (int ch = 0; ch < 8; ++ch) {
				Channel &c = channels[ch];
				if (!(hdmaen & (1u << ch))) {
					continue;
				}
				if (c.doTransfer) {
					for (int j = 0; j < c.unit; ++j) {
						const u8 val = bus_.read((static_cast<u32>(c.dataBank) << 16) | static_cast<u16>(c.dataAddr + j));
						const u8 reg = static_cast<u8>((c.bbad + kPattern[c.mode][j]) & 0xFF);
						if (reg <= 0x3F && !isMemoryPort(reg)) {
							ppu_.writeReg(reg, val);
						}
					}
					if (c.indirect) {
						c.dataAddr = static_cast<u16>(c.dataAddr + c.unit);
					} else {
						c.tableAddr = static_cast<u16>(c.tableAddr + c.unit);
						c.dataAddr = c.tableAddr;
					}
				}
				c.doTransfer = !c.repeatPause;
				if (c.lineCount > 0) {
					--c.lineCount;
				}
				if (c.lineCount == 0 && !readLineCount(c)) {
					endedMask |= static_cast<u8>(1u << ch);
					hdmaen &= static_cast<u8>(~(1u << ch));
				}
			}
			// CPU register writes made during the visible period take effect on
			// their scanline (for example MK2's H/V-IRQ forced-blank split).
			// Output row y corresponds to PPU V-counter line y+1.
			const u32 rowEnd = cpuWriteEndCycle(y);
			while (nextWrite < framePpuWrites_.size() && framePpuWrites_[nextWrite].cycle <= rowEnd) {
				const PpuRegWrite &w = framePpuWrites_[nextWrite++];
				ppu_.writeReg(w.reg, w.value);
			}
			ppu_.saveRegSnapshot(hdmaLineStates_[y]);
			std::memcpy(&hdmaLineCgram_[static_cast<size_t>(y) * 256], ppu_.cgram().data(), 256 * sizeof(u16));
			std::memcpy(&hdmaLineOam_[static_cast<size_t>(y) * 544], ppu_.oam().data(), 544);
		}
		ppu_.restoreRegSnapshot(live);
	}

	u8 SnesMachine::read(u32 addr) {
		const u16 off = static_cast<u16>(addr & 0xFFFF);
		// Map the frame-cycle budget linearly onto PPU scanlines and dots. At the
		// visible split this yields V=225 (NTSC) / 240 (PAL), matching hardware
		// VBlank; H runs 0..340 dots per line.
		auto rasterPosition = [&](u32 &line, u32 &h) {
			const u32 frameCycles = pal_ ? kSnesPalFrameCpuCycles : kSnesFrameCpuCycles;
			const u32 totalLines = pal_ ? 312u : 262u;
			const u64 pos = static_cast<u64>(cpu_.cycles) * totalLines;
			line = static_cast<u32>(pos / frameCycles);
			if (line >= totalLines) {
				line = totalLines - 1;
			}
			h = static_cast<u32>(((pos % frameCycles) * 341u) / frameCycles);
		};
		if (superFxEnabled_ && off >= 0x3000 && off <= 0x32FF) {
			const u8 rv = gsu_.readRegister(static_cast<u16>(off - 0x3000));
			return rv;
		}
		if (off >= 0x2100 && off < 0x2140) {
			if (off == 0x2137) {
				// SLHV latches the current H/V counter for OPHCT/OPVCT.
				u32 line = 0, h = 0;
				rasterPosition(line, h);
				ppu_.latchHvCounters(static_cast<u16>(h), static_cast<u16>(line));
			}
			return ppu_.readReg(static_cast<u8>(off & 0x3F));
		}
		if (off >= 0x2140 && off < 0x2180) {
			syncApu(cpu_.cycles);
			return apu_.readPort((off - 0x2140) & 3);
		}
		if (off == 0x2180) {
			const u8 v = bus_.wram()[wmAddr_ & 0x1FFFF];
			wmAddr_ = (wmAddr_ + 1) & 0x1FFFF;
			return v;
		}
		if (off == 0x4016 || off == 0x4017) {
			// Manual serial controller ports. Reading while the latch is high
			// exposes the first button bit; while low each read advances the
			// shift index. After 16 bits standard pads return 1s, and the
			// auto-joypad engine leaves both shifters at bit 16 until software
			// strobes $4016 high->low (matching Snes9x/hardware).
			const int port = off == 0x4017 ? 1 : 0;
			const u8 base = port == 1 ? 0x1C : 0;
			if (serialLatch_) {
				return static_cast<u8>(base | ((serialData_[port] & 0x8000u) ? 1u : 0u));
			}
			const u8 idx = serialIdx_[port];
			if (idx < 255) {
				++serialIdx_[port];
			}
			if (idx >= 16) {
				return static_cast<u8>(base | 1u);
			}
			return static_cast<u8>(base | ((serialData_[port] >> (15 - idx)) & 1u));
		}
		if (off >= 0x4200 && off < 0x4220) {
			switch (off) {
				case 0x4200:
					return nmitimen_;
				case 0x4201:
					return wrio_;
				case 0x4202:
					return mpyA_;
				case 0x4203:
					return mpyB_;
				case 0x4207:
					return htime_[0];
				case 0x4208:
					return htime_[1];
				case 0x4209:
					return vtime_[0];
				case 0x420A:
					return vtime_[1];
				case 0x4210: {
					const u8 v = static_cast<u8>((vblankFlag_ ? 0x80 : 0x00) | (nmiFlag_ ? 0x40 : 0x00) | 0x02);
					vblankFlag_ = false;
					nmiFlag_ = false;
					return v;
				}
				case 0x4211: {
					const bool pending = timeupFlag_;
					timeupFlag_ = false;
					return pending ? 0x80 : 0x00;
				}
				case 0x4212: {
					// HVBJOY: bit7 VBlank flag, bit6 HBlank flag (~dots 274..340 of
					// each scanline). Midway V-IRQ handlers wait for HBlank to force
					// blank the last visible rows before VBlank (MK3/UMK3 arena).
					u32 line = 0, h = 0;
					rasterPosition(line, h);
					const bool hblank = h >= 274u;
					const u8 v = static_cast<u8>((ppu_.inVBlank() ? 0x80 : 0x00) | (hblank ? 0x40 : 0x00));
					return v;
				}
				case 0x4213:
					return wrio_ & 0x7F;
				case 0x4214:
					return static_cast<u8>(quotient_ & 0xFF);
				case 0x4215:
					return static_cast<u8>(quotient_ >> 8);
				case 0x4216:
					return static_cast<u8>(remResult_ & 0xFF);
				case 0x4217:
					return static_cast<u8>(remResult_ >> 8);
				default:
					if (off >= 0x4218 && off <= 0x421F) {
						return joyRegs_[off - 0x4218];
					}
					return 0;
			}
		}
		if (off >= 0x4300 && off < 0x4380) {
			const int ch = (off - 0x4300) >> 4;
			const int reg = off & 0x0F;
			return dmaRegs_[ch][reg];
		}
		return 0;
	}

	void SnesMachine::write(u32 addr, u8 value) {
		const u16 off = static_cast<u16>(addr & 0xFFFF);
		if (superFxEnabled_ && off >= 0x3000 && off <= 0x32FF) {
			gsu_.writeRegister(static_cast<u16>(off - 0x3000), value);
			return;
		}
		if (off >= 0x2100 && off < 0x2140) {
			const u8 reg = static_cast<u8>(off & 0x3F);
			if (isSnapshotPpuReg(reg)) {
				framePpuWrites_.push_back({ cpu_.cycles, reg, value });
			}
			if (reg == 0x00 || reg == 0x02 || reg == 0x03 || reg == 0x04 || reg == 0x21 || reg == 0x22) {
				frameMemoryPortWrites_.push_back({ cpu_.cycles, reg, value });
			}
			ppu_.writeReg(reg, value);
			return;
		}
		if (off >= 0x2140 && off < 0x2180) {
			syncApu(cpu_.cycles);
			apu_.writePort((off - 0x2140) & 3, value);
			return;
		}
		if (off == 0x2180) {
			bus_.wram()[wmAddr_ & 0x1FFFF] = value;
			wmAddr_ = (wmAddr_ + 1) & 0x1FFFF;
			return;
		}
		if (off >= 0x2181 && off <= 0x2183) {
			const u32 shift = static_cast<u32>(off - 0x2181) * 8;
			wmAddr_ = ((wmAddr_ & ~(0xFFu << shift)) | (static_cast<u32>(value) << shift)) & 0x1FFFF;
			return;
		}
		if (off == 0x4016) {
			const bool strobe = (value & 1) != 0;
			if (strobe && !serialLatch_) {
				// Rising edge parallel-loads both controller shift registers.
				serialData_[0] = pad_;
				serialData_[1] = pad2_;
				serialIdx_[0] = 0;
				serialIdx_[1] = 0;
			}
			serialLatch_ = strobe;
			return;
		}
		if (off >= 0x4200 && off < 0x4220) {
			switch (off) {
				case 0x4200:
					nmitimen_ = value;
					// Disabling H/V IRQs acknowledges a pending TIMEUP request.
					if (((value >> 4) & 3u) == 0) {
						timeupFlag_ = false;
					}
					rebaseHvIrq();
					break;
				case 0x4201:
					wrio_ = value;
					break;
				case 0x4202:
					mpyA_ = value;
					break;
				case 0x4203:
					mpyB_ = value;
					mpyResult_ = static_cast<u16>(mpyA_) * static_cast<u16>(value);
					remResult_ = mpyResult_;
					break;
				case 0x4204:
					dividend_ = static_cast<u16>((dividend_ & 0xFF00) | value);
					break;
				case 0x4205:
					dividend_ = static_cast<u16>((dividend_ & 0x00FF) | (static_cast<u16>(value) << 8));
					break;
				case 0x4206:
					divisor_ = value;
					if (value == 0) {
						quotient_ = 0xFFFF;
						remResult_ = dividend_;
					} else {
						quotient_ = static_cast<u16>(dividend_ / value);
						remResult_ = static_cast<u16>(dividend_ % value);
					}
					break;
				case 0x4207:
					htime_[0] = value;
					rebaseHvIrq();
					break;
				case 0x4208:
					htime_[1] = value;
					rebaseHvIrq();
					break;
				case 0x4209:
					vtime_[0] = value;
					rebaseHvIrq();
					break;
				case 0x420A:
					vtime_[1] = value;
					rebaseHvIrq();
					break;
				case 0x420B:
					runDma(value);
					break;
				case 0x420C:
					frameDmaWrites_.push_back({ cpu_.cycles, static_cast<u16>(0x420C), value });
					hdmaen_ = value;
					break;
				case 0x420D:
					memsel_ = value;
					break;
				default:
					break;
			}
			return;
		}
		if (off >= 0x4300 && off < 0x4380) {
			const int ch = (off - 0x4300) >> 4;
			const int reg = off & 0x0F;
			frameDmaWrites_.push_back({ cpu_.cycles, off, value });
			dmaRegs_[ch][reg] = value;
			return;
		}
	}

	bool SnesMachine::saveScreenshotPpm(const std::string &path) const {
		std::ofstream f(path, std::ios::binary);
		if (!f) {
			return false;
		}
		f << "P6\n"
		  << framebuffer_.width() << " " << framebuffer_.height() << "\n255\n";
		for (u32 px : framebuffer_.pixels) {
			const char rgb[3] = { static_cast<char>((px >> 16) & 0xFF), static_cast<char>((px >> 8) & 0xFF),
				                  static_cast<char>(px & 0xFF) };
			f.write(rgb, 3);
		}
		return static_cast<bool>(f);
	}

} // namespace RetroRecomp::snes
