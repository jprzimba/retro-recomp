#pragma once
// Experimental PlayStation machine: CPU bus, GPU, DMA, timers, CD-ROM, pads
// and the BIOS boot path. The machine owns every component and presents a
// frame as RGBA8888 pixels for the shared host renderer.
#include "core/psx/cpu/cpu.h"
#include "core/psx/cpu/interrupt.h"
#include "core/psx/hardware/bios.h"
#include "core/psx/hardware/bus.h"
#include "core/psx/hardware/dma.h"
#include "core/psx/hardware/expansion.h"
#include "core/psx/hardware/gpu/gpu.h"
#include "core/psx/hardware/mdec.h"
#include "core/psx/hardware/io/cdrom_drive.h"
#include "core/psx/hardware/io/joypad.h"
#include "core/psx/hardware/io/timers.h"
#include "core/psx/hardware/ram.h"
#include "core/psx/hardware/spu/spu.h"
#include "core/psx/recompiler/jit.h"
#include "core/psx/settings.h"
#include "common/audio_mixer.h"
#include <memory>
#include <string>
#include <vector>

namespace RetroRecomp::psx {

	struct PsxEmbeddedDisc;
	struct PsxStateIo;

	struct PsxMachine {
		friend struct PsxStateIo;

		PsxMachine();
		~PsxMachine();
		PsxMachine(const PsxMachine &) = delete;
		PsxMachine &operator=(const PsxMachine &) = delete;

		// Loads a 512 KiB BIOS image and (optionally) mounts a CD image. Returns
		// false with a reason when the BIOS cannot be loaded.
		bool init(const std::string &biosPath, const std::string &cdImagePath, std::string* error = nullptr);
		bool initWithEmbeddedDisc(const std::string &biosPath, const u8* discData, size_t discSize, std::string* error = nullptr);
		bool initWithEmbeddedDisc(const std::string &biosPath, const PsxEmbeddedDisc &disc, std::string* error = nullptr);
		void reset();

		// Persistent save states (PS1 CPU/GTE, RAM, scratchpad, GPU VRAM,
		// MDEC, SPU, joypad/memory cards, DMA, timers, interrupts and CD-ROM
		// drive state), validated against the mounted disc SHA-256.
		bool saveStateToMemory(std::vector<u8> &out, std::string &error) const;
		bool loadStateFromMemory(const u8* data, size_t size, std::string &error);
		bool saveStateToFile(const std::string &path, std::string &error) const;
		bool loadStateFromFile(const std::string &path, std::string &error);

		// Runs until the GPU signals the next VBlank (one emulated frame).
		void runFrame();

		// Copies the current GPU display area into RGBA8888 pixels. Returns the
		// source resolution in `width`/`height`.
		void renderFrame(std::vector<u32> &rgba, int &width, int &height) const;

		void setUseJit(bool enabled) {
			useJit_ = enabled;
		}
		bool usingJit() const {
			return useJit_;
		}
		PsxJit &jit() {
			return jit_;
		}
		const PsxJit &jit() const {
			return jit_;
		}
		PsxJitStats &jitStats() {
			return jit_.stats();
		}
		const PsxJitStats &jitStats() const {
			return jit_.stats();
		}

		// Pad state follows the PS1 digital controller button numbering:
		// 0 Select, 1 L3, 2 R3, 3 Start, 4 Up, 5 Right, 6 Down, 7 Left,
		// 8 L2, 9 R2, 10 L1, 11 R1, 12 Triangle, 13 Circle, 14 Cross, 15 Square.
		void setButton(int button, bool pressed);

		bool biosLoaded() const {
			return bios_.loaded();
		}
		bool discMounted() const {
			return discMounted_;
		}
		// Disc identity used to reject save states from another disc.
		const std::string &discSha256() const {
			return discSha256_;
		}
		void setDiscSha256(const std::string &sha256) {
			discSha256_ = sha256;
		}
		cpu::Cpu &cpu() {
			return cpu_;
		}
		const cpu::Cpu &cpu() const {
			return cpu_;
		}
		gpu::Gpu &gpu() {
			return gpu_;
		}
		const gpu::Gpu &gpu() const {
			return gpu_;
		}
		memory::Ram &ram() {
			return ram_;
		}
		const memory::Ram &ram() const {
			return ram_;
		}
		io::Joypad &joypad() {
			return joypad_;
		}
		const io::Joypad &joypad() const {
			return joypad_;
		}
		io::MemoryCard &memoryCard(int slot) {
			return joypad_.memoryCard(static_cast<u32>(slot));
		}
		const io::MemoryCard &memoryCard(int slot) const {
			return joypad_.memoryCard(static_cast<u32>(slot));
		}
		io::CdromDrive &cdrom() {
			return cdrom_;
		}
		spu::Spu &spu() {
			return spu_;
		}
		const spu::Spu &spu() const {
			return spu_;
		}
		AudioMixer &audioMixer() {
			return audioMixer_;
		}
		const AudioMixer &audioMixer() const {
			return audioMixer_;
		}
		u64 audioFramesGenerated() const {
			return audioFramesGenerated_;
		}
		void setSoundVolumes(int musicPercent, int sfxPercent);
		void setBassBoost(bool on) {
			bassBoost_ = on;
		}
		void setHighQualityAudio(bool on) {
			highQualityAudio_ = on;
		}

	private:
		Settings settings_;
		bios::Bios bios_;
		memory::Expansion expansion_;
		cpu::Interrupts interrupts_;
		memory::Scratchpad scratchpad_;
		memory::Ram ram_;
		gpu::Gpu gpu_;
		mdec::Mdec mdec_;
		spu::Spu spu_;
		io::Joypad joypad_;
		io::CdromDrive cdrom_;
		io::Timers timers_;
		memory::Dma dma_;
		bus::Bus bus_;
		cpu::Cpu cpu_;
		PsxJit jit_;
		AudioMixer audioMixer_;
		u64 audioFramesGenerated_ = 0;
		int musicVolume_ = 100;
		int sfxVolume_ = 100;
		bool bassBoost_ = false;
		bool highQualityAudio_ = false;
		bool useJit_ = true;
		bool discMounted_ = false;
		std::string discSha256_;
	};

} // namespace RetroRecomp::psx
