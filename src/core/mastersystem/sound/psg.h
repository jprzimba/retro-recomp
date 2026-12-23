#pragma once
// SN76489 Programmable Sound Generator for the Master System (3 square
// channels + noise, 3579545 Hz clock, 4-bit logarithmic volume).
#include "common/types.h"
#include <array>

namespace RetroRecomp::mastersystem {

	class SmsPsg {
	public:
		friend class SmsMachine;
		void init(u32 clock = 3579545);
		void reset();
		void write(u8 value);
		void generate(s16* outStereo, int frames);
		void setSampleRate(u32 rate) {
			sampleRate_ = rate;
		}
		u32 sampleRate() const {
			return sampleRate_;
		}
		unsigned long long writes() const {
			return writes_;
		}
		void setVolume(int percent) {
			gain_ = percent < 0 ? 0 : (percent > 100 ? 100 : percent);
		}

	private:
		struct Tone {
			u16 period = 0;
			double counter = 0.0;
			bool output = false;
			u8 volume = 0x0F;
		};
		u32 clock_ = 3579545;
		u32 sampleRate_ = 48000;
		std::array<Tone, 3> tones_ {};
		Tone noise_ {};
		u8 noiseControl_ = 0;
		u32 noiseLfsr_ = 0x8000;
		double noiseCounter_ = 0.0;
		u8 latchedChannel_ = 0;
		bool isNoise_ = false;
		bool isFreq_ = false;
		unsigned long long writes_ = 0;
		int gain_ = 100;
	};

} // namespace RetroRecomp::mastersystem
