#pragma once
// Experimental PlayStation SPU baseline: 24 ADPCM voices, register bank at
// $1F801C00-$1F801DFF, 512 KiB sample RAM, key-on/off, hardware-rate ADSR and
// volume sweeps, 4-point Gaussian interpolation, main/voice volume, CD-DA and
// XA-ADPCM input mixing and 44.1 kHz stereo output into the shared AudioMixer.
// Reverb, noise, pitch modulation and capture buffers are not yet implemented.
#include "core/psx/psx_types.h"
#include <array>
#include <vector>

namespace RetroRecomp::psx {
	struct PsxStateIo;
}

namespace RetroRecomp::psx::cpu {
	class Interrupts;
}

namespace RetroRecomp::psx::spu {

	class Spu {
		friend struct ::RetroRecomp::psx::PsxStateIo;

	public:
		static constexpr u32 kRamSize = 512 * 1024;
		static constexpr u32 kVoiceCount = 24;
		static constexpr u32 kRegistersSize = 0x280;
		static constexpr u32 kSampleRate = 44100;
		// 33,868,800 system clocks / 44,100 Hz.
		static constexpr u32 kCyclesPerSample = 768;

		Spu();

		void init(cpu::Interrupts* interrupts) {
			interrupts_ = interrupts;
		}
		void reset();

		u16 readReg(u32 offset) const;
		void writeReg(u32 offset, u16 value);
		void writeReg32(u32 offset, u32 value);

		// DMA word write to the SPU RAM data port ($1DA8); auto-increments the
		// transfer address like hardware (four bytes per 32-bit word).
		void dmaWrite(u32 word);
		// DMA word read from SPU RAM (DMA4 RAM -> CPU direction).
		u32 dmaRead();

		// CD-ROM input path (CD-DA and decoded XA-ADPCM, already resampled to
		// 44.1 kHz stereo by the CD-ROM controller). Frames are consumed one
		// per rendered SPU sample and scaled by AVOLL/AVOLR and ATTR bit 0.
		void pushCdAudioFrame(s16 left, s16 right);
		void clearCdAudioInput();

		// Advances generation by `systemCycles`, pushing mixed stereo frames into
		// the internal output queue.
		void step(u32 systemCycles);
		// Pops generated interleaved stereo frames.
		u32 takeSamples(s16* out, u32 maxFrames);
		u32 pendingFrames() const {
			return static_cast<u32>(pending_.size() / 2);
		}

		const u8* ram() const {
			return ram_.data();
		}
		u32 voiceOnMask() const {
			return voiceOnMask_;
		}

	private:
		enum class AdsrPhase : u8 {
			Off,
			Attack,
			Decay,
			Sustain,
			Release,
		};

		// Voice/main volume register state: direct 15-bit signed level or a
		// linear/exponential sweep envelope stepped at 44.1 kHz.
		struct VolumeState {
			u16 reg = 0;
			s32 level = 0; // -0x8000..+0x7FFF (hardware 16-bit volume)
			u32 counter = 0;
		};

		struct Voice {
			VolumeState volumeLeft {};
			VolumeState volumeRight {};
			u16 pitch = 0;
			u16 startAddress = 0; // SSA in 8-byte units
			u16 adsrLow = 0; // ADSR1: attack/decay/sustain-level
			u16 adsrHigh = 0; // ADSR2: sustain/release
			u16 repeatAddress = 0; // LSAX register in 8-byte units
			AdsrPhase phase = AdsrPhase::Off;
			bool active = false;
			bool blockLoaded = false;
			u32 curAddress = 0; // next ADPCM block byte address in SPU RAM
			u32 blockAddress = 0; // current ADPCM block byte address (for IRQ)
			u8 blockFlags = 0; // flags of the block currently being played
			s16 hist1 = 0; // ADPCM predictor history
			s16 hist2 = 0;
			s16 decoded[28] = {}; // decoded samples of current block
			s16 tail[3] = {}; // last 3 samples of previous block
			u32 pitchCounter = 0; // bit 12+ sample index, bits 4-11 Gauss index
			s32 env = 0; // ADSR level 0..0x7FFF
			u32 envCounter = 0; // ADSR rate counter (bit 15 fires)
		};

		void keyOn(u32 voiceMask);
		void keyOff(u32 voiceMask);
		bool decodeBlock(Voice &v);
		void stepEnvelope(Voice &v);
		void stepVolume(VolumeState &volume);
		void writeVolume(VolumeState &volume, u16 value);
		void renderSample();
		void triggerIrqIfMatched(u32 blockAddress);
		void writeRamByte(u32 addr, u8 value) {
			ram_[addr & (kRamSize - 1)] = value;
		}
		u32 transferAddress() const {
			return transferAddress_ & (kRamSize - 1);
		}

		static constexpr u32 kCdAudioCapacity = 65536; // ~1.5 s stereo ring

		std::vector<u8> ram_ = std::vector<u8>(kRamSize, 0);
		std::array<Voice, kVoiceCount> voices_ {};
		std::array<u16, 0x200> regs_ {}; // register shadow for reads
		VolumeState mainVolumeLeft_ {};
		VolumeState mainVolumeRight_ {};
		s16 cdAudioVolumeLeft_ = 0;
		s16 cdAudioVolumeRight_ = 0;
		std::vector<s16> cdAudioRing_ = std::vector<s16>(kCdAudioCapacity * 2, 0);
		u32 cdAudioRead_ = 0;
		u32 cdAudioWrite_ = 0;
		u32 cdAudioCount_ = 0;
		cpu::Interrupts* interrupts_ = nullptr;
		u32 transferAddress_ = 0;
		u16 control_ = 0;
		u16 status_ = 0;
		u16 irqAddress_ = 0;
		bool irqPending_ = false;
		u32 cycleAccumulator_ = 0;
		u32 voiceOnMask_ = 0;
		u32 endx_ = 0; // voice loop-end flags (ENDX0/ENDX1)
		std::vector<s16> pending_; // interleaved L/R
		u32 mixedFrames_ = 0;
	};

} // namespace RetroRecomp::psx::spu
