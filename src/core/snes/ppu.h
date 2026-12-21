#pragma once
// SNES Picture Processing Unit (baseline).
//
// Implements the PPU register file, 64 KiB VRAM, CGRAM and OAM, plus a
// scanline-oriented software renderer for the common SNES background modes
// (mode 0, mode 1 and a basic mode 7) and 4bpp sprites. Window masking,
// colour math, HDMA-driven per-scanline register changes and mode 2-6
// specifics are documented as planned (docs/SNES_PPU.md).
#include "common/scene_metadata.h"
#include "common/types.h"
#include <array>
#include <vector>

namespace RetroRecomp::snes {

	struct SnesFramebuffer {
		static constexpr int kWidth = 256;
		static constexpr int kHeight = 224;
		std::vector<u32> pixels = std::vector<u32>(kWidth * kHeight, 0xFF000000);
		// Per-pixel scene reconstruction hints exported alongside the classic
		// frame (layer, priority depth, layer masks, colour math and motion).
		SceneMetadata scene;
		SnesFramebuffer() {
			scene.reset(kWidth, kHeight);
		}
		// Vertical extent of the rows drawn with display on and non-zero
		// brightness during the last render (activeBottom is exclusive). Games
		// such as the Street Fighter titles force blank (INIDISP bit 7) on the
		// top/bottom overscan rows; the host presents this active band so those
		// black bars are cropped instead of being stretched with the picture.
		// When the whole frame is blank the extent covers all 224 rows.
		int activeTop = 0;
		int activeBottom = kHeight;
		int width() const {
			return kWidth;
		}
		int height() const {
			return kHeight;
		}
		[[nodiscard]] int activeHeight() const {
			return activeBottom - activeTop;
		}
		u32* data() {
			return pixels.data();
		}
		const u32* data() const {
			return pixels.data();
		}
	};

	// Complete PPU register-file state (memories excluded) used to snapshot the
	// post-HDMA state of every visible scanline. HDMA can change any PPU register,
	// and some games switch BG mode / TM / scroll per scanline (for example Contra
	// III's title menu), so the renderer consumes one snapshot per row instead of
	// a single end-of-frame register state.
	struct SnesPpuRegSnapshot {
		u8 inidisp = 0x80;
		u8 obsel = 0;
		u8 bgmode = 0;
		u8 mosaic = 0;
		u8 bgsc[4] {};
		u8 bg12nba = 0, bg34nba = 0;
		u16 scroll[8] {};
		u8 ofsPrev1 = 0, ofsPrev2 = 0;
		u8 m7sel = 0;
		u16 m7[6] {};
		u16 m7Hofs = 0, m7Vofs = 0;
		u8 m7Prev = 0;
		u8 w12sel = 0, w34sel = 0, wobjsel = 0;
		u8 wh[4] {};
		u8 wbglog = 0, wobjlog = 0;
		u8 tm = 0, ts = 0, tmw = 0, tsw = 0;
		u8 cgwsel = 0, cgadsub = 0, coldata = 0;
		u8 fixedR = 0, fixedG = 0, fixedB = 0;
		u8 setini = 0;
	};

	// Stateful PPU memory-port latches ($2102-$2104 OAM, $2121/$2122 CGRAM)
	// needed when replaying visible-period CPU/DMA memory writes per scanline.
	struct SnesPpuMemoryPortState {
		u8 oamAddrLow = 0, oamAddrHigh = 0;
		u16 oamAddr = 0;
		u8 oamLatch = 0;
		u8 cgramAddr = 0;
		bool cgramHighLatch = false;
		u8 cgramLatch = 0;
	};

	class SnesPpu {
	public:
		friend class SnesMachine;
		SnesPpu();
		void reset();

		// Register file ($2100-$213F). `reg` is the low 6 bits of the offset.
		void writeReg(u8 reg, u8 value);
		u8 readReg(u8 reg);

		// VRAM/CGRAM/OAM ports (shared by CPU writes and DMA).
		void writeVram(u8 reg, u8 value); // reg $2118 or $2119
		u8 readVram(u8 reg); // reg $2139 or $213A
		void updateVramReadBuffer();
		void writeCgram(u8 value);
		u8 readCgram();
		void writeOam(u8 value);
		// Reload the internal OAM byte address from the OAMADDL/H reload value.
		// Hardware performs this at the start of VBlank (outside force-blank)
		// and when force-blank is cleared; games such as Donkey Kong Country 2
		// stream a full 544-byte OAM DMA every VBlank without rewriting
		// $2102/$2103, so the address must return to word 0 rather than staying
		// in the high-table range.
		void reloadOamAddress();
		u8 readOam();

		// Renders 256x224. `lineStates`, when non-null, provides the PPU register
		// state produced by HDMA for each visible row (0..223); otherwise the
		// current registers are used for every row. `lineCgram`, when non-null,
		// provides a 256-colour CGRAM snapshot for each visible row (HDMA palette
		// updates such as Mortal Kombat II's tower portraits).
		void render(SnesFramebuffer &fb, const SnesPpuRegSnapshot* lineStates = nullptr, const u16* lineCgram = nullptr, const u8* lineOam = nullptr);

		void saveRegSnapshot(SnesPpuRegSnapshot &out) const;
		void restoreRegSnapshot(const SnesPpuRegSnapshot &in);
		SnesPpuMemoryPortState saveMemoryPortState() const {
			return SnesPpuMemoryPortState { oamAddrLow_, oamAddrHigh_, oamAddr_, oamLatch_, cgramAddr_, cgramHighLatch_, cgramLatch_ };
		}
		void restoreMemoryPortState(const SnesPpuMemoryPortState &state) {
			oamAddrLow_ = state.oamAddrLow;
			oamAddrHigh_ = state.oamAddrHigh;
			oamAddr_ = state.oamAddr;
			oamLatch_ = state.oamLatch;
			cgramAddr_ = state.cgramAddr;
			cgramHighLatch_ = state.cgramHighLatch;
			cgramLatch_ = state.cgramLatch;
		}

		// At the start of VBlank the PPU reloads the internal OAM byte
		// address from the OAMADDL/H reload value (shifted left one bit,
		// even byte). Games such as Donkey Kong Country write OAMADDL/H
		// once at boot and issue a 544-byte OAM DMA every VBlank, relying
		// on this reload to put the address back at zero each frame.
		void setVBlank(bool v) {
			if (v && !inVBlank_ && !forcedBlank()) {
				reloadOamAddress();
			}
			inVBlank_ = v;
		}
		bool inVBlank() const {
			return inVBlank_;
		}
		// PPU2.Pin30 frame-rate strap: false = NTSC 60 Hz, true = PAL 50 Hz.
		void setPal(bool v) {
			pal_ = v;
		}
		bool pal() const {
			return pal_;
		}
		void setScanline(int line) {
			scanline_ = line;
		}
		int scanline() const {
			return scanline_;
		}
		// SLHV latch: capture the current H/V counter into OPHCT/OPVCT.
		void latchHvCounters(u16 h, u16 v) {
			hCounter_ = h;
			vCounter_ = v;
			counterHigh_ = false;
		}
		u8 stat77() const {
			return 0x01;
		} // PPU1 version 1
		u8 stat78() const;

		bool forcedBlank() const {
			return (inidisp_ & 0x80) != 0;
		}
		u8 brightness() const {
			return static_cast<u8>(inidisp_ & 0x0F);
		}
		// Register accessors used by diagnostics (no side effects).
		u8 bgMode() const {
			return bgmode_;
		}
		u8 bgsc(int bg) const {
			return bgsc_[bg & 3];
		}
		u8 bg12nba() const {
			return bg12nba_;
		}
		u8 bg34nba() const {
			return bg34nba_;
		}
		u8 tm() const {
			return tm_;
		}
		u8 ts() const {
			return ts_;
		}
		u8 cgwsel() const {
			return cgwsel_;
		}
		u8 cgadsub() const {
			return cgadsub_;
		}
		u8 coldata() const {
			return coldata_;
		}
		u8 wobjsel() const {
			return wobjsel_;
		}
		u8 w12sel() const {
			return w12sel_;
		}
		u8 w34sel() const {
			return w34sel_;
		}
		u8 wh(int i) const {
			return wh_[i & 3];
		}
		u8 wbglog() const {
			return wbglog_;
		}
		u8 wobjlog() const {
			return wobjlog_;
		}
		u8 tmw() const {
			return tmw_;
		}
		u8 tsw() const {
			return tsw_;
		}
		u8 fixedR() const {
			return fixedR_;
		}
		u8 fixedG() const {
			return fixedG_;
		}
		u8 fixedB() const {
			return fixedB_;
		}
		u8 inidisp() const {
			return inidisp_;
		}
		u8 obsel() const {
			return obsel_;
		}
		u16 scroll(int idx) const {
			return scroll_[idx & 7];
		}
		u8 fixedRed() const {
			return fixedR_;
		}

		std::vector<u8> &vram() {
			return vram_;
		}
		std::vector<u16> &cgram() {
			return cgram_;
		}
		std::vector<u8> &oam() {
			return oam_;
		}
		const std::vector<u8> &vram() const {
			return vram_;
		}
		const std::vector<u16> &cgram() const {
			return cgram_;
		}
		const std::vector<u8> &oam() const {
			return oam_;
		}

	private:
		u16 mapVramWord(u16 w) const;
		void incrementVram();
		u8 vramRead8(u16 byteAddr) const {
			return vram_[byteAddr & 0xFFFF];
		}
		u16 vramRead16(u16 byteAddr) const {
			return static_cast<u16>(vramRead8(byteAddr) | (static_cast<u16>(vramRead8(static_cast<u16>(byteAddr + 1))) << 8));
		}
		u16 cgramAt(u16 bgr) const;
		u32 colorToArgb(u16 bgr) const;
		bool sampleBg(int bg, int x, int y, u16 &colorOut, int &scoreOut) const;

		std::vector<u8> vram_;
		std::vector<u16> cgram_;
		std::vector<u8> oam_;

		u8 inidisp_ = 0x80;
		u8 obsel_ = 0;
		u8 oamAddrLow_ = 0, oamAddrHigh_ = 0;
		u16 oamAddr_ = 0; // 10-bit byte address (bit0 = even/odd access phase)
		u8 oamLatch_ = 0;

		u8 bgmode_ = 0;
		u8 mosaic_ = 0;
		u8 bgsc_[4] {};
		u8 bg12nba_ = 0, bg34nba_ = 0;
		u16 scroll_[8] {}; // BG1 H/V, BG2 H/V, ...
		// Previous visible-frame scroll register values per scanline, used to
		// emit per-pixel BG motion-vector hints in SnesFramebuffer::scene.
		std::array<std::array<u16, 8>, SnesFramebuffer::kHeight> prevLineScroll_ {};
		bool sceneMotionValid_ = false;
		u8 ofsPrev1_ = 0, ofsPrev2_ = 0;
		u8 m7sel_ = 0;
		u16 m7_[6] {}; // A,B,C,D,X,Y
		u16 m7Hofs_ = 0, m7Vofs_ = 0; // M7HOFS/M7VOFS (shared M7_old latch)
		u8 m7Prev_ = 0;

		u8 vmain_ = 0;
		u16 vramAddr_ = 0;
		u16 vramReadBuffer_ = 0;

		u8 cgramAddr_ = 0;
		bool cgramHighLatch_ = false;
		u8 cgramLatch_ = 0;

		u8 w12sel_ = 0, w34sel_ = 0, wobjsel_ = 0;
		u8 wh_[4] {};
		u8 wbglog_ = 0, wobjlog_ = 0;
		u8 tm_ = 0, ts_ = 0, tmw_ = 0, tsw_ = 0;
		u8 cgwsel_ = 0, cgadsub_ = 0, coldata_ = 0;
		u8 fixedR_ = 0, fixedG_ = 0, fixedB_ = 0;
		u8 setini_ = 0;
		bool inVBlank_ = false;
		bool pal_ = false;
		int scanline_ = 0;
		u16 hCounter_ = 0, vCounter_ = 0;
		bool counterHigh_ = false;
		bool field_ = false;
		bool cgramReadHigh_ = false;
		u8 cgramReadLatch_ = 0;
		u32 mpyResult_ = 0;
	};

} // namespace RetroRecomp::snes
