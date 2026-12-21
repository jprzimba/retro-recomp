#pragma once
// Nintendo S-DD1 data decompression chip and MMC, used by Street Fighter Alpha 2
// and Star Ocean (cartridge type $43/$45 with map-mode byte $32). The chip maps
// banks $C0-$FF through four 1 MiB bank registers ($4804-$4807) and decompresses
// graphics on the fly while a fixed-address DMA reads from the cartridge.
#include "common/types.h"
#include <array>
#include <vector>

namespace RetroRecomp::snes {

	class SnesSdd1 {
	public:
		friend class SnesMachine;
		void reset();
		void setEnabled(bool enabled) {
			enabled_ = enabled;
		}
		bool enabled() const {
			return enabled_;
		}
		// Points the mapper at the raw ROM image owned by SnesBus.
		void attachRom(const std::vector<u8>* rom) {
			rom_ = rom;
		}

		// Control registers at $4800-$480F in the system banks. Only $4800,
		// $4801 and $4804-$4807 exist; the remaining offsets read back zero and
		// ignore writes.
		u8 readReg(u32 offset) const;
		void writeReg(u32 offset, u8 value);
		// Shadow writes to the DMA registers $43x2-$43x6 so the chip knows the
		// fixed transfer address and byte count of each channel.
		void onDmaRegWrite(u16 offset, u8 value);

		// ROM read for the system-bank LoROM window ($00-$3F/$80-$BF, $8000-
		// $FFFF), including the $4805/$4807 mirror flags.
		u8 readBanked(u32 addr) const;
		// ROM read for the MMC-banked window ($C0-$FF, $0000-$FFFF). When a
		// decompression stream is armed this returns the next decompressed byte
		// for the matching DMA channel instead of raw cartridge data.
		u8 readMcu(u32 addr);
		// Raw cartridge read through the MMC bank registers (no decompression).
		u8 mmcRead(u32 addr) const;
		// Linear file offsets used by the static analyzer/JIT ROM checks.
		u32 bankedOffset(u32 addr) const;
		u32 mmcOffset(u32 addr) const;
		// Reads a raw linear ROM byte (mirrored over the image); 0xFF when no
		// ROM is attached.
		u8 readLinear(u32 linear) const;

		u32 readCountForTests() const {
			return readCount_;
		}
		u8 r4800() const {
			return r4800_;
		}
		u8 r4801() const {
			return r4801_;
		}
		u8 bankReg(int index) const {
			return bankRegs_[index & 3];
		}

	private:
		// S-DD1 decompressor (Andreas Naive's reference algorithm, matching the
		// ares/Mesen2 implementation): input manager -> Golomb code decoder ->
		// bits generators -> probability estimation -> context model -> output
		// logic.
		struct BitGenerator {
			u8 codeNumber = 0;
			u8 mpsCount = 0;
			u8 lpsIndex = 0;
		};
		struct ContextInfo {
			u8 status = 0;
			u8 mps = 0;
		};
		struct EvolutionState {
			u8 codeNumber;
			u8 nextIfMps;
			u8 nextIfLps;
		};

		void decompressorInit(u32 offset);
		u8 decompressorRead();
		u8 imGetCodeWord(u8 codeLength);
		u8 gcdGetRunCount(u8 codeNumber, u8 &mpsCount, u8 &lpsIndex);
		u8 bgGetBit(u8 index, bool &endOfRun);
		u8 pemGetBit(u8 context);
		void cmInit(u32 offset);
		u8 cmGetBit();
		void olInit(u32 offset);

		const std::vector<u8>* rom_ = nullptr;
		bool enabled_ = false;

		u8 r4800_ = 0; // hard enable (per DMA channel)
		u8 r4801_ = 0; // soft enable (cleared when a stream finishes)
		u8 bankRegs_[4] = { 0, 1, 2, 3 };

		struct DmaChannel {
			u32 address = 0; // $43x2-$43x4 (24-bit)
			u16 size = 0; // $43x5-$43x6 (0 means 65536)
		};
		DmaChannel dma_[8] {};
		bool dmaReady_ = false;
		u32 readCount_ = 0; // diagnostic: decompressed bytes produced

		// Input manager.
		u32 imOffset_ = 0;
		u8 imBitCount_ = 4;
		// Bits generators (one per Golomb code number 0..7).
		BitGenerator bg_[8];
		// Probability estimation module contexts.
		ContextInfo context_[32];
		// Context model.
		u8 bitplanesInfo_ = 0;
		u8 contextBitsInfo_ = 0;
		u16 prevBitplaneBits_[8] {};
		u8 currentBitplane_ = 0;
		u32 bitNumber_ = 0;
		// Output logic.
		u8 olR0_ = 1;
		u8 olR1_ = 0;
		u8 olR2_ = 0;
	};

} // namespace RetroRecomp::snes
