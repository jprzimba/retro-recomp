#pragma once
// Experimental PlayStation SPU baseline: 24 ADPCM voices, register bank at
// $1F801C00-$1F801DFF, 512 KiB sample RAM, key-on/off, simple ADSR envelope,
// main/voice volume and 44.1 kHz stereo mixing into the shared AudioMixer.
// Reverb, noise, pitch modulation and CD-XA/ADPCM streaming are not yet
// implemented.
#include "core/psx/psx_types.h"
#include <array>
#include <vector>

namespace RetroRecomp::psx::cpu {
	class Interrupts;
}

namespace RetroRecomp::psx::spu {

	class Spu {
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
		// transfer address like hardware.
		void dmaWrite(u32 word);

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
		struct Voice {
			u16 volumeLeft = 0;
			u16 volumeRight = 0;
			u16 pitch = 0x1000;
			u16 startAddress = 0; // in 8-byte units
			u16 adsrLow = 0;
			u16 adsrHigh = 0;
			u16 adsrCurrent = 0;
			u16 adsrMode = 0;
			bool active = false;
			bool releasing = false;
			u32 curAddress = 0; // byte address in SPU RAM
			u32 loopAddress = 0;
			s16 hist1 = 0;
			s16 hist2 = 0;
			s16 decoded[28] = {};
			u32 blockSampleIndex = 28;
			u32 frac = 0; // 12-bit pitch fraction
			s32 env = 0; // 0..0x7FFF
			u32 envPhaseSamples = 0;
		};

		void keyOn(u32 voiceMask);
		void keyOff(u32 voiceMask);
		bool decodeBlock(Voice &v);
		void renderSample();
		u8 readRamByte(u32 addr) const;
		void writeRamByte(u32 addr, u8 value);
		u32 transferAddress() const {
			return transferAddress_ & 0x7FFFF;
		}

		std::vector<u8> ram_ = std::vector<u8>(kRamSize, 0);
		std::array<Voice, kVoiceCount> voices_ {};
		std::array<u16, 0x200> regs_ {}; // register shadow for reads/current values
		cpu::Interrupts* interrupts_ = nullptr;
		u32 transferAddress_ = 0;
		u16 control_ = 0;
		u16 status_ = 0;
		u16 irqAddress_ = 0;
		u32 cycleAccumulator_ = 0;
		u32 voiceOnMask_ = 0;
		std::vector<s16> pending_; // interleaved L/R
		u32 mixedFrames_ = 0;
	};

} // namespace RetroRecomp::psx::spu
