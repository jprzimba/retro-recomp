#include "core/mastersystem/machine.h"

#include <algorithm>
#include <cstring>

namespace RetroRecomp::mastersystem {
	namespace {
		constexpr u32 kPsgClock = 3579545;
		constexpr u32 kAudioSampleRate = 44100;
	}

	SmsMachine::SmsMachine() :
		bus_(rom_, vdp_, psg_) {
		psg_.init(kPsgClock);
		psg_.setSampleRate(kAudioSampleRate);
		cpu_.init(&bus_);
	}

	bool SmsMachine::loadRom(const std::string &path, std::string *error) {
		SmsRom rom;
		if (!rom.load(path)) {
			if (error) {
				*error = rom.info().validationMessage;
			}
			return false;
		}
		return loadRom(std::move(rom), error);
	}

	bool SmsMachine::loadRom(SmsRom rom, std::string *error) {
		if (!rom.info().valid || rom.data().empty()) {
			if (error) {
				*error = "invalid Master System ROM";
			}
			return false;
		}
		rom_ = std::move(rom);
		reset();
		if (error) {
			error->clear();
		}
		return true;
	}

	void SmsMachine::reset() {
		vdp_.reset();
		psg_.reset();
		psg_.setSampleRate(kAudioSampleRate);
		psg_.init(kPsgClock);
		bus_.reset();
		cpu_.reset();
		audioMixer_.reset();
		frames_ = 0;
		audioFramesGenerated_ = 0;
		audioAccumulator_ = 0;
		pauseHeld_ = false;
	}

	void SmsMachine::stepAudio(u32 cpuCycles) {
		if (!audioEnabled_) {
			return;
		}
		audioAccumulator_ += static_cast<u64>(cpuCycles) * kAudioSampleRate;
		u32 frames = static_cast<u32>(audioAccumulator_ / kPsgClock);
		audioAccumulator_ %= kPsgClock;
		while (frames > 0) {
			const u32 batch = std::min<u32>(frames, static_cast<u32>(audioScratch_.size() / 2));
			psg_.generate(audioScratch_.data(), static_cast<int>(batch));
			audioMixer_.push(audioScratch_.data(), batch);
			audioFramesGenerated_ += batch;
			frames -= batch;
		}
	}

	void SmsMachine::runFrame() {
		const int lines = vdp_.linesPerFrame();
		const int lineCycles = vdp_.cyclesPerLine();
		for (int line = 0; line < lines; ++line) {
			// Advance the VDP first: it raises the frame/line interrupt latches
			// and renders the scanline with the register values the game set
			// during the previous line (HBlank raster effects).
			vdp_.stepLine();
			cpu_.requestInterrupt(vdp_.irqLine());
			cpu_.run(lineCycles);
			stepAudio(static_cast<u32>(lineCycles));
		}
		++frames_;
	}

	void SmsMachine::renderFrame(std::vector<u32> &rgba, int &width, int &height) const {
		width = vdp_.framebufferWidth();
		height = vdp_.framebufferHeight();
		const auto &src = vdp_.framebuffer();
		if (width <= 0 || height <= 0 || src.size() < static_cast<size_t>(width) * static_cast<size_t>(height)) {
			width = SmsVdp::kScreenWidth;
			height = SmsVdp::kMaxScreenHeight;
			rgba.assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0xFF000000u);
			return;
		}
		rgba.assign(src.begin(), src.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(width) * static_cast<size_t>(height)));
	}

	void SmsMachine::setButton(int player, u8 button, bool pressed) {
		bus_.setButton(player, button, pressed);
	}

	void SmsMachine::setPause(bool pressed) {
		if (pressed && !pauseHeld_) {
			cpu_.nmi();
		}
		pauseHeld_ = pressed;
	}

} // namespace RetroRecomp::mastersystem
