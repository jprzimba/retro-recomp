#pragma once
#include "core/megadrive/rom.h"
#include "common/audio_mixer.h"
#include "core/megadrive/hardware/memory/bus.h"
#include "core/megadrive/recompiler/jit.h"
#include "core/megadrive/runtime/framebuffer.h"
#include "core/megadrive/runtime/input.h"
#include <string>
#include <memory>
#include <functional>

namespace RetroRecomp {
	class Z80;
	class Ym2612;
	class Psg;

	// Second-order IIR section (transposed direct form II), used by the audio
	// post-processing options.
	struct AudioBiquad {
		double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
		double z1 = 0.0, z2 = 0.0;
		// RBJ cookbook low-shelf: boost (or cut) everything below `freq` by
		// `gainDb` with a smooth transition of slope `q`.
		void setLowShelf(double sampleRate, double freq, double gainDb, double q);
		void reset() {
			z1 = z2 = 0.0;
		}
		s16 process(s16 x);
	};

	class Machine {
	public:
		Machine();
		~Machine();

		bool loadRom(const std::string &path, std::string &error);
		bool loadRomFromMemory(std::vector<u8> data, const std::string &sourceName, std::string &error);
		bool hasRom() const {
			return rom_.size() > 0;
		}
		Rom &rom() {
			return rom_;
		}

		bool start(std::string &error);
		void reset();
		void stop() {
			running_ = false;
		}
		bool running() const {
			return running_;
		}
		void setInterpreted(bool v) {
			interpreted_ = v;
		}
		bool interpreted() const {
			return interpreted_;
		}
		// Launcher audio balance: music group (FM channels 1-4) and effects group
		// (FM channels 5-6, DAC and PSG), both 0-100.
		void setSoundVolumes(int musicPercent, int sfxPercent);
		// Audio quality options (EXTRAS page).
		// High quality audio: 2x oversampled FM rendering with decimation.
		void setHighQualityAudio(bool on);
		// Bass boost: low-shelf filter on the final stereo mix.
		void setBassBoost(bool on);
		void setBlockObserver(std::function<void(M68KState &)> fn) {
			blockObserver_ = std::move(fn);
			jit_.blockObserver = [this](M68KState* s) { if (blockObserver_){ blockObserver_(*s);
} };
		}
		// Native hook at a guest address (see Jit::setHook). Used by game mods to
		// extend or replace game code without patching the ROM.
		void setHook(u32 address, Jit::HookCallback callback) {
			jit_.setHook(address, std::move(callback));
		}
		void clearHooks() {
			jit_.clearHooks();
		}

		void runFrame(const InputState &input);

		FrameBuffer &framebuffer() {
			return framebuffer_;
		}
		const FrameBuffer &framebuffer() const {
			return framebuffer_;
		}
		AudioMixer &audioMixer() {
			return audioMixer_;
		}
		Bus &bus() {
			return bus_;
		}
		Jit &jit() {
			return jit_;
		}
		M68KState &cpu() {
			return state_;
		}

		u64 frameCount() const {
			return frameCount_;
		}
		u64 totalCycles() const {
			return totalCycles_;
		}
		double lastFrameMilliseconds() const {
			return lastFrameMs_;
		}
		u32 lastAudioSamples() const {
			return lastAudioSamples_;
		}
		u64 droppedAudioSamples() const {
			return droppedAudioSamples_;
		}
		// Complete emulated-machine snapshot (CPU, bus/RAM, VDP, Z80, YM2612,
		// PSG, pads, SRAM and timing) keyed to this ROM's SHA-256. Used by the
		// host save-state slots and differential tests.
		bool saveStateToMemory(std::vector<u8> &out, std::string &error) const;
		bool loadStateFromMemory(const u8* data, size_t size, std::string &error);
		bool saveStateToFile(const std::string &path, std::string &error) const;
		bool loadStateFromFile(const std::string &path, std::string &error);
		const std::string &lastError() const {
			return lastError_;
		}

		bool saveScreenshot(const std::string &path) const {
			return framebuffer_.savePpm(path);
		}

		// Delivers pending interrupts and runs the 68000 for a slice; exposed for
		// diagnostics/tests.
		bool runCpuSlice(u32 cycles, int level = 0, u32 vector = 0) {
			return interpreted_ ? runCpuInterpreted(cycles, level, vector) : jit_.run(cycles, level, vector);
		}

	private:
		bool runCpuInterpreted(u32 targetCycles, int pendingLevel, u32 pendingVector);
		Rom rom_;
		Bus bus_;
		M68KState state_ {};
		Jit jit_;
		FrameBuffer framebuffer_;
		AudioMixer audioMixer_;
		u64 frameCount_ = 0;
		u64 totalCycles_ = 0;
		bool running_ = false;
		bool started_ = false;
		bool interpreted_ = false;
		std::function<void(M68KState &)> blockObserver_;
		std::unique_ptr<Z80> z80_;
		std::unique_ptr<Ym2612> ym2612_;
		std::unique_ptr<Psg> psg_;
		std::string lastError_;
		double lastFrameMs_ = 0.0;
		u32 lastAudioSamples_ = 0;
		u64 droppedAudioSamples_ = 0;
		double audioAccumulator_ = 0.0;
		bool bassBoost_ = false;
		AudioBiquad bassL_;
		AudioBiquad bassR_;
	};

} // namespace RetroRecomp
