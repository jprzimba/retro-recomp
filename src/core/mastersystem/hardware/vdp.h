#pragma once
// Sega Master System VDP (315-5124-class) baseline: Mode 4 only.
// 16 KiB VRAM, 32-byte CRAM (two 16-colour palettes), eleven control
// registers, VRAM/CRAM access through the data/control ports, frame (VBlank)
// and line interrupts, sprite overflow/collision status, and a per-scanline
// background + sprite renderer (192-line display mode).
//
// Legacy TMS9918 modes 0-3 (SG-1000 software) are not implemented yet and are
// documented as unsupported; Mode 4 is what Master System software uses.
#include "common/types.h"

#include <array>
#include <vector>

namespace RetroRecomp::mastersystem {

	struct SmsStateIo;

	class SmsVdp {
	public:
		friend struct SmsStateIo;

		static constexpr u32 kVramSize = 0x4000;
		static constexpr u32 kCramSize = 0x20;
		static constexpr int kScreenWidth = 256;
		static constexpr int kMaxScreenHeight = 240;
		static constexpr int kLinesNtsc = 262;
		static constexpr int kLinesPal = 313;
		static constexpr int kCyclesPerLineNtsc = 228;
		static constexpr int kCyclesPerLinePal = 227;

		SmsVdp();

		void reset();
		void setPal(bool pal) {
			pal_ = pal;
		}
		bool pal() const {
			return pal_;
		}

		u8 readData();
		void writeData(u8 value);
		u8 readControl();
		void writeControl(u8 value);

		// Advances the VDP by one scanline: updates the line counter and
		// interrupt latches, then renders the line when it is visible.
		// Returns true when the frame's VBlank just started.
		bool stepLine();

		int displayHeight() const;
		int cyclesPerLine() const {
			return pal_ ? kCyclesPerLinePal : kCyclesPerLineNtsc;
		}
		int linesPerFrame() const {
			return pal_ ? kLinesPal : kLinesNtsc;
		}
		int currentLine() const {
			return line_;
		}
		// V/H counters as read through ports $7E/$7F. The V counter follows the
		// documented non-linear mapping (it jumps backwards during the lower
		// border); the H counter is approximated as 0 because the machine
		// model does not track sub-scanline CPU position.
		u8 vCounter() const;
		u8 hCounter() const {
			return 0x00;
		}

		// INT line level (frame or line interrupt enabled and pending).
		bool irqLine() const;
		bool framePending() const {
			return framePending_;
		}
		bool linePending() const {
			return linePending_;
		}
		bool spriteOverflow() const {
			return spriteOverflow_;
		}
		bool spriteCollision() const {
			return spriteCollision_;
		}
		u8 statusByte() const;

		const std::array<u8, kVramSize> &vram() const {
			return vram_;
		}
		const std::array<u8, kCramSize> &cram() const {
			return cram_;
		}
		const std::array<u8, 16> &registers() const {
			return regs_;
		}
		// RGBA8888 picture of the last completed frame (256 x displayHeight).
		const std::vector<u32> &framebuffer() const {
			return framebuffer_;
		}
		int framebufferWidth() const {
			return kScreenWidth;
		}
		int framebufferHeight() const {
			return renderedHeight_;
		}
		u32 frameCount() const {
			return frameCount_;
		}

	private:
		void renderLine(int line);
		void renderMode4Line(int line, int visibleHeight);
		u32 colorFromCram(u32 index) const;
		u8 readVram(u32 address) const {
			return vram_[address & (kVramSize - 1)];
		}
		// Four bitplanes form the 4-bit colour index (plane 0 = bit 0).
		u8 patternPixel(u32 plane0, u32 plane1, u32 plane2, u32 plane3) const {
			return static_cast<u8>(plane0 | (plane1 << 1) | (plane2 << 2) | (plane3 << 3));
		}
		u32 nameTableBase() const;
		u32 patternBase() const;
		u32 spritePatternBase() const;
		u32 spriteTableBase() const;

	private:
		std::array<u8, kVramSize> vram_ {};
		std::array<u8, kCramSize> cram_ {};
		std::array<u8, 16> regs_ {};

		u16 address_ = 0;
		u8 code_ = 0;
		u8 readBuffer_ = 0;
		u8 addressLow_ = 0;
		bool latch_ = false;

		bool framePending_ = false;
		bool linePending_ = false;
		bool spriteOverflow_ = false;
		bool spriteCollision_ = false;
		u8 lineCounter_ = 0;
		int line_ = 0;
		int activeLine_ = 0;
		bool pal_ = false;
		u32 frameCount_ = 0;

		std::vector<u32> framebuffer_;
		int renderedHeight_ = 192;
	};

} // namespace RetroRecomp::mastersystem
