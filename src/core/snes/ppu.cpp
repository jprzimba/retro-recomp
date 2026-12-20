#include "core/snes/ppu.h"
#include <algorithm>
#include <array>
#include <cstring>

namespace RetroRecomp::snes {

	SnesPpu::SnesPpu() {
		reset();
	}

	void SnesPpu::reset() {
		vram_.assign(0x10000, 0);
		cgram_.assign(256, 0);
		oam_.assign(544, 0);
		inidisp_ = 0x80;
		obsel_ = 0;
		oamAddrLow_ = oamAddrHigh_ = 0;
		oamAddr_ = 0;
		oamLatch_ = 0;
		bgmode_ = 0;
		mosaic_ = 0;
		std::memset(bgsc_, 0, sizeof bgsc_);
		bg12nba_ = bg34nba_ = 0;
		std::memset(scroll_, 0, sizeof scroll_);
		for (auto &rowSc : prevLineScroll_) {
			rowSc.fill(0);
		}
		sceneMotionValid_ = false;
		ofsPrev1_ = ofsPrev2_ = 0;
		m7sel_ = 0;
		std::memset(m7_, 0, sizeof m7_);
		m7Hofs_ = m7Vofs_ = 0;
		m7Prev_ = 0;
		vmain_ = 0;
		vramAddr_ = 0;
		vramReadBuffer_ = 0;
		cgramAddr_ = 0;
		cgramHighLatch_ = false;
		cgramLatch_ = 0;
		w12sel_ = w34sel_ = wobjsel_ = 0;
		std::memset(wh_, 0, sizeof wh_);
		wbglog_ = wobjlog_ = 0;
		tm_ = ts_ = tmw_ = tsw_ = 0;
		cgwsel_ = cgadsub_ = coldata_ = 0;
		fixedR_ = fixedG_ = fixedB_ = 0;
		setini_ = 0;
		inVBlank_ = false;
		scanline_ = 0;
		hCounter_ = vCounter_ = 0;
		counterHigh_ = false;
		field_ = false;
		cgramReadHigh_ = false;
		cgramReadLatch_ = 0;
		mpyResult_ = 0;
	}

	void SnesPpu::saveRegSnapshot(SnesPpuRegSnapshot &s) const {
		s.inidisp = inidisp_;
		s.obsel = obsel_;
		s.bgmode = bgmode_;
		s.mosaic = mosaic_;
		std::memcpy(s.bgsc, bgsc_, sizeof bgsc_);
		s.bg12nba = bg12nba_;
		s.bg34nba = bg34nba_;
		std::memcpy(s.scroll, scroll_, sizeof scroll_);
		s.ofsPrev1 = ofsPrev1_;
		s.ofsPrev2 = ofsPrev2_;
		s.m7sel = m7sel_;
		std::memcpy(s.m7, m7_, sizeof m7_);
		s.m7Hofs = m7Hofs_;
		s.m7Vofs = m7Vofs_;
		s.m7Prev = m7Prev_;
		s.w12sel = w12sel_;
		s.w34sel = w34sel_;
		s.wobjsel = wobjsel_;
		std::memcpy(s.wh, wh_, sizeof wh_);
		s.wbglog = wbglog_;
		s.wobjlog = wobjlog_;
		s.tm = tm_;
		s.ts = ts_;
		s.tmw = tmw_;
		s.tsw = tsw_;
		s.cgwsel = cgwsel_;
		s.cgadsub = cgadsub_;
		s.coldata = coldata_;
		s.fixedR = fixedR_;
		s.fixedG = fixedG_;
		s.fixedB = fixedB_;
		s.setini = setini_;
	}

	void SnesPpu::restoreRegSnapshot(const SnesPpuRegSnapshot &s) {
		inidisp_ = s.inidisp;
		obsel_ = s.obsel;
		bgmode_ = s.bgmode;
		mosaic_ = s.mosaic;
		std::memcpy(bgsc_, s.bgsc, sizeof bgsc_);
		bg12nba_ = s.bg12nba;
		bg34nba_ = s.bg34nba;
		std::memcpy(scroll_, s.scroll, sizeof scroll_);
		ofsPrev1_ = s.ofsPrev1;
		ofsPrev2_ = s.ofsPrev2;
		m7sel_ = s.m7sel;
		std::memcpy(m7_, s.m7, sizeof m7_);
		m7Hofs_ = s.m7Hofs;
		m7Vofs_ = s.m7Vofs;
		m7Prev_ = s.m7Prev;
		w12sel_ = s.w12sel;
		w34sel_ = s.w34sel;
		wobjsel_ = s.wobjsel;
		std::memcpy(wh_, s.wh, sizeof wh_);
		wbglog_ = s.wbglog;
		wobjlog_ = s.wobjlog;
		tm_ = s.tm;
		ts_ = s.ts;
		tmw_ = s.tmw;
		tsw_ = s.tsw;
		cgwsel_ = s.cgwsel;
		cgadsub_ = s.cgadsub;
		coldata_ = s.coldata;
		fixedR_ = s.fixedR;
		fixedG_ = s.fixedG;
		fixedB_ = s.fixedB;
		setini_ = s.setini;
	}

	u16 SnesPpu::mapVramWord(u16 w) const {
		// $2115 bits 3-2 select the address translation (0=none, 8/9/10-bit
		// rotate); bits 1-0 select the increment step.
		switch ((vmain_ >> 2) & 3) {
			case 1:
				return static_cast<u16>((w & 0xFF00) | ((w & 0x001F) << 3) | ((w >> 5) & 0x0007));
			case 2:
				return static_cast<u16>((w & 0xFE00) | ((w & 0x003F) << 3) | ((w >> 6) & 0x0007));
			case 3:
				return static_cast<u16>((w & 0xFC00) | ((w & 0x007F) << 3) | ((w >> 7) & 0x0007));
			default:
				return w;
		}
	}

	void SnesPpu::incrementVram() {
		const u8 amount = static_cast<u8>(vmain_ & 3);
		const u16 inc = amount == 0 ? 1 : (amount == 1 ? 32 : 128);
		vramAddr_ = static_cast<u16>(vramAddr_ + inc);
	}

	void SnesPpu::writeVram(u8 reg, u8 value) {
		const u16 mapped = mapVramWord(vramAddr_);
		const u16 byteAddr = static_cast<u16>(mapped << 1);
		const bool high = reg == 0x19;
		vram_[(byteAddr + (high ? 1 : 0)) & 0xFFFF] = value;
		const bool incrementAfterHigh = (vmain_ & 0x80) != 0;
		if (high == incrementAfterHigh) {
			incrementVram();
		}
	}

	u8 SnesPpu::readVram(u8 reg) {
		const bool high = reg == 0x3A;
		const u8 value = static_cast<u8>(high ? (vramReadBuffer_ >> 8) : (vramReadBuffer_ & 0xFF));
		const bool incrementAfterHigh = (vmain_ & 0x80) != 0;
		if (high == incrementAfterHigh) {
			// Hardware prefetches the word at the CURRENT address before
			// incrementing, so the next low/high pair reads the next word while
			// this pair still returned the previous prefetch buffer. Games such
			// as Donkey Kong Country prime this with a dummy 16-bit read of
			// $2139 before copying VRAM to WRAM.
			updateVramReadBuffer();
			incrementVram();
		}
		return value;
	}

	void SnesPpu::updateVramReadBuffer() {
		const u16 mapped = mapVramWord(vramAddr_);
		const u16 byteAddr = static_cast<u16>(mapped << 1);
		vramReadBuffer_ = static_cast<u16>(vram_[byteAddr] | (static_cast<u16>(vram_[(byteAddr + 1) & 0xFFFF]) << 8));
	}

	void SnesPpu::writeCgram(u8 value) {
		if (!cgramHighLatch_) {
			cgramLatch_ = value;
			cgramHighLatch_ = true;
		} else {
			cgram_[cgramAddr_ & 0xFF] = static_cast<u16>((cgramLatch_ | (value << 8)) & 0xFFFF);
			cgramAddr_ = static_cast<u8>(cgramAddr_ + 1);
			cgramHighLatch_ = false;
		}
	}

	u8 SnesPpu::readCgram() {
		const u16 color = cgram_[cgramAddr_ & 0xFF];
		if (!cgramReadHigh_) {
			cgramReadHigh_ = true;
			return static_cast<u8>(color & 0xFF);
		}
		cgramReadHigh_ = false;
		cgramAddr_ = static_cast<u8>(cgramAddr_ + 1);
		return static_cast<u8>(color >> 8);
	}

	void SnesPpu::reloadOamAddress() {
		// OAMADDL/H hold the 9-bit word reload value; the internal 10-bit byte
		// address is loaded with the value shifted left one bit (even byte).
		// Address bits 9..5 above the main table mirror the 32-byte high table
		// (OAM byte addresses 0x220..0x3FF mirror 0x200..0x21F). Hardware
		// reloads this at the start of VBlank (when not in force-blank) and on
		// the falling edge of force-blank; games that stream a full 544-byte
		// OAM DMA every VBlank without rewriting $2102/$2103 depend on it.
		oamAddr_ = static_cast<u16>((((static_cast<u16>(oamAddrHigh_ & 1) << 8) | oamAddrLow_) << 1) & 0x3FF);
	}

	void SnesPpu::writeOam(u8 value) {
		// Fullsnes OAMDATA byte-addressed semantics: even addresses below
		// 0x200 latch the low byte, odd addresses below 0x200 commit the word,
		// and any address >= 0x200 writes the mirrored high-table byte directly.
		if (oamAddr_ >= 0x200) {
			oam_[0x200 + (oamAddr_ & 0x1F)] = value;
		} else if ((oamAddr_ & 1) == 0) {
			oamLatch_ = value;
		} else {
			oam_[static_cast<size_t>(oamAddr_) & 0x1FE] = oamLatch_;
			oam_[static_cast<size_t>(oamAddr_) & 0x1FF] = value;
		}
		oamAddr_ = static_cast<u16>((oamAddr_ + 1) & 0x3FF);
	}

	u8 SnesPpu::readOam() {
		const u16 idx = (oamAddr_ >= 0x200) ? static_cast<u16>(0x200 + (oamAddr_ & 0x1F))
											: static_cast<u16>(oamAddr_ & 0x1FF);
		const u8 value = oam_[idx];
		oamAddr_ = static_cast<u16>((oamAddr_ + 1) & 0x3FF);
		return value;
	}

	void SnesPpu::writeReg(u8 reg, u8 value) {
		switch (reg) {
			case 0x00: {
				const bool wasForced = forcedBlank();
				inidisp_ = value;
				// Clearing force-blank (1->0 on bit 7) reloads the internal OAM
				// byte address from the $2102/$2103 reload value (Fullsnes OAM
				// address reset); leaving it parked in the high table after a
				// 544-byte stream would leave the main sprite table stale.
				if (wasForced && !forcedBlank()) {
					reloadOamAddress();
				}
				break;
			}
			case 0x01:
				obsel_ = value;
				break;
			case 0x02:
				oamAddrLow_ = value;
				reloadOamAddress();
				break;
			case 0x03:
				oamAddrHigh_ = value;
				reloadOamAddress();
				break;
			case 0x04:
				writeOam(value);
				break;
			case 0x05:
				bgmode_ = value;
				break;
			case 0x06:
				mosaic_ = value;
				break;
			case 0x07:
			case 0x08:
			case 0x09:
			case 0x0A:
				bgsc_[reg - 0x07] = value;
				break;
			case 0x0B:
				bg12nba_ = value;
				break;
			case 0x0C:
				bg34nba_ = value;
				break;
			case 0x0D:
			case 0x0E:
			case 0x0F:
			case 0x10:
			case 0x11:
			case 0x12:
			case 0x13:
			case 0x14: {
				const int idx = reg - 0x0D;
				const bool horizontal = (idx & 1) == 0;
				if (horizontal) {
					scroll_[idx] = static_cast<u16>((static_cast<u16>(value) << 8) | (ofsPrev1_ & 0xF8) | (ofsPrev2_ & 0x07));
					ofsPrev1_ = value;
					ofsPrev2_ = value;
				} else {
					scroll_[idx] = static_cast<u16>((static_cast<u16>(value) << 8) | ofsPrev1_);
					ofsPrev1_ = value;
				}
				// $210D/$210E also feed the independent Mode7 offset registers
				// through the shared M7_old latch (uses the previous byte across
				// $210D/$210E and $211B-$2120).
				if (reg == 0x0D) {
					m7Hofs_ = static_cast<u16>((static_cast<u16>(value) << 8) | m7Prev_);
					m7Prev_ = value;
				} else if (reg == 0x0E) {
					m7Vofs_ = static_cast<u16>((static_cast<u16>(value) << 8) | m7Prev_);
					m7Prev_ = value;
				}
				break;
			}
			case 0x15:
				vmain_ = value;
				break;
			case 0x16:
				vramAddr_ = static_cast<u16>((vramAddr_ & 0xFF00) | value);
				updateVramReadBuffer();
				break;
			case 0x17:
				vramAddr_ = static_cast<u16>((vramAddr_ & 0x00FF) | (static_cast<u16>(value) << 8));
				updateVramReadBuffer();
				break;
			case 0x18:
			case 0x19:
				writeVram(reg, value);
				break;
			case 0x1A:
				m7sel_ = value;
				break;
			case 0x1B:
			case 0x1C:
			case 0x1D:
			case 0x1E:
			case 0x1F:
			case 0x20: {
				const int idx = reg - 0x1B;
				m7_[idx] = static_cast<u16>((static_cast<u16>(value) << 8) | m7Prev_);
				m7Prev_ = value;
				if (idx == 0 || idx == 1) {
					const s16 a = static_cast<s16>(m7_[0]);
					const s16 b = static_cast<s8>((m7_[1] >> 8) & 0xFF); // signed high byte of M7B
					mpyResult_ = static_cast<u32>(static_cast<s32>(a) * static_cast<s32>(b));
				}
				break;
			}
			case 0x21:
				cgramAddr_ = value;
				cgramHighLatch_ = false;
				break;
			case 0x22:
				writeCgram(value);
				break;
			case 0x23:
				w12sel_ = value;
				break;
			case 0x24:
				w34sel_ = value;
				break;
			case 0x25:
				wobjsel_ = value;
				break;
			case 0x26:
			case 0x27:
			case 0x28:
			case 0x29:
				wh_[reg - 0x26] = value;
				break;
			case 0x2A:
				wbglog_ = value;
				break;
			case 0x2B:
				wobjlog_ = value;
				break;
			case 0x2C:
				tm_ = value;
				break;
			case 0x2D:
				ts_ = value;
				break;
			case 0x2E:
				tmw_ = value;
				break;
			case 0x2F:
				tsw_ = value;
				break;
			case 0x30:
				cgwsel_ = value;
				break;
			case 0x31:
				cgadsub_ = value;
				break;
			case 0x32:
				coldata_ = value;
				if (value & 0x20) {
					fixedR_ = static_cast<u8>(value & 0x1F);
				}
				if (value & 0x40) {
					fixedG_ = static_cast<u8>(value & 0x1F);
				}
				if (value & 0x80) {
					fixedB_ = static_cast<u8>(value & 0x1F);
				}
				break;
			case 0x33:
				setini_ = value;
				break;
			default:
				break;
		}
	}

	u8 SnesPpu::stat78() const {
		// bit4 = frame rate (0=NTSC 60 Hz, 1=PAL 50 Hz); PPU2 version 2.
		return static_cast<u8>((field_ ? 0x80 : 0x00) | (pal_ ? 0x10 : 0x00) | 0x02);
	}

	u8 SnesPpu::readReg(u8 reg) {
		switch (reg) {
			case 0x34:
				return static_cast<u8>(mpyResult_ & 0xFF);
			case 0x35:
				return static_cast<u8>((mpyResult_ >> 8) & 0xFF);
			case 0x36:
				return static_cast<u8>((mpyResult_ >> 16) & 0xFF);
			case 0x37:
				// SnesMachine supplies the current raster H/V on SLHV via
				// latchHvCounters() before calling readReg(); reading SLHV only
				// resets the low/high read toggle and returns 0.
				counterHigh_ = false;
				return 0;
			case 0x38:
				return readOam();
			case 0x39:
				return readVram(0x39);
			case 0x3A:
				return readVram(0x3A);
			case 0x3B:
				return readCgram();
			case 0x3C: {
				const u8 v = counterHigh_ ? static_cast<u8>((hCounter_ >> 8) & 1) : static_cast<u8>(hCounter_ & 0xFF);
				counterHigh_ = !counterHigh_;
				return v;
			}
			case 0x3D: {
				const u8 v = counterHigh_ ? static_cast<u8>((vCounter_ >> 8) & 1) : static_cast<u8>(vCounter_ & 0xFF);
				counterHigh_ = !counterHigh_;
				return v;
			}
			case 0x3E:
				return stat77();
			case 0x3F:
				field_ = !field_;
				counterHigh_ = false;
				return stat78();
			default:
				return 0;
		}
	}

	u16 SnesPpu::cgramAt(u16 bgr) const {
		return cgram_[bgr & 0xFF];
	}

	u32 SnesPpu::colorToArgb(u16 bgr) const {
		// 5-bit to 8-bit expansion replicates the top bits (matches Snes9x).
		const u32 r5 = bgr & 0x1F;
		const u32 g5 = (bgr >> 5) & 0x1F;
		const u32 b5 = (bgr >> 10) & 0x1F;
		const u32 r = (r5 << 3) | (r5 >> 2);
		const u32 g = (g5 << 3) | (g5 >> 2);
		const u32 b = (b5 << 3) | (b5 >> 2);
		const u32 br = static_cast<u32>(brightness()) + 1; // 1..16
		const u32 r2 = std::min<u32>(255, (r * br) >> 4);
		const u32 g2 = std::min<u32>(255, (g * br) >> 4);
		const u32 b2 = std::min<u32>(255, (b * br) >> 4);
		return 0xFF000000u | (r2 << 16) | (g2 << 8) | b2;
	}

	bool SnesPpu::sampleBg(int bg, int x, int y, u16 &colorOut, int &scoreOut) const {
		const int mode = bgmode_ & 7;
		int bpp = 0;
		if (mode == 0) {
			bpp = 2;
		} else if (mode == 1) {
			bpp = bg < 2 ? 4 : (bg == 2 ? 2 : 0);
		} else if (mode == 2) {
			bpp = bg < 2 ? 4 : 0;
		} else if (mode == 3) {
			bpp = bg == 0 ? 8 : (bg == 1 ? 4 : 0);
		} else if (mode == 4) {
			bpp = bg == 0 ? 8 : (bg == 1 ? 2 : 0);
		} else if (mode == 5) {
			bpp = bg == 0 ? 4 : (bg == 1 ? 2 : 0);
		} else if (mode == 6) {
			bpp = bg == 0 ? 4 : 0;
		} else if (mode == 7) {
			bpp = bg == 0 ? 8 : 0;
		}
		if (bpp == 0) {
			return false;
		}

		u16 hofs = scroll_[bg * 2] & 0x3FF;
		u16 vofs = scroll_[bg * 2 + 1] & 0x3FF;

		// Offset-per-tile (modes 2, 4, 6): BG3's tilemap holds per-column scroll
		// overrides instead of tiles. Mode 2/6 use row 0 for horizontal and row 1
		// (+8 pixels) for vertical overrides; mode 4 uses one row where bit 15
		// selects vertical vs horizontal. The leftmost visible tile column uses
		// the normal layer scroll; following 8-pixel tile columns map to BG3
		// entries starting at BG3HOFS/BG3VOFS (low 3 bits ignored).
		if ((mode == 2 || mode == 4 || mode == 6) && bg < 2) {
			const int fine = hofs & 7;
			const int column = (x + fine) >> 3; // 0 = leftmost tile (exempt)
			if (column >= 1) {
				const u8 bg3sc = bgsc_[2];
				const bool bg3Large = ((bgmode_ >> (4 + 2)) & 1) != 0;
				const int bg3Tile = bg3Large ? 16 : 8;
				const int bg3MapW = (bg3sc & 1) ? 64 : 32;
				const int bg3MapH = (bg3sc & 2) ? 64 : 32;
				const u32 bg3Base = static_cast<u32>(bg3sc & 0xFC) << 9;
				const u32 bg3ScreenByte = static_cast<u32>((bg3sc & 1) ? 0x800 : 0);
				auto readOffsetWord = [&](int hcoord, int vcoord) -> u16 {
					const int hx = hcoord & (bg3MapW * bg3Tile - 1);
					const int vy = vcoord & (bg3MapH * bg3Tile - 1);
					const int tx = hx / bg3Tile;
					const int ty = vy / bg3Tile;
					const int sx = tx >> 5, sy = ty >> 5;
					const u32 screenOffset = static_cast<u32>(sx) * bg3ScreenByte + static_cast<u32>(sy) * static_cast<u32>((bg3sc & 1) ? 0x1000 : 0x800);
					const u32 addr = (bg3Base + screenOffset + static_cast<u32>((ty & 31) * 32 + (tx & 31)) * 2) & 0xFFFF;
					return vramRead16(static_cast<u16>(addr));
				};
				const int bg3Hofs = scroll_[4];
				const int bg3Vofs = scroll_[5];
				const int hcoord = (column - 1) * 8 + bg3Hofs;
				const u16 hword = readOffsetWord(hcoord, bg3Vofs);
				const u16 validBit = static_cast<u16>(0x2000u << bg);
				if (mode == 4) {
					if (hword & validBit) {
						if (hword & 0x8000) {
							vofs = hword & 0x03FF; // vertical override
						} else {
							hofs = static_cast<u16>((hword & 0x03F8) | (hofs & 7));
						}
					}
				} else {
					if (hword & validBit) {
						hofs = static_cast<u16>((hword & 0x03F8) | (hofs & 7));
					}
					const u16 vword = readOffsetWord(hcoord, bg3Vofs + 8);
					if (vword & validBit) {
						vofs = vword & 0x03FF;
					}
				}
			}
		}

		if (mode == 7) {
			// Mode 7: 128x128 tilemap at even VRAM bytes (low byte = tile
			// number, the odd high byte region doubles as 8bpp tile pixel data).
			// Matrix centers/offsets are signed 13-bit pixel coordinates; the
			// hardware strips the low 6 bits before summing the matrix terms
			// (bsnes/ares runMode7 reference, used by Goro's intro logo in MK1).
			const int A = static_cast<s16>(m7_[0]);
			const int B = static_cast<s16>(m7_[1]);
			const int C = static_cast<s16>(m7_[2]);
			const int D = static_cast<s16>(m7_[3]);
			auto sign13 = [](int v) -> int {
				v &= 0x1FFF;
				return (v & 0x1000) ? (v - 0x2000) : v;
			};
			auto clip13 = [](int n) -> int {
				return (n & 0x2000) ? (n | ~1023) : (n & 1023);
			};
			const int hcenter = sign13(m7_[4]);
			const int vcenter = sign13(m7_[5]);
			const int hoffset = sign13(m7Hofs_);
			const int voffset = sign13(m7Vofs_);
			int sx = x;
			int sy = y;
			if (m7sel_ & 1) {
				sx = 255 - sx;
			}
			if (m7sel_ & 2) {
				sy = 255 - sy;
			}
			const int hcDiff = clip13(hoffset - hcenter);
			const int vcDiff = clip13(voffset - vcenter);
			const int originX = ((A * hcDiff) & ~63) + ((B * vcDiff) & ~63) + ((B * sy) & ~63) + (hcenter << 8);
			const int originY = ((C * hcDiff) & ~63) + ((D * vcDiff) & ~63) + ((D * sy) & ~63) + (vcenter << 8);
			const int pixelX = (originX + A * sx) >> 8;
			const int pixelY = (originY + C * sx) >> 8;
			const int paletteAddr = ((pixelY & 7) << 3) | (pixelX & 7);
			const int tileX = (pixelX >> 3) & 0x7F;
			const int tileY = (pixelY >> 3) & 0x7F;
			const int tileAddress = (tileY << 7) | tileX;
			const bool outOfBounds = ((pixelX | pixelY) & ~1023) != 0;
			const int repeat = (m7sel_ >> 6) & 3;
			const u8 chr = (repeat == 3 && outOfBounds) ? static_cast<u8>(0) : vram_[static_cast<u32>(tileAddress * 2) & 0xFFFF];
			const u8 color = (repeat == 2 && outOfBounds) ? static_cast<u8>(0) : vram_[static_cast<u32>(((chr << 6) | paletteAddr) * 2 + 1) & 0xFFFF];
			if (color == 0) {
				return false;
			}
			colorOut = color;
			// Mode 7 BG1 sits between OBJ priority 1 and OBJ priority 0.
			scoreOut = 45;
			return true;
		}

		const u8 bgsc = bgsc_[bg];
		const bool large = ((bgmode_ >> (4 + bg)) & 1) != 0;
		const int tileSize = large ? 16 : 8;
		const int mapW = (bgsc & 1) ? 64 : 32;
		const int mapH = (bgsc & 2) ? 64 : 32;
		const int pxCoord = (x + hofs) & (mapW * tileSize - 1);
		const int pyCoord = (y + vofs) & (mapH * tileSize - 1);
		const int tx = pxCoord / tileSize;
		const int ty = pyCoord / tileSize;
		const int sx = tx >> 5, sy = ty >> 5;
		const u32 baseByte = static_cast<u32>(bgsc & 0xFC) << 9;
		const u32 screenByte = static_cast<u32>((bgsc & 1) ? 0x800 : 0);
		const u32 screenOffset = static_cast<u32>(sx) * screenByte + static_cast<u32>(sy) * static_cast<u32>((bgsc & 1) ? 0x1000 : 0x800);
		const u32 entryAddr = (baseByte + screenOffset + static_cast<u32>((ty & 31) * 32 + (tx & 31)) * 2) & 0xFFFF;
		const u16 entry = vramRead16(static_cast<u16>(entryAddr));
		u16 tile = entry & 0x3FF;
		const u16 palette = (entry >> 10) & 7;
		const bool prio = (entry & 0x2000) != 0;
		const bool hflip = (entry & 0x4000) != 0;
		const bool vflip = (entry & 0x8000) != 0;
		int lx = pxCoord % tileSize;
		int ly = pyCoord % tileSize;
		if (hflip) {
			lx = tileSize - 1 - lx;
		}
		if (vflip) {
			ly = tileSize - 1 - ly;
		}
		const int gx = lx >> 3, gy = ly >> 3;
		const int px = lx & 7, py = ly & 7;
		if (large) {
			tile = static_cast<u16>((tile + gx + gy * 0x10) & 0x3FF);
		}
		u32 charBase = 0;
		if (bg == 0) {
			charBase = static_cast<u32>(bg12nba_ & 0x0F) << 13;
		} else if (bg == 1) {
			charBase = static_cast<u32>(bg12nba_ >> 4) << 13;
		} else if (bg == 2) {
			charBase = static_cast<u32>(bg34nba_ & 0x0F) << 13;
		} else {
			charBase = static_cast<u32>(bg34nba_ >> 4) << 13;
		}

		u8 color = 0;
		const int bit = 7 - px;
		if (bpp == 4) {
			const u32 tileAddr = (charBase + static_cast<u32>(tile) * 32) & 0xFFFF;
			const u8 p0 = vramRead8(static_cast<u16>((tileAddr + py * 2) & 0xFFFF));
			const u8 p1 = vramRead8(static_cast<u16>((tileAddr + py * 2 + 1) & 0xFFFF));
			const u8 p2 = vramRead8(static_cast<u16>((tileAddr + 16 + py * 2) & 0xFFFF));
			const u8 p3 = vramRead8(static_cast<u16>((tileAddr + 16 + py * 2 + 1) & 0xFFFF));
			color = static_cast<u8>(((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1) | (((p2 >> bit) & 1) << 2) | (((p3 >> bit) & 1) << 3));
			if (color == 0) {
				return false;
			}
			colorOut = static_cast<u16>(palette * 16 + color);
		} else if (bpp == 2) {
			const u32 tileAddr = (charBase + static_cast<u32>(tile) * 16) & 0xFFFF;
			const u8 p0 = vramRead8(static_cast<u16>((tileAddr + py * 2) & 0xFFFF));
			const u8 p1 = vramRead8(static_cast<u16>((tileAddr + py * 2 + 1) & 0xFFFF));
			color = static_cast<u8>(((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1));
			if (color == 0) {
				return false;
			}
			if (mode == 0) {
				const u16 base = bg == 0 ? 0x00 : (bg == 1 ? 0x20 : (bg == 2 ? 0x40 : 0x60));
				colorOut = static_cast<u16>(base + palette * 4 + color);
			} else {
				colorOut = static_cast<u16>(palette * 4 + color);
			}
		} else {
			const u32 tileAddr = (charBase + static_cast<u32>(tile) * 64) & 0xFFFF;
			for (int pl = 0; pl < 4; ++pl) {
				const u8 p0 = vramRead8(static_cast<u16>((tileAddr + pl * 16 + py * 2) & 0xFFFF));
				const u8 p1 = vramRead8(static_cast<u16>((tileAddr + pl * 16 + py * 2 + 1) & 0xFFFF));
				color |= static_cast<u8>((((p0 >> bit) & 1) << (pl * 2)) | (((p1 >> bit) & 1) << (pl * 2 + 1)));
			}
			if (color == 0) {
				return false;
			}
			colorOut = color;
		}

		if (mode == 1) {
			// Priority order (front -> back) from Fullsnes:
			//   e=0: 3AB2ab1C0c   e=1: C3AB2ab10c
			// digits = OBJ priority, uppercase/lowercase = tile priority 1/0.
			const bool bg3prio = (bgmode_ & 0x08) != 0;
			if (bg == 0) {
				scoreOut = prio ? 115 : 85;
			} else if (bg == 1) {
				scoreOut = prio ? 110 : 80;
			} else if (bg == 2) {
				scoreOut = bg3prio ? (prio ? 130 : 20) : (prio ? 50 : 20);
			} else {
				scoreOut = 5;
			}
		} else {
			// Priority order (front -> back) from Fullsnes for modes 0/2-7:
			//   OBJ3 > BG1.1 > BG2.1 > OBJ2 > BG1.0 > BG2.0 > OBJ1 >
			//   BG3.1 > BG4.1 > OBJ0 > BG3.0 > BG4.0 > Backdrop
			// OBJ priority 0 therefore sits behind every BG layer (Mortal Kombat
			// II's select-screen fade uses OBJ0 as a grey subscreen mask that must
			// not cover the BG1 portrait on the main screen).
			if (bg == 0) {
				scoreOut = prio ? 110 : 80;
			} else if (bg == 1) {
				scoreOut = prio ? 100 : 70;
			} else if (bg == 2) {
				scoreOut = prio ? 50 : 20;
			} else {
				scoreOut = prio ? 40 : 10;
			}
		}
		return true;
	}

	void SnesPpu::render(SnesFramebuffer &fb, const SnesPpuRegSnapshot* lineStates, const u16* lineCgram, const u8* lineOam) {
		SnesPpuRegSnapshot saved {};
		std::array<u16, 256> savedCgram {};
		const bool useLineCgram = lineCgram != nullptr;
		// Default to the full picture; the per-line loop narrows these bounds
		// when top/bottom rows are force-blanked (or brightness 0) and at least
		// one visible row remains. A completely blank frame keeps the full
		// extent so presentation never collapses to a zero-height rect.
		fb.activeTop = 0;
		fb.activeBottom = SnesFramebuffer::kHeight;
		fb.scene.reset(SnesFramebuffer::kWidth, SnesFramebuffer::kHeight);
		int firstActiveRow = SnesFramebuffer::kHeight;
		int lastActiveRow = -1;
		if (useLineCgram) {
			std::memcpy(savedCgram.data(), cgram_.data(), 256 * sizeof(u16));
		}
		if (lineStates) {
			saveRegSnapshot(saved);
			restoreRegSnapshot(lineStates[0]);
		} else if (forcedBlank() || brightness() == 0 || (bgmode_ & 7) > 7) {
			std::fill(fb.pixels.begin(), fb.pixels.end(), 0xFF000000u);
			sceneMotionValid_ = false;
			return;
		}
		const int mode = bgmode_ & 7;
		u16 fixedBgr = static_cast<u16>((fixedB_ << 10) | (fixedG_ << 5) | fixedR_);
		const bool useSubscreen = (cgwsel_ & 0x02) != 0;

		// Decode OAM once per frame instead of re-reading all 128 entries for
		// every pixel, and build a per-scanline active list below. This keeps the
		// same OAM order/priority semantics while making sprite-heavy scenes fast
		// enough for 60 Hz presentation.
		struct DecodedSprite {
			int sx = 0, sy = 0, w = 0, h = 0;
			int tileLow9 = 0;
			int baseX = 0, baseY = 0, bank = 0;
			u16 palette = 0;
			int score = 0;
			bool hflip = false, vflip = false;
		};
		std::array<DecodedSprite, 128> sprites {};
		static const u8 kSizes[8][4] = {
			{ 8, 8, 16, 16 },
			{ 8, 8, 32, 32 },
			{ 8, 8, 64, 64 },
			{ 16, 16, 32, 32 },
			{ 16, 16, 64, 64 },
			{ 32, 32, 64, 64 },
			{ 16, 32, 32, 64 },
			{ 16, 32, 32, 32 },
		};
		const u8 objSizeSel = static_cast<u8>((obsel_ >> 5) & 7);
		const int smallW = kSizes[objSizeSel][0], smallH = kSizes[objSizeSel][1];
		const int bigW = kSizes[objSizeSel][2], bigH = kSizes[objSizeSel][3];
		const u32 objBase = static_cast<u32>(obsel_ & 7) << 14;
		const u32 objGap = static_cast<u32>((obsel_ >> 3) & 3) << 13;
		// OBJ priority 0..3, interleaved with BG priority scores (see sampleBg).
		static const int kObjScore[4] = { 30, 60, 90, 120 };
		auto decodeSprites = [&](const u8* src) {
			for (int i = 0; i < 128; ++i) {
				const u8 xl = src[i * 4 + 0];
				const u8 yl = src[i * 4 + 1];
				const u8 tileLow = src[i * 4 + 2];
				const u8 attr = src[i * 4 + 3];
				const u8 hi = src[512 + (i >> 2)];
				const u8 shift = static_cast<u8>((i & 3) * 2);
				DecodedSprite &s = sprites[i];
				const int rawX = static_cast<int>(xl) | (((hi >> shift) & 1) << 8);
				// 9-bit OAM X uses two's-complement positions for 0x100..0x1FF, so
				// values like 0x1FC (-4) are partially visible wrapping at the left
				// edge (Mortal Kombat II's secret-intro Shao Kahn walks in this way).
				s.sx = (rawX & 0x100) ? (rawX - 0x200) : rawX;
				const bool large = ((hi >> (shift + 1)) & 1) != 0;
				// OAM VPos is 8-bit and wraps across the top of the screen:
				// VPos 251..255 place the sprite partly above line 0 so its lower
				// rows enter at the top (DKC2's top-row bananas sit at Y=251/255).
				// Effective top line is (VPos + 1) & 0xFF and row selection uses
				// modulo-256 comparison against the scanline.
				s.sy = (static_cast<int>(yl) + 1) & 0xFF;
				s.w = large ? bigW : smallW;
				s.h = large ? bigH : smallH;
				s.hflip = (attr & 0x40) != 0;
				s.vflip = (attr & 0x80) != 0;
				s.tileLow9 = tileLow | ((attr & 1) << 8);
				s.bank = s.tileLow9 & 0x100;
				s.baseX = s.tileLow9 & 0x0F;
				s.baseY = (s.tileLow9 >> 4) & 0x0F;
				s.palette = static_cast<u16>((attr >> 1) & 7);
				s.score = kObjScore[(attr >> 4) & 3];
			}
		};
		std::array<u8, 544> lastOam {};
		std::memcpy(lastOam.data(), lineOam ? lineOam : oam_.data(), lastOam.size());
		decodeSprites(lastOam.data());
		auto sampleSpritePixel = [&](int x, int y, const u8* rowList, int rowCount,
		                             u16 &colorOut, int &scoreOut) {
			bool found = false;
			int bestScore = -1;
			u16 bestColor = 0;
			int count = 0;
			for (int k = 0; k < rowCount; ++k) {
				const DecodedSprite &s = sprites[rowList[k]];
				if (x < s.sx || x >= s.sx + s.w) {
					continue;
				}
				if (++count > 32) {
					break;
				}
				int lx = x - s.sx;
				int ly = (y - s.sy) & 0xFF;
				if (ly >= s.h) {
					continue;
				}
				if (s.hflip) {
					lx = s.w - 1 - lx;
				}
				if (s.vflip) {
					ly = s.h - 1 - ly;
				}
				const int gx = lx >> 3, gy = ly >> 3;
				const int px = lx & 7, py = ly & 7;
				// OBJ tiles form a 16x32 grid: x wraps within the 16-tile row, y
				// wraps within the 16-tile half without carrying into the other half.
				const int tile = s.bank | (((s.baseY + gy) & 0x0F) << 4) | ((s.baseX + gx) & 0x0F);
				u32 charAddr = objBase;
				// Tile index 0x100..0x1FF selects the second OBJ pattern table:
				// its 0x100 bit contributes 0x2000 bytes through the tile index
				// and OBSEL bits 4-3 add the configured 8 KiB gap (Snes9x
				// DrawOBJS/CachedTile layout).
				if (tile & 0x100) {
					charAddr += objGap;
				}
				charAddr += static_cast<u32>(tile & 0x1FF) * 32;
				const int bit = 7 - px;
				const u32 ta = charAddr & 0xFFFF;
				const u8 p0 = vramRead8(static_cast<u16>((ta + py * 2) & 0xFFFF));
				const u8 p1 = vramRead8(static_cast<u16>((ta + py * 2 + 1) & 0xFFFF));
				const u8 p2 = vramRead8(static_cast<u16>((ta + 16 + py * 2) & 0xFFFF));
				const u8 p3 = vramRead8(static_cast<u16>((ta + 16 + py * 2 + 1) & 0xFFFF));
				const u8 color = static_cast<u8>(((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1) | (((p2 >> bit) & 1) << 2) | (((p3 >> bit) & 1) << 3));
				if (color == 0) {
					continue;
				}
				const u16 cg = static_cast<u16>(128 + s.palette * 16 + color);
				if (!found || s.score > bestScore) {
					found = true;
					bestScore = s.score;
					bestColor = cg;
				}
			}
			if (!found) {
				return false;
			}
			colorOut = bestColor;
			scoreOut = bestScore;
			return true;
		};

		// Each 2-bit window field: bit1 enables the window, bit0 selects the
		// inverted (outside) area. The final per-layer clip mask is true where
		// the layer is hidden (TMW/TSW enable clipping; window logic combines
		// window 1 and window 2 when both are enabled for that layer).
		auto windowSelected = [](int field, bool inside) {
			return (field & 1) ? !inside : inside;
		};
		auto combineWindow = [&windowSelected](int field1, int field2, bool inside1, bool inside2, int logic) {
			const bool en1 = (field1 & 2) != 0;
			const bool en2 = (field2 & 2) != 0;
			if (!en1 && !en2) {
				return false;
			}
			if (en1 && !en2) {
				return windowSelected(field1, inside1);
			}
			if (!en1 && en2) {
				return windowSelected(field2, inside2);
			}
			const bool a = windowSelected(field1, inside1);
			const bool b = windowSelected(field2, inside2);
			switch (logic & 3) {
				case 0:
					return a || b;
				case 1:
					return a && b;
				case 2:
					return a != b;
				default:
					return !(a != b);
			}
		};

		for (int y = 0; y < SnesFramebuffer::kHeight; ++y) {
			// SNES scanline 0 is the hidden line at the end of vblank; the 224
			// visible output rows correspond to PPU V-counter lines 1..224.
			const int srcY = y + 1;
			if (lineStates) {
				restoreRegSnapshot(lineStates[y]);
			}
			if (useLineCgram) {
				std::memcpy(cgram_.data(), lineCgram + static_cast<size_t>(y) * 256, 256 * sizeof(u16));
			}
			s16 rowMotionX[4] {};
			s16 rowMotionY[4] {};
			for (int bg = 0; bg < 4; ++bg) {
				const u16 curH = scroll_[bg * 2];
				const u16 curV = scroll_[bg * 2 + 1];
				if (sceneMotionValid_) {
					rowMotionX[bg] = static_cast<s16>(-sceneScrollDelta(curH, prevLineScroll_[y][bg * 2]));
					rowMotionY[bg] = static_cast<s16>(-sceneScrollDelta(curV, prevLineScroll_[y][bg * 2 + 1]));
				}
				prevLineScroll_[y][bg * 2] = curH;
				prevLineScroll_[y][bg * 2 + 1] = curV;
			}
			// COLDATA ($2132) can be updated per scanline by HDMA, so recompute
			// the fixed colour from the restored per-line registers.
			fixedBgr = static_cast<u16>((fixedB_ << 10) | (fixedG_ << 5) | fixedR_);
			if (forcedBlank() || brightness() == 0 || (bgmode_ & 7) > 7) {
				u32* blankRow = fb.pixels.data() + static_cast<size_t>(y * SnesFramebuffer::kWidth);
				std::fill(blankRow, blankRow + SnesFramebuffer::kWidth, 0xFF000000u);
				continue;
			}
			if (lineOam) {
				const u8* rowOam = lineOam + static_cast<size_t>(y) * 544;
				if (std::memcmp(rowOam, lastOam.data(), lastOam.size()) != 0) {
					std::memcpy(lastOam.data(), rowOam, lastOam.size());
					decodeSprites(lastOam.data());
				}
			}
			if (firstActiveRow == SnesFramebuffer::kHeight) {
				firstActiveRow = y;
			}
			lastActiveRow = y;
			const u8 wh0 = wh_[0];
			const u8 wh1 = wh_[1];
			const u8 wh2 = wh_[2];
			const u8 wh3 = wh_[3];
			std::array<u8, 128> rowSprites {};
			int rowSpriteCount = 0;
			// Sprite evaluation order follows OAM indices 0..127: lower OAM index
			// wins when two sprites share the same OBJ priority (Mega Man X's HUD
			// overlays the life-bar fill sprite with an empty/dark sprite at the
			// same coordinates, so this tie-break is visible).
			for (int i = 0; i < 128; ++i) {
				const DecodedSprite &s = sprites[i];
				if ((((srcY - s.sy) & 0xFF)) < s.h) {
					rowSprites[rowSpriteCount++] = static_cast<u8>(i);
				}
			}
			const bool inside1Valid = wh0 <= wh1;
			const bool inside2Valid = wh2 <= wh3;
			for (int x = 0; x < SnesFramebuffer::kWidth; ++x) {
				const bool inside1 = inside1Valid && wh0 <= x && x <= wh1;
				const bool inside2 = inside2Valid && wh2 <= x && x <= wh3;

				auto layerMasked = [&](int layer, int nibbleShift, u8 sel,
				                       u8 log, int logShift, u8 disable) {
					if (!(disable & (1 << layer))) {
						return false;
					}
					const int field1 = (sel >> nibbleShift) & 3;
					const int field2 = (sel >> (nibbleShift + 2)) & 3;
					return combineWindow(field1, field2, inside1, inside2, (log >> logShift) & 3);
				};
				auto bgMasked = [&](int bg, bool sub) {
					const u8 sel = bg < 2 ? w12sel_ : w34sel_;
					const int nibble = (bg & 1) ? 4 : 0;
					const u8 disable = sub ? tsw_ : tmw_;
					return layerMasked(bg, nibble, sel, wbglog_, bg * 2, disable);
				};
				auto objMasked = [&](bool sub) {
					const u8 disable = sub ? tsw_ : tmw_;
					return layerMasked(4, 0, wobjsel_, wobjlog_, 0, disable);
				};

				// --- main screen ---------------------------------------------
				int mainScore = -1;
				u16 mainCg = 0;
				int mainLayer = 5; // 0-3 BG1-4, 4 OBJ, 5 backdrop
				u8 layerMask = 0;
				for (int bg = 0; bg < 4; ++bg) {
					if (!(tm_ & (1 << bg)) || bgMasked(bg, false)) {
						continue;
					}
					u16 cg = 0;
					int score = 0;
					if (sampleBg(bg, x, srcY, cg, score)) {
						layerMask = static_cast<u8>(layerMask | (1u << bg));
						if (score > mainScore) {
							mainScore = score;
							mainCg = cg;
							mainLayer = bg;
						}
					}
				}
				if ((tm_ & 0x10) && !objMasked(false)) {
					u16 cg = 0;
					int score = 0;
					if (sampleSpritePixel(x, srcY, rowSprites.data(), rowSpriteCount, cg, score)) {
						layerMask = static_cast<u8>(layerMask | (1u << 4));
						if (mainScore < 0 || score >= mainScore) {
							mainScore = score;
							mainCg = cg;
							mainLayer = 4;
						}
					}
				}
				u16 bgr = mainScore >= 0 ? cgramAt(mainCg) : cgramAt(0);

				// --- colour math (main screen + subscreen/fixed colour) ------
				// MATH window: WOBJSEL high nibble, combined by WOBJLOG bits 3-2.
				const bool colorWindow = combineWindow((wobjsel_ >> 4) & 3, (wobjsel_ >> 6) & 3, inside1, inside2, (wobjlog_ >> 2) & 3);
				const int mm = (cgwsel_ >> 4) & 3;
				const bool mathPrevented = (mm == 3) || (mm == 1 && !colorWindow) || (mm == 2 && colorWindow);
				const int cc = (cgwsel_ >> 6) & 3;
				const bool clipToBlack = (cc == 3) || (cc == 1 && !colorWindow) || (cc == 2 && colorWindow);
				bool mathEnabled = !mathPrevented && ((cgadsub_ & (1 << mainLayer)) != 0);
				// CGADSUB bit 4 only enables math for OBJ palettes 4-7; OBJ
				// palette 0-3 pixels always show raw main-screen colours.
				if (mathEnabled && mainLayer == 4 && mainCg >= 128 && ((mainCg - 128) >> 4) < 4) {
					mathEnabled = false;
				}
				bool pixelMath = false;
				bool pixelHalf = false;
				if (mathEnabled) {
					pixelMath = true;
					if (clipToBlack) {
						bgr = 0;
					}
					u16 operand = fixedBgr;
					bool subWasPixel = false;
					if (useSubscreen) {
						int subScore = -1;
						u16 subCg = 0;
						for (int bg = 0; bg < 4; ++bg) {
							if (!(ts_ & (1 << bg)) || bgMasked(bg, true)) {
								continue;
							}
							u16 cg = 0;
							int score = 0;
							if (sampleBg(bg, x, srcY, cg, score) && score > subScore) {
								subScore = score;
								subCg = cg;
							}
						}
						if ((ts_ & 0x10) && !objMasked(true)) {
							u16 cg = 0;
							int score = 0;
							if (sampleSpritePixel(x, srcY, rowSprites.data(), rowSpriteCount, cg, score) && (subScore < 0 || score >= subScore)) {
								subScore = score;
								subCg = cg;
							}
						}
						// Subscreen backdrop is the COLDATA fixed colour.
						subWasPixel = subScore >= 0;
						operand = subWasPixel ? cgramAt(subCg) : fixedBgr;
					}
					const bool subtract = (cgadsub_ & 0x80) != 0;
					const bool half = (cgadsub_ & 0x40) != 0;
					pixelHalf = half;
					// With CGWSEL.1 (subscreen mode) + half, hardware halves
					// (Main +/- Sub) only where a real subscreen pixel exists.
					// When the subscreen is transparent it falls back to
					// Main +/- FixedColour WITHOUT halving (Snes9x MATHS1_2).
					// Without CGWSEL.1, half always halves Main +/- FixedColour.
					const bool halfMath = half && (!useSubscreen || subWasPixel);
					const int mr = bgr & 0x1F, mg = (bgr >> 5) & 0x1F, mb = (bgr >> 10) & 0x1F;
					const int sr = operand & 0x1F, sg = (operand >> 5) & 0x1F, sb = (operand >> 10) & 0x1F;
					int rr, rg, rb;
					if (!subtract) {
						rr = mr + sr;
						rg = mg + sg;
						rb = mb + sb;
						if (halfMath) {
							rr >>= 1;
							rg >>= 1;
							rb >>= 1;
						} else {
							rr = std::min(31, rr);
							rg = std::min(31, rg);
							rb = std::min(31, rb);
						}
					} else {
						rr = mr - sr;
						rg = mg - sg;
						rb = mb - sb;
						if (halfMath) {
							// Hardware clamps each channel at 0 before/after the
							// half divide: a negative subtraction result must not
							// wrap into the high bits of the packed colour (DKC's
							// BG2 trees are darkened with subtract-half fixed
							// colour, and low green values went white/blue).
							rr = std::max(0, rr) >> 1;
							rg = std::max(0, rg) >> 1;
							rb = std::max(0, rb) >> 1;
						} else {
							rr = std::max(0, rr);
							rg = std::max(0, rg);
							rb = std::max(0, rb);
						}
					}
					bgr = static_cast<u16>((rb << 10) | (rg << 5) | rr);
				}
				(void)mode;
				fb.pixels[static_cast<size_t>(y * SnesFramebuffer::kWidth + x)] = colorToArgb(bgr);

				// Export scene reconstruction hints alongside the classic pixel.
				ScenePixel &sp = fb.scene.at(x, y);
				sp = ScenePixel {};
				sp.layer = static_cast<u8>(mainScore >= 0 ? mainLayer : static_cast<int>(SceneLayer::Backdrop));
				if (mainScore < 0) {
					layerMask = static_cast<u8>(layerMask | sceneLayerBit(SceneLayer::Backdrop));
				}
				sp.layers = layerMask;
				sp.depth = mainScore >= 0 ? static_cast<u8>(std::clamp(255 - mainScore * 2, 0, 255)) : 255;
				if (mainScore >= 0) {
					sp.flags |= SceneFlags::Opaque;
				}
				if (pixelMath) {
					sp.flags |= SceneFlags::ColorMath;
				}
				if (pixelHalf) {
					sp.flags |= SceneFlags::Half;
				}
				if (mainScore >= 0 && mainLayer >= 0 && mainLayer < 4 && mode != 7) {
					sp.motionX = rowMotionX[mainLayer];
					sp.motionY = rowMotionY[mainLayer];
				}
			}
		}
		sceneMotionValid_ = true;
		if (lineStates) {
			restoreRegSnapshot(saved);
		}
		if (useLineCgram) {
			std::memcpy(cgram_.data(), savedCgram.data(), 256 * sizeof(u16));
		}
		if (lastActiveRow >= firstActiveRow) {
			fb.activeTop = firstActiveRow;
			fb.activeBottom = lastActiveRow + 1;
		}
	}

} // namespace RetroRecomp::snes
