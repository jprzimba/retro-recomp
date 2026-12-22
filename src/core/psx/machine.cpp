#include "core/psx/machine.h"
#include "core/psx/disc.h"
#include "core/psx/embedded_rom.h"
#include "common/sha256.h"
#include <algorithm>

namespace RetroRecomp::psx {

	PsxMachine::PsxMachine() :
		expansion_(""),
		ram_(""),
		dma_(ram_, gpu_, interrupts_, cdrom_, spu_, mdec_),
		bus_(bios_, expansion_, interrupts_, scratchpad_, ram_, dma_, gpu_, spu_, joypad_, cdrom_, timers_, mdec_),
		cpu_(bus_, settings_) {
		interrupts_.init(&cpu_);
		joypad_.init(&interrupts_);
		timers_.init(&interrupts_);
		cdrom_.init(&interrupts_);
		spu_.init(&interrupts_);
		cdrom_.setAudioSink(&spu_);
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
			discSha256_ = psxDiscSha256ForPath(cdImagePath);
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
		discSha256_ = sha256Hex(discData, discSize);
		return true;
	}

	bool PsxMachine::initWithEmbeddedDisc(const std::string &biosPath, const PsxEmbeddedDisc &disc, std::string* error) {
		if (biosPath.empty() || !bios_.load(fs::path(biosPath))) {
			if (error) {
				*error = "PSX BIOS image not found or not 512 KiB: " + biosPath;
			}
			return false;
		}
		if (!disc.present || disc.data.empty()) {
			if (error) {
				*error = "embedded PSX disc image is empty or truncated";
			}
			return false;
		}
		if (disc.multiTrack && !disc.tracks.empty()) {
			std::vector<io::CdromMemoryTrack> tracks;
			tracks.reserve(disc.tracks.size());
			for (const auto &src : disc.tracks) {
				io::CdromMemoryTrack track;
				track.type = src.audio ? io::CdromTrack::DataType::Audio : io::CdromTrack::DataType::Data;
				track.number = src.number;
				track.pregap_frames = src.pregapFrames;
				track.index01_frames = src.index01Frames;
				track.frame_count = src.frameCount;
				track.data_offset = src.dataOffset;
				track.data_size = src.dataSize;
				tracks.push_back(track);
			}
			cdrom_.insert_disk_memory_tracks(disc.data.data(), disc.data.size(), tracks);
		} else {
			if (disc.data.size() < 2352u * 17u) {
				if (error) {
					*error = "embedded PSX disc image is empty or truncated";
				}
				return false;
			}
			cdrom_.insert_disk_memory(disc.data.data(), disc.data.size());
		}
		discMounted_ = true;
		discSha256_ = disc.sha256;
		return true;
	}

	void PsxMachine::reset() {
		// Soft reset: restart MIPS execution at the BIOS reset vector and bring
		// the hardware registers back to power-on state while keeping RAM/disc.
		cpu_.reset();
		interrupts_.reset();
		gpu_.reset();
		mdec_.reset();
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
		if (gpu_.is24BitDisplay()) {
			// 24-bit mode stores 3 bytes per pixel packed across consecutive
			// VRAM halfwords; the display X field is a halfword address.
			constexpr size_t kVramBytes = static_cast<size_t>(gpu::VRAM_WIDTH) * gpu::VRAM_HEIGHT * sizeof(u16);
			const auto* bytes = reinterpret_cast<const u8*>(vram);
			for (int y = 0; y < height; ++y) {
				const size_t rowBase = static_cast<size_t>(((dy + y) & 511) * gpu::VRAM_WIDTH) * sizeof(u16);
				for (int x = 0; x < width; ++x) {
					const size_t byteIndex = (rowBase + static_cast<size_t>(dx) * 2u + static_cast<size_t>(x) * 3u) % kVramBytes;
					const u32 r = bytes[byteIndex];
					const u32 g = bytes[(byteIndex + 1u) % kVramBytes];
					const u32 b = bytes[(byteIndex + 2u) % kVramBytes];
					rgba[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] = 0xFF000000u | (r << 16) | (g << 8) | b;
				}
			}
			return;
		}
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
