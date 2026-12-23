#include "core/mastersystem/hardware/vdp.h"

#include <algorithm>
#include <cstring>

namespace RetroRecomp::mastersystem {

	namespace {
		constexpr u8 kRegMode1 = 0;
		constexpr u8 kRegMode2 = 1;
		constexpr u8 kRegNameTable = 2;
		constexpr u8 kRegColorTable = 3;
		constexpr u8 kRegPattern = 4;
		constexpr u8 kRegSpriteTable = 5;
		constexpr u8 kRegSpritePattern = 6;
		constexpr u8 kRegBackdrop = 7;
		constexpr u8 kRegScrollX = 8;
		constexpr u8 kRegScrollY = 9;
		constexpr u8 kRegLineCounter = 10;
	} // namespace

	SmsVdp::SmsVdp() {
		reset();
	}

	void SmsVdp::reset() {
		vram_.fill(0);
		cram_.fill(0);
		regs_.fill(0);
		address_ = 0;
		code_ = 0;
		readBuffer_ = 0;
		addressLow_ = 0;
		latch_ = false;
		framePending_ = false;
		linePending_ = false;
		spriteOverflow_ = false;
		spriteCollision_ = false;
		lineCounter_ = 0;
		line_ = 0;
		frameCount_ = 0;
		renderedHeight_ = 192;
		framebuffer_.assign(static_cast<size_t>(kScreenWidth) * kMaxScreenHeight, 0xFF000000u);
	}

	int SmsVdp::displayHeight() const {
		if ((regs_[kRegMode2] & 0x08) != 0) {
			return 240;
		}
		if ((regs_[kRegMode2] & 0x10) != 0) {
			return 224;
		}
		return 192;
	}

	u32 SmsVdp::nameTableBase() const {
		// Name-table address = (3800h + row*64) & nt_mask, with the register
		// bits acting as a mask over address bits 10-13 (SMS1 315-5124). The
		// mask also mirrors tile rows when upper bits are zero.
		if (displayHeight() != 192) {
			return (0x3700u & (~0x3C00u ^ (static_cast<u32>(regs_[kRegNameTable]) << 10))) & 0xFFFFu;
		}
		return 0x3800u;
	}

	u32 SmsVdp::patternBase() const {
		return static_cast<u32>(regs_[kRegPattern] & 0x04) << 11;
	}

	u32 SmsVdp::spritePatternBase() const {
		return static_cast<u32>(regs_[kRegSpritePattern] & 0x04) << 11;
	}

	u32 SmsVdp::spriteTableBase() const {
		return static_cast<u32>(regs_[kRegSpriteTable] & 0x7E) << 7;
	}

	u8 SmsVdp::statusByte() const {
		u8 status = 0;
		if (framePending_) {
			status |= 0x80;
		}
		// On the Master System bit 6 reports both a sprite overflow and a
		// pending line interrupt; they share the one status bit.
		if (spriteOverflow_ || linePending_) {
			status |= 0x40;
		}
		if (spriteCollision_) {
			status |= 0x20;
		}
		status |= 0x1F; // unused bits read high on SMS hardware
		if (pal_) {
			status |= 0x01; // bit 0 is the PAL/NTSC flag
		}
		return status;
	}

	bool SmsVdp::irqLine() const {
		const bool frameIrq = framePending_ && (regs_[kRegMode2] & 0x20) != 0;
		const bool lineIrq = linePending_ && (regs_[kRegMode1] & 0x10) != 0;
		return frameIrq || lineIrq;
	}

	u8 SmsVdp::readData() {
		const u8 value = readBuffer_;
		readBuffer_ = readVram(address_);
		address_ = static_cast<u16>((address_ + 1) & (kVramSize - 1));
		latch_ = false;
		return value;
	}

	void SmsVdp::writeData(u8 value) {
		if (code_ == 3) {
			cram_[address_ & (kCramSize - 1)] = value;
		} else {
			vram_[address_ & (kVramSize - 1)] = value;
			readBuffer_ = value;
		}
		address_ = static_cast<u16>((address_ + 1) & (kVramSize - 1));
		latch_ = false;
	}

	u8 SmsVdp::readControl() {
		const u8 status = statusByte();
		framePending_ = false;
		linePending_ = false;
		spriteOverflow_ = false;
		spriteCollision_ = false;
		latch_ = false;
		return status;
	}

	void SmsVdp::writeControl(u8 value) {
		if (!latch_) {
			addressLow_ = value;
			latch_ = true;
			return;
		}
		latch_ = false;
		code_ = static_cast<u8>((value >> 6) & 0x03);
		address_ = static_cast<u16>(((static_cast<u16>(value) & 0x3F) << 8) | addressLow_);
		if (code_ == 2) {
			// Register write: low byte is the data, high bits select register.
			const u8 reg = static_cast<u8>((address_ >> 8) & 0x0F);
			if (reg < regs_.size()) {
				regs_[reg] = addressLow_;
			}
		} else if (code_ == 0) {
			// Prime the read buffer and increment.
			readBuffer_ = readVram(address_);
			address_ = static_cast<u16>((address_ + 1) & (kVramSize - 1));
		}
	}

	u8 SmsVdp::vCounter() const {
		// Documented V counter ranges (Charles MacDonald, msvdp):
		//   NTSC 192: 00-DA then D5-FF      NTSC 224: 00-EA then E5-FF
		//   NTSC 240: 00-FF then 00-06     PAL 192:  00-F2 then BA-FF
		//   PAL 224:  00-FF, 00-02, CA-FF  PAL 240:  00-FF, 00-0A, D2-FF
		const int line = activeLine_;
		const int height = displayHeight();
		if (!pal_) {
			if (height == 192) {
				return static_cast<u8>(line < 219 ? line : 0xD5 + (line - 219));
			}
			if (height == 224) {
				return static_cast<u8>(line < 235 ? line : 0xE5 + (line - 235));
			}
			return static_cast<u8>(line & 0xFF);
		}
		if (height == 192) {
			return static_cast<u8>(line < 243 ? line : 0xBA + (line - 243));
		}
		if (height == 224) {
			if (line < 256) {
				return static_cast<u8>(line);
			}
			if (line < 259) {
				return static_cast<u8>(line - 256);
			}
			return static_cast<u8>(0xCA + (line - 259));
		}
		if (line < 256) {
			return static_cast<u8>(line);
		}
		if (line < 267) {
			return static_cast<u8>(line - 256);
		}
		return static_cast<u8>(0xD2 + (line - 267));
	}

	bool SmsVdp::stepLine() {
		const int visible = displayHeight();
		bool vblankStarted = false;
		activeLine_ = line_;

		if (line_ == visible) {
			framePending_ = true;
			vblankStarted = true;
		}

		// Line interrupt counter: loaded with R10 outside the active display,
		// decremented on lines 0..visible inclusive; underflow reloads R10 and
		// raises the pending line interrupt.
		if (line_ <= visible) {
			if (lineCounter_ == 0) {
				lineCounter_ = regs_[kRegLineCounter];
				linePending_ = true;
			} else {
				--lineCounter_;
			}
		} else {
			lineCounter_ = regs_[kRegLineCounter];
		}

		if (line_ < visible) {
			renderLine(line_);
		}

		++line_;
		if (line_ >= linesPerFrame()) {
			line_ = 0;
			++frameCount_;
		}
		return vblankStarted;
	}

	u32 SmsVdp::colorFromCram(u32 index) const {
		const u8 value = static_cast<u8>(cram_[index & (kCramSize - 1)] & 0x3F);
		const u32 r = static_cast<u32>(value & 0x03) * 85u;
		const u32 g = static_cast<u32>((value >> 2) & 0x03) * 85u;
		const u32 b = static_cast<u32>((value >> 4) & 0x03) * 85u;
		return 0xFF000000u | (r << 16) | (g << 8) | b;
	}

	void SmsVdp::renderLine(int line) {
		const int visible = displayHeight();
		if (line >= visible) {
			return;
		}
		if (framebuffer_.size() < static_cast<size_t>(kScreenWidth) * static_cast<size_t>(visible)) {
			framebuffer_.assign(static_cast<size_t>(kScreenWidth) * static_cast<size_t>(visible), 0xFF000000u);
		}
		renderedHeight_ = visible;
		u32* row = framebuffer_.data() + static_cast<size_t>(line) * kScreenWidth;

		const u32 backdrop = colorFromCram(16u + (regs_[kRegBackdrop] & 0x0F));
		const bool displayEnabled = (regs_[kRegMode2] & 0x40) != 0;
		const bool mode4 = (regs_[kRegMode1] & 0x04) != 0;
		if (!displayEnabled || !mode4) {
			std::fill(row, row + kScreenWidth, backdrop);
			return;
		}
		renderMode4Line(line, visible);
	}

	void SmsVdp::renderMode4Line(int line, int visibleHeight) {
		u32* row = framebuffer_.data() + static_cast<size_t>(line) * kScreenWidth;
		const u32 backdrop = colorFromCram(16u + (regs_[kRegBackdrop] & 0x0F));

		// --- Background ---
		const u32 ntBase = (visibleHeight == 192) ? 0x3800u : 0x3700u;
		// SMS1 pattern addressing is a mask, not a base: bitplanes 0/1 take
		// their tile-index bits 1-8 from register 3, bitplanes 2/3 take bits
		// 6-8 from register 4. Tile bit 0 (resp. bits 0-5) always pass.
		const u32 mask01 = 0x001u | (static_cast<u32>(regs_[kRegColorTable]) << 1);
		const u32 mask23 = 0x03Fu | (static_cast<u32>(regs_[kRegPattern] & 0x07u) << 6);
		const u16 nameMask = static_cast<u16>(~0x3C00 ^ (static_cast<u32>(regs_[kRegNameTable]) << 10));
		const int scrollY = regs_[kRegScrollY];
		const int scrollX = regs_[kRegScrollX];
		int bgY = (line + scrollY) & 0xFF;
		if (visibleHeight == 192) {
			bgY %= 224;
		}
		const int bgRow = bgY >> 3;
		const int fineY = bgY & 7;

		u8 bgColor[kScreenWidth] {};
		bool bgPriority[kScreenWidth] {};
		for (int x = 0; x < kScreenWidth; ++x) {
			const int xx = (x + scrollX) & 0xFF;
			const int col = xx >> 3;
			const int fineX = xx & 7;
			const size_t entryAddr = static_cast<size_t>(((ntBase + static_cast<u32>(bgRow) * 64u + static_cast<u32>(col) * 2u) & nameMask) & (kVramSize - 1));
			const u16 entry = static_cast<u16>(vram_[entryAddr] | (vram_[(entryAddr + 1) & (kVramSize - 1)] << 8));
			const u32 tile = entry & 0x1FF;
			const int tileY = (entry & 0x400) ? (7 - fineY) : fineY;
			const int tileX = (entry & 0x200) ? (7 - fineX) : fineX;
			const size_t patternAddr01 = static_cast<size_t>((tile & mask01) * 32u + static_cast<u32>(tileY) * 4u) & (kVramSize - 1);
			const size_t patternAddr23 = static_cast<size_t>((tile & mask23) * 32u + static_cast<u32>(tileY) * 4u) & (kVramSize - 1);
			const u8 p0 = static_cast<u8>((vram_[patternAddr01] >> (7 - tileX)) & 1);
			const u8 p1 = static_cast<u8>((vram_[(patternAddr01 + 1) & (kVramSize - 1)] >> (7 - tileX)) & 1);
			const u8 p2 = static_cast<u8>((vram_[(patternAddr23 + 2) & (kVramSize - 1)] >> (7 - tileX)) & 1);
			const u8 p3 = static_cast<u8>((vram_[(patternAddr23 + 3) & (kVramSize - 1)] >> (7 - tileX)) & 1);
			const u8 color = patternPixel(p0, p1, p2, p3);
			bgColor[x] = static_cast<u8>(color | ((entry & 0x800) ? 16 : 0));
			bgPriority[x] = (entry & 0x1000) != 0;
		}

		// --- Sprites ---
		const u32 sat = spriteTableBase();
		const u32 spritePattern = spritePatternBase();
		const bool tall = (regs_[kRegMode2] & 0x02) != 0;
		const bool zoom = (regs_[kRegMode2] & 0x01) != 0;
		const bool shiftLeft = (regs_[kRegMode1] & 0x08) != 0;
		const int spriteHeight = tall ? 16 : 8;
		const int zoomY = zoom ? 2 : 1;
		const int zoomX = zoom ? 2 : 1;

		struct BufferEntry {
			int index;
			int x;
			u8 tile;
		};
		BufferEntry buffer[8] {};
		int bufferCount = 0;

		for (int i = 0; i < 64; ++i) {
			const u8 spriteY = vram_[(sat + static_cast<u32>(i)) & (kVramSize - 1)];
			if (spriteY == 0xD0 && visibleHeight == 192) {
				break;
			}
			const int top = static_cast<int>(spriteY) + 1;
			const int height = spriteHeight * zoomY;
			if (line < top || line >= top + height) {
				continue;
			}
			if (bufferCount < 8) {
				buffer[bufferCount].index = i;
				buffer[bufferCount].x = vram_[(sat + 0x80u + static_cast<u32>(i) * 2u) & (kVramSize - 1)];
				buffer[bufferCount].tile = vram_[(sat + 0x81u + static_cast<u32>(i) * 2u) & (kVramSize - 1)];
				++bufferCount;
			} else {
				spriteOverflow_ = true;
				break;
			}
		}

		u8 spriteColor[kScreenWidth] {};
		bool spriteOpaque[kScreenWidth] {};
		// Higher table entries have lower priority: draw them first so earlier
		// entries overwrite, and record any overlap as a collision.
		for (int b = bufferCount - 1; b >= 0; --b) {
			const BufferEntry &entry = buffer[b];
			int x = entry.x;
			if (shiftLeft) {
				x -= 8;
			}
			const int spriteLine = (line - (static_cast<int>(vram_[(sat + static_cast<u32>(entry.index)) & (kVramSize - 1)]) + 1)) / zoomY;
			int tile = entry.tile;
			int tileY = spriteLine;
			if (tall && tileY >= 8) {
				tile = (tile & 0xFE) + 1;
				tileY -= 8;
			} else if (tall) {
				tile &= 0xFE;
			}
			for (int px = 0; px < 8; ++px) {
				for (int zx = 0; zx < zoomX; ++zx) {
					const int sx = x + px * zoomX + zx;
					if (sx < 0 || sx >= kScreenWidth) {
						continue;
					}
					const int tileX = px;
					const size_t patternAddr = static_cast<size_t>(spritePattern + static_cast<u32>(tile) * 32u + static_cast<u32>(tileY) * 4u) & (kVramSize - 1);
					const u8 p0 = static_cast<u8>((vram_[patternAddr] >> (7 - tileX)) & 1);
					const u8 p1 = static_cast<u8>((vram_[(patternAddr + 1) & (kVramSize - 1)] >> (7 - tileX)) & 1);
					const u8 p2 = static_cast<u8>((vram_[(patternAddr + 2) & (kVramSize - 1)] >> (7 - tileX)) & 1);
					const u8 p3 = static_cast<u8>((vram_[(patternAddr + 3) & (kVramSize - 1)] >> (7 - tileX)) & 1);
					const u8 color = patternPixel(p0, p1, p2, p3);
					if (color == 0) {
						continue;
					}
					if (spriteOpaque[sx]) {
						spriteCollision_ = true;
					} else {
						spriteOpaque[sx] = true;
						spriteColor[sx] = static_cast<u8>(16u + color);
					}
				}
			}
		}

		// --- Compose ---
		const bool blankLeft = (regs_[kRegMode1] & 0x20) != 0;
		for (int x = 0; x < kScreenWidth; ++x) {
			if (blankLeft && x < 8) {
				row[x] = backdrop;
				continue;
			}
			const u8 bg = bgColor[x];
			const u8 sp = spriteColor[x];
			const bool bgIndexZero = (bg & 0x0F) == 0;
			bool useSprite = spriteOpaque[x] && (!bgPriority[x] || bgIndexZero);
			row[x] = useSprite ? colorFromCram(sp) : colorFromCram(bg);
		}
	}

} // namespace RetroRecomp::mastersystem
