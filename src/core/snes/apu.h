#pragma once
// SNES Audio Processing Unit.
//
// The SPC700 CPU executes uploaded sound drivers from 64 KiB ARAM, with the
// built-in IPL boot protocol emulated at the instruction/port level (including
// re-entry at $FFC0 for staged uploads). The S-DSP produces stereo 32 kHz
// samples which are linearly resampled to the shared 44.1 kHz host ring. The
// four CPU<->APU mailboxes ($2140-$2143 / SPC $F4-$F7), hardware timers and
// DSP ports are fully connected, so uploaded drivers generate real audio.
#include "common/audio_mixer.h"
#include "core/snes/apu/dsp.h"
#include "core/snes/apu/spc700.h"
#include <vector>

namespace RetroRecomp::snes {

	class SnesApu {
	public:
		friend class SnesMachine;
		SnesApu();
		void reset();

		// Main CPU ($2140-$2143) side of the APU mailbox.
		u8 readPort(int index) const;
		void writePort(int index, u8 value);

		// SPC700 execution: run for `cycles` CPU cycles (1.024 MHz, 32 cycles per
		// 32 kHz DSP sample), or consume cycles in bulk.
		void runSpcCycles(u32 cycles);

		// SPC700 bus (called by Spc700).
		void spcCycle();
		u8 spcRead(u16 address);
		void spcWrite(u16 address, u8 value);

		// Audio output ring (owned by the machine/host).
		void setAudioMixer(AudioMixer* mixer) {
			audioMixer_ = mixer;
		}

		// Host audio options shared with the Mega Drive settings UI.
		void setMusicVolume(int percent);
		void setSfxVolume(int percent);
		void setHighQualityAudio(bool enabled);
		void setBassBoost(bool enabled);
		bool highQualityAudio() const {
			return highQualityAudio_;
		}
		bool bassBoost() const {
			return bassBoost_;
		}

		bool iplDone() const {
			return iplDone_;
		}
		u16 entryPoint() const {
			return entryPoint_;
		}
		u32 bytesUploaded() const {
			return bytesUploaded_;
		}
		const std::vector<u8> &aram() const {
			return aram_;
		}
		const u8* hostPorts() const {
			return hostPort_;
		}
		const u8* apuPorts() const {
			return apuPort_;
		}
		const SnesDsp &dsp() const {
			return dsp_;
		}
		Spc700 &spc() {
			return spc_;
		}
		const Spc700 &spc() const {
			return spc_;
		}

		// Audio diagnostics (44.1 kHz output frames / samples).
		u64 audioFrames() const {
			return audioFrames_;
		}
		u64 dspSamples() const {
			return dsp_.samplesGenerated();
		}
		u64 droppedAudioFrames() const {
			return droppedAudioFrames_;
		}
		u64 nonZeroAudioFrames() const {
			return nonZeroAudioFrames_;
		}
		int audioPeak() const {
			return audioPeak_;
		}
		double audioRms() const;

	private:
		enum class IplState { Inactive,
			                  Init,
			                  WaitCC,
			                  Block,
			                  WaitZero,
			                  Transfer };

		struct Timer {
			u32 stage0 = 0;
			bool stage1 = false;
			u8 stage2 = 0;
			u8 stage3 = 0;
			u8 target = 0;
			bool line = false;
			bool enable = false;
		};

		void startIpl();
		void stepIpl();
		void stepTimers();
		void writeIo(u16 address, u8 value);
		u8 readIo(u16 address);
		void emitDspSample(s16 left, s16 right);
		void emitOutputFrame(s16 left, s16 right);
		void flushAudio();
		void configureBass();
		void resetResampler();

		std::vector<u8> aram_;
		Spc700 spc_;
		SnesDsp dsp_;
		AudioMixer* audioMixer_ = nullptr;

		u8 hostPort_[4] {}; // main CPU -> SPC700 ($F4-$F7 inputs)
		u8 apuPort_[4] {}; // SPC700 -> main CPU ($2140-$2143 outputs)
		// Per-port write sequence counters let the high-level IPL protocol wait
		// for both the progress index ($2140) and data byte ($2141) writes even
		// when the main CPU advances the APU between the two stores (interpreter
		// per-instruction sync exposed a stale-data capture that the JIT block
		// timing masked).
		u32 portWriteSeq_[4] {};
		u8 dspAddr_ = 0xFF;
		u8 control_ = 0xB0; // $F1: IPL ROM enabled, ports reset
		u8 testReg_ = 0x0A; // $F0 default: RAM writes + timers enabled
		u8 aux4_ = 0xFF, aux5_ = 0xFF;
		Timer timers_[3];

		s64 cycleBudget_ = 0;
		u32 dspCycleCounter_ = 0;
		// SPC700 port writes that occur inside an instruction whose remaining
		// cycles have not yet been budgeted are held here until the CPU time
		// catches up. Without this, a fast polling CPU can observe the toggle
		// several SPC cycles early and overwrite the next port byte while the
		// SPC700 is still reading the current packet (Tales of Phantasia's sound
		// upload handshake relies on the hardware ordering).
		u8 pendingPortIndex_ = 0xFF;
		u8 pendingPortValue_ = 0;

		// Boot ROM protocol emulation (IPL ROM at $FFC0).
		IplState iplState_ = IplState::Inactive;
		bool iplActive_ = false;
		bool iplDone_ = false;
		u16 entryPoint_ = 0;
		u32 bytesUploaded_ = 0;
		u8 iplClearIndex_ = 0xEF;
		u16 transferAddr_ = 0;
		u8 transferY_ = 0;
		u32 transferConsumedSeq0_ = 0;
		u32 transferConsumedSeq1_ = 0;

		// 32 kHz -> 44.1 kHz resampler (linear default, 4-point cubic when High
		// Quality Audio is enabled) and output staging.
		bool resamplePrimed_ = false;
		double resamplePhase_ = 0.0;
		s16 resamplePrevL_ = 0;
		s16 resamplePrevR_ = 0;
		s16 cubicHistory_[2][4] {};
		int cubicCount_ = 0;
		int musicVolume_ = 100;
		int sfxVolume_ = 100;
		bool highQualityAudio_ = false;
		bool bassBoost_ = false;

		struct BassBiquad {
			double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
			double z1 = 0.0, z2 = 0.0;
			void setLowShelf(double sampleRate, double freq, double gainDb, double q);
			s16 process(s16 x);
			void reset() {
				z1 = z2 = 0.0;
			}
		};
		BassBiquad bassL_;
		BassBiquad bassR_;
		static constexpr int kOutBufferFrames = 1024;
		s16 outBuffer_[kOutBufferFrames * 2] {};
		int outBufferFrames_ = 0;

		u64 audioFrames_ = 0;
		u64 droppedAudioFrames_ = 0;
		u64 nonZeroAudioFrames_ = 0;
		int audioPeak_ = 0;
		double audioSumSquares_ = 0.0;
	};

} // namespace RetroRecomp::snes
