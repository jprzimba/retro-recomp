#pragma once
// Experimental Sega Master System machine: Z80 main CPU, SMS bus with the
// Sega memory mapper, Mode 4 VDP, SN76489 PSG and two digital pads.
#include "core/mastersystem/cpu/z80.h"
#include "core/mastersystem/hardware/bus.h"
#include "core/mastersystem/hardware/vdp.h"
#include "core/mastersystem/rom.h"
#include "core/mastersystem/sound/psg.h"
#include "common/audio_mixer.h"

#include <array>
#include <string>
#include <vector>

namespace RetroRecomp::mastersystem {

	class SmsMachine {
	public:
		SmsMachine();

		bool loadRom(const std::string &path, std::string* error = nullptr);
		bool loadRom(SmsRom rom, std::string* error = nullptr);
		void reset();

		// Runs one emulated frame (262 NTSC / 313 PAL scanlines).
		void runFrame();

		// RGBA8888 picture of the current VDP framebuffer.
		void renderFrame(std::vector<u32> &rgba, int &width, int &height) const;

		void setButton(int player, u8 button, bool pressed);
		// The console PAUSE button raises an NMI on the Z80.
		void setPause(bool pressed);

		SmsRom &rom() {
			return rom_;
		}
		const SmsRom &rom() const {
			return rom_;
		}
		SmsVdp &vdp() {
			return vdp_;
		}
		const SmsVdp &vdp() const {
			return vdp_;
		}
		SmsPsg &psg() {
			return psg_;
		}
		SmsBus &bus() {
			return bus_;
		}
		const SmsBus &bus() const {
			return bus_;
		}
		Z80 &cpu() {
			return cpu_;
		}
		const Z80 &cpu() const {
			return cpu_;
		}
		AudioMixer &audioMixer() {
			return audioMixer_;
		}
		u64 frameCount() const {
			return frames_;
		}
		u64 audioFramesGenerated() const {
			return audioFramesGenerated_;
		}
		void setAudioEnabled(bool enabled) {
			audioEnabled_ = enabled;
		}
		void setSoundVolume(int percent) {
			psg_.setVolume(percent);
		}

	private:
		void stepAudio(u32 cpuCycles);

		SmsRom rom_;
		SmsVdp vdp_;
		SmsPsg psg_;
		SmsBus bus_;
		Z80 cpu_;
		AudioMixer audioMixer_;
		u64 frames_ = 0;
		u64 audioFramesGenerated_ = 0;
		// Fixed-point PSG sample accumulator: cycles * 44100 vs 3579545 Hz.
		u64 audioAccumulator_ = 0;
		bool audioEnabled_ = true;
		bool pauseHeld_ = false;
		std::array<s16, 64> audioScratch_ {};
	};

} // namespace RetroRecomp::mastersystem
