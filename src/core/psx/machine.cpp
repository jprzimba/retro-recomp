#include "core/psx/machine.h"
#include <algorithm>

namespace RetroRecomp::psx {

	PsxMachine::PsxMachine() :
		expansion_(""),
		ram_(""),
		dma_(ram_, gpu_, interrupts_, cdrom_, spu_),
		bus_(bios_, expansion_, interrupts_, scratchpad_, ram_, dma_, gpu_, spu_, joypad_, cdrom_, timers_),
		cpu_(bus_, settings_) {
		interrupts_.init(&cpu_);
		joypad_.init(&interrupts_);
		timers_.init(&interrupts_);
		cdrom_.init(&interrupts_);
		spu_.init(&interrupts_);
		jit_.init(&cpu_);
	}

	PsxMachine::~PsxMachine() = default;

	bool PsxMachine::init(const std::string &biosPath, const std::string &cdImagePath, std::string* error) {
		if (biosPath.empty() || !bios_.load(fs::path(biosPath))) {
			if (error) {
				*error = "PSX BIOS image not found or not 512 KiB: " + biosPath;
			}
			return false;
		}
		if (!cdImagePath.empty()) {
			cdrom_.insert_disk_file(fs::path(cdImagePath));
			discMounted_ = true;
		}
		return true;
	}

	bool PsxMachine::initWithEmbeddedDisc(const std::string &biosPath, const u8* discData, size_t discSize, std::string* error) {
		if (biosPath.empty() || !bios_.load(fs::path(biosPath))) {
			if (error) {
				*error = "PSX BIOS image not found or not 512 KiB: " + biosPath;
			}
			return false;
		}
		if (!discData || discSize < 2352u * 17u) {
			if (error) {
				*error = "embedded PSX disc image is empty or truncated";
			}
			return false;
		}
		cdrom_.insert_disk_memory(discData, discSize);
		discMounted_ = true;
		return true;
	}

	void PsxMachine::reset() {
		// Soft reset: restart MIPS execution at the BIOS reset vector and bring
		// the hardware registers back to power-on state while keeping RAM/disc.
		cpu_.reset();
		interrupts_.reset();
		gpu_.reset();
		spu_.reset();
		audioMixer_.reset();
		audioFramesGenerated_ = 0;
		joypad_.reset();
		cdrom_.reset();
		timers_.reset();
		dma_.reset();
	}

	void PsxMachine::runFrame() {
		// System-clock chunk: the CPU core clock matches the PS1 system clock;
		// APPROX_CYCLES_PER_INSTRUCTION accounts for average pipeline/memory
		// costs (previously the CPU ran at 1/3 clock, making timing-driven
		// animations and CPU-bound scenes play far too slowly).
		constexpr u32 kSystemCycleQuantum = 300;
		constexpr u32 kCpuCycleQuantum = kSystemCycleQuantum;
		constexpr u32 kInstructionsPerSlice = kCpuCycleQuantum / cpu::APPROX_CYCLES_PER_INSTRUCTION;
		for (;;) {
			if (useJit_) {
				jit_.run(kInstructionsPerSlice);
			} else {
				cpu_.step(kCpuCycleQuantum);
			}
			dma_.step();
			cdrom_.step();
			timers_.step(kSystemCycleQuantum);
			joypad_.step();
			spu_.step(kSystemCycleQuantum);
			if (gpu_.step(kSystemCycleQuantum)) {
				interrupts_.trigger(cpu::IrqType::VBLANK);
				// Drain at most one frame worth of SPU samples into the shared
				// host ring; gain is applied from the host audio settings.
				s16 samples[4096 * 2];
				u32 frames = 0;
				for (;;) {
					const u32 got = spu_.takeSamples(samples + frames * 2, 4096 - frames);
					if (got == 0) {
						break;
					}
					frames += got;
					if (frames >= 4096) {
						break;
					}
				}
				if (frames > 0) {
					const float gain = static_cast<float>(musicVolume_ + sfxVolume_) / 200.0f;
					for (u32 i = 0; i < frames * 2; ++i) {
						samples[i] = static_cast<s16>(std::max(-32768, std::min(32767, static_cast<int>(samples[i] * gain))));
					}
					audioMixer_.push(samples, frames);
					audioFramesGenerated_ += frames;
				}
				return;
			}
		}
	}

	void PsxMachine::setSoundVolumes(int musicPercent, int sfxPercent) {
		musicVolume_ = std::max(0, std::min(200, musicPercent));
		sfxVolume_ = std::max(0, std::min(200, sfxPercent));
	}

	void PsxMachine::renderFrame(std::vector<u32> &rgba, int &width, int &height) const {
		const auto res = gpu_.get_resolution();
		width = static_cast<int>(res.width);
		height = static_cast<int>(res.height);
		if (width <= 0 || height <= 0) {
			width = 320;
			height = 240;
		}
		rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
		const u16* vram = gpu_.vramData();
		const int dx = gpu_.displayArea().x;
		const int dy = gpu_.displayArea().y;
		for (int y = 0; y < height; ++y) {
			for (int x = 0; x < width; ++x) {
				const u16 c = vram[((dy + y) & 511) * gpu::VRAM_WIDTH + ((dx + x) & 1023)];
				const u32 r = (c & 0x1F) * 255u / 31u;
				const u32 g = ((c >> 5) & 0x1F) * 255u / 31u;
				const u32 b = ((c >> 10) & 0x1F) * 255u / 31u;
				rgba[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] = 0xFF000000u | (r << 16) | (g << 8) | b;
			}
		}
	}

	void PsxMachine::setButton(int button, bool pressed) {
		if (button < 0 || button > 15) {
			return;
		}
		joypad_.update_button(static_cast<u8>(button), pressed);
	}

} // namespace RetroRecomp::psx
