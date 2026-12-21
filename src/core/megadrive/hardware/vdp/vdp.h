#pragma once
#include "common/scene_metadata.h"
#include "common/types.h"
#include <array>
#include <cstring>
#include <map>

namespace RetroRecomp {
	class Bus;

	// Sega Mega Drive VDP (315-5313) model.
	//
	// Implemented: VRAM/CRAM/VSRAM access, VDP registers, 68k->VDP DMA, VRAM fill
	// and copy, H/V interrupts, status flags, planar background rendering,
	// window plane, sprite list rendering, line-level hscroll/vscroll,
	// shadow/highlight, and double-resolution interlace (single field).
	// Not implemented (documented in docs/VDP.md): standard-interlace field
	// alternation, exact FIFO timing, 128-cell playfields.
	class Vdp {
	public:
		friend class Machine;
		static constexpr u32 kVramSize = 0x10000;

		Vdp();

		void reset(bool pal = false);
		void setBus(Bus* bus) {
			bus_ = bus;
		}
		void setPal(bool pal) {
			pal_ = pal;
		}

		// 68k interface (0xC00000..0xC0000F).
		u16 readData();
		void writeData(u16 value);
		void writeDataWord(u16 value, u8 fillByte);
		// Byte write to the data port: merges with the last word written and
		// performs a single word write (one address increment).
		void writeDataByte(u16 value, bool odd);
		u16 readControl();
		void writeControl(u16 value);
		u16 readHV();
		u16 readStatus();

		// Z80 interface (data/control ports at 0x7F00/0xBF00 in Z80 space).
		u16 z80ReadData();
		void z80WriteData(u16 value);
		u16 z80ReadControl();
		void z80WriteControl(u16 value);

		// Called by the machine for every scanline.
		void beginLine(int line);
		void endLine();
		void beginFrame();
		void endFrame();

		// Render one scanline into an ARGB8888 buffer of at least 320 pixels.
		// Returns the active width (256 or 320). When `sceneLine` is non-null,
		// also fills 320 per-pixel scene metadata entries (layer/depth/masks/
		// motion hints) for the same output row.
		int renderLine(int line, u32* out, ScenePixel* sceneLine = nullptr);

		bool displayEnabled() const {
			return (reg_[1] & 0x40) != 0;
		}
		bool vblankFlag() const {
			return (status_ & 0x08) != 0;
		}
		bool hblankFlag() const {
			return (status_ & 0x04) != 0;
		}
		bool pal() const {
			return pal_;
		}
		bool dmaBusy() const {
			return dmaBusy_;
		}
		int displayHeight() const;
		int displayWidth() const {
			return (reg_[12] & 0x01) ? 320 : 256;
		}

		// Interrupt lines (level 6 VInt, 4 HInt). Reading the status clears them.
		bool vintPending() const {
			return vintPending_;
		}
		bool hintPending() const {
			return hintPending_;
		}
		bool takeVint() {
			bool v = vintPending_;
			vintPending_ = false;
			return v;
		}
		bool takeHint() {
			bool h = hintPending_;
			hintPending_ = false;
			return h;
		}
		// One-shot VBlank edge for the Z80 INT pin. On hardware the Z80
		// interrupt is driven by the VDP independently of the 68000
		// interrupt mask/register: tying it to 68k VInt acceptance
		// deadlocks drivers whose 68k side waits for a sound-command
		// reply with IRQ6 masked (Uncharted Waters boot wait).
		bool z80VintPending() const {
			return z80VintPending_;
		}
		bool takeZ80Vint() {
			bool v = z80VintPending_;
			z80VintPending_ = false;
			return v;
		}

		u32 frameCount() const {
			return frameCount_;
		}
		u32 dmaTransfers() const {
			return dmaTransfers_;
		}
		u32 dmaBytes() const {
			return dmaBytes_;
		}
		u32 controlWrites() const {
			return controlWrites_;
		}
		u32 dataWrites() const {
			return dataWrites_;
		}
		u32 vramWrites() const {
			return vramWrites_;
		}
		u32 cramWrites() const {
			return cramWrites_;
		}
		u32 dataByteWrites() const {
			return dataByteWrites_;
		}
		u32 vsramWrites() const {
			return vsramWrites_;
		}
		u32 registerWrites() const {
			return registerWrites_;
		}
		u32 dmaRequests() const {
			return dmaRequests_;
		}
		u32 dmaRejected() const {
			return dmaRejected_;
		}
		u8 lastCode() const {
			return lastCode_;
		}

		// Debug/access helpers.
		u8 peekVram(u32 addr) const {
			return vram_[addr & 0xFFFF];
		}
		// Host-side mod/debug access: writes VRAM directly without disturbing the
		// data-port address/latch state the guest is using.
		void pokeVram(u32 addr, u8 value) {
			vram_[addr & 0xFFFF] = value;
		}
		u16 peekCram(u32 index) const {
			return cram_[index & 0x3F];
		}
		u16 peekVsram(u32 index) const {
			return vsram_[index % vsram_.size()];
		}
		const std::map<u32, u32> &nametableWriters() const {
			return ntHist_;
		}
		const u8* registers() const {
			return reg_.data();
		}

	private:
		enum class Code { VramRead = 0,
			              VramWrite = 1,
			              CramWrite = 2,
			              VramWriteSpecial = 3 };

		void writeRegister(u8 index, u8 value);
		void executeDma();
		// DMA fill is deferred until the next VDP access: on hardware the fill
		// byte is taken from the data register while the transfer runs, and
		// games (Sonic's ClearVRAM) trigger the DMA first and write the byte
		// immediately afterwards, before the first transfer cycle.
		void flushPendingFill();
		void dmaFrom68k(u32 source, u32 length, u32 dest);
		void dmaFill(u32 length, u32 dest, u16 value, u8 destCode);
		void dmaCopy(u32 source, u32 length, u32 dest);
		void vramWriteWord(u32 addr, u16 value);
		void cramWrite(u32 addr, u16 value);
		void vsramWrite(u32 addr, u16 value);
		u32 readVramWord(u32 addr) const;
		u32 readCram(u32 addr) const;
		u32 readVsram(u32 addr) const;
		void renderBackgroundLine(int line, u32* out, int width);
		u32 paletteColor(u32 index) const;

		Bus* bus_ = nullptr;
		std::array<u8, kVramSize> vram_ {};
		std::array<u16, 64> cram_ {};
		std::array<u16, 64> vsram_ {};
		std::array<u8, 32> reg_ {};
		u16 address_ = 0;
		u8 code_ = 0;
		bool controlLatch_ = false;
		u16 status_ = 0;
		u16 hvLatch_ = 0;
		bool hvLatched_ = false;
		bool pal_ = false;
		bool vintPending_ = false;
		bool hintPending_ = false;
		bool z80VintPending_ = false;
		int line_ = 0;
		int hintCounter_ = 0;
		int dmaTrace_ = 0;
		int ntTrace_ = 0;
		std::map<u32, u32> ntHist_;
		bool dmaBusy_ = false;
		std::array<s16, 224> prevHscrollA_ {};
		std::array<s16, 224> prevHscrollB_ {};
		std::array<s16, 224> prevVscrollA_ {};
		std::array<s16, 224> prevVscrollB_ {};
		bool sceneMotionValid_ = false;
		// Fill/copy DMAs keep the status DMA-busy bit asserted for the
		// transfer duration (the 68000 is not frozen for those types, and
		// loaders poll the bit). Data is applied up front; only the busy
		// window is modelled, in 68000 cycles from the CPU total counter.
		// 68k-to-VDP DMA instead charges its halt cycles directly to the
		// CPU clock in executeDma().
		u64 dmaBusyUntil_ = 0;
		u8 fillValue_ = 0;
		bool pendingFill_ = false;
		u32 pendingFillLen_ = 0;
		u32 pendingFillDest_ = 0;
		u32 pendingFillSourceReg_ = 0;
		u8 pendingFillCode_ = 0;
		u32 frameCount_ = 0;
		u32 dmaTransfers_ = 0;
		u32 dmaBytes_ = 0;
		u32 controlWrites_ = 0;
		u32 dataWrites_ = 0;
		u32 vramWrites_ = 0;
		u32 cramWrites_ = 0;
		u32 dataByteWrites_ = 0;
		u16 dataLatch_ = 0;
		u32 vsramWrites_ = 0;
		u32 registerWrites_ = 0;
		u32 dmaRequests_ = 0;
		u32 dmaRejected_ = 0;
		u8 lastCode_ = 0;
		// Sprite collision / overflow flags are cleared when status is read.
	};

} // namespace RetroRecomp
