#include "core/snes/sdd1.h"

namespace RetroRecomp::snes {
	namespace {

		// Golomb run-count table from the S-DD1 reference implementation.
		constexpr u8 kRunCount[256] = {
			0x00,
			0x00,
			0x01,
			0x00,
			0x03,
			0x01,
			0x02,
			0x00,
			0x07,
			0x03,
			0x05,
			0x01,
			0x06,
			0x02,
			0x04,
			0x00,
			0x0F,
			0x07,
			0x0B,
			0x03,
			0x0D,
			0x05,
			0x09,
			0x01,
			0x0E,
			0x06,
			0x0A,
			0x02,
			0x0C,
			0x04,
			0x08,
			0x00,
			0x1F,
			0x0F,
			0x17,
			0x07,
			0x1B,
			0x0B,
			0x13,
			0x03,
			0x1D,
			0x0D,
			0x15,
			0x05,
			0x19,
			0x09,
			0x11,
			0x01,
			0x1E,
			0x0E,
			0x16,
			0x06,
			0x1A,
			0x0A,
			0x12,
			0x02,
			0x1C,
			0x0C,
			0x14,
			0x04,
			0x18,
			0x08,
			0x10,
			0x00,
			0x3F,
			0x1F,
			0x2F,
			0x0F,
			0x37,
			0x17,
			0x27,
			0x07,
			0x3B,
			0x1B,
			0x2B,
			0x0B,
			0x33,
			0x13,
			0x23,
			0x03,
			0x3D,
			0x1D,
			0x2D,
			0x0D,
			0x35,
			0x15,
			0x25,
			0x05,
			0x39,
			0x19,
			0x29,
			0x09,
			0x31,
			0x11,
			0x21,
			0x01,
			0x3E,
			0x1E,
			0x2E,
			0x0E,
			0x36,
			0x16,
			0x26,
			0x06,
			0x3A,
			0x1A,
			0x2A,
			0x0A,
			0x32,
			0x12,
			0x22,
			0x02,
			0x3C,
			0x1C,
			0x2C,
			0x0C,
			0x34,
			0x14,
			0x24,
			0x04,
			0x38,
			0x18,
			0x28,
			0x08,
			0x30,
			0x10,
			0x20,
			0x00,
			0x7F,
			0x3F,
			0x5F,
			0x1F,
			0x6F,
			0x2F,
			0x4F,
			0x0F,
			0x77,
			0x37,
			0x57,
			0x17,
			0x67,
			0x27,
			0x47,
			0x07,
			0x7B,
			0x3B,
			0x5B,
			0x1B,
			0x6B,
			0x2B,
			0x4B,
			0x0B,
			0x73,
			0x33,
			0x53,
			0x13,
			0x63,
			0x23,
			0x43,
			0x03,
			0x7D,
			0x3D,
			0x5D,
			0x1D,
			0x6D,
			0x2D,
			0x4D,
			0x0D,
			0x75,
			0x35,
			0x55,
			0x15,
			0x65,
			0x25,
			0x45,
			0x05,
			0x79,
			0x39,
			0x59,
			0x19,
			0x69,
			0x29,
			0x49,
			0x09,
			0x71,
			0x31,
			0x51,
			0x11,
			0x61,
			0x21,
			0x41,
			0x01,
			0x7E,
			0x3E,
			0x5E,
			0x1E,
			0x6E,
			0x2E,
			0x4E,
			0x0E,
			0x76,
			0x36,
			0x56,
			0x16,
			0x66,
			0x26,
			0x46,
			0x06,
			0x7A,
			0x3A,
			0x5A,
			0x1A,
			0x6A,
			0x2A,
			0x4A,
			0x0A,
			0x72,
			0x32,
			0x52,
			0x12,
			0x62,
			0x22,
			0x42,
			0x02,
			0x7C,
			0x3C,
			0x5C,
			0x1C,
			0x6C,
			0x2C,
			0x4C,
			0x0C,
			0x74,
			0x34,
			0x54,
			0x14,
			0x64,
			0x24,
			0x44,
			0x04,
			0x78,
			0x38,
			0x58,
			0x18,
			0x68,
			0x28,
			0x48,
			0x08,
			0x70,
			0x30,
			0x50,
			0x10,
			0x60,
			0x20,
			0x40,
			0x00,
		};

		constexpr u32 kEvolutionTableSize = 33;
	} // namespace

	void SnesSdd1::reset() {
		r4800_ = 0;
		r4801_ = 0;
		bankRegs_[0] = 0;
		bankRegs_[1] = 1;
		bankRegs_[2] = 2;
		bankRegs_[3] = 3;
		for (auto &ch : dma_) {
			ch.address = 0;
			ch.size = 0;
		}
		dmaReady_ = false;
		readCount_ = 0;
		imOffset_ = 0;
		imBitCount_ = 4;
		for (auto &bg : bg_) {
			bg = BitGenerator {};
		}
		for (auto &ctx : context_) {
			ctx = ContextInfo {};
		}
		bitplanesInfo_ = 0;
		contextBitsInfo_ = 0;
		for (auto &bits : prevBitplaneBits_) {
			bits = 0;
		}
		currentBitplane_ = 0;
		bitNumber_ = 0;
		olR0_ = 1;
		olR1_ = 0;
		olR2_ = 0;
	}

	u8 SnesSdd1::readLinear(u32 linear) const {
		if (!rom_ || rom_->empty()) {
			return 0xFF;
		}
		return (*rom_)[linear % rom_->size()];
	}

	u32 SnesSdd1::bankedOffset(u32 addr) const {
		// System-bank LoROM window: banks $00-$3F and $80-$BF expose $8000-$FFFF
		// as 32 KiB blocks; $4805 bit7 mirrors $20-$3F onto $00-$1F and $4807
		// bit7 mirrors $A0-$BF onto $80-$9F.
		u32 a = addr & 0xFFFFFFu;
		const bool bit23 = (a & 0x800000u) != 0;
		const bool bit21 = (a & 0x200000u) != 0;
		if (!bit23 && bit21 && (bankRegs_[1] & 0x80)) {
			a &= ~0x200000u;
		}
		if (bit23 && bit21 && (bankRegs_[3] & 0x80)) {
			a &= ~0x200000u;
		}
		return (((a >> 16) & 0x3Fu) << 15) | (a & 0x7FFFu);
	}

	u32 SnesSdd1::mmcOffset(u32 addr) const {
		// Banks $C0-$FF are four 1 MiB windows selected by bank bits 4-5:
		// $C0-$CF -> $4804, $D0-$DF -> $4805, $E0-$EF -> $4806, $F0-$FF -> $4807.
		const u32 selector = ((addr >> 16) >> 4) & 3u;
		const u32 bank = static_cast<u32>(bankRegs_[selector] & 0x0F);
		return (bank << 20) | (addr & 0xFFFFFu);
	}

	u8 SnesSdd1::readBanked(u32 addr) const {
		return readLinear(bankedOffset(addr));
	}

	u8 SnesSdd1::mmcRead(u32 addr) const {
		return readLinear(mmcOffset(addr & 0xFFFFFFu));
	}

	u8 SnesSdd1::readReg(u32 offset) const {
		switch (offset & 0x0Fu) {
			case 0x0:
				return r4800_;
			case 0x1:
				return r4801_;
			case 0x4:
				return bankRegs_[0];
			case 0x5:
				return bankRegs_[1];
			case 0x6:
				return bankRegs_[2];
			case 0x7:
				return bankRegs_[3];
			default:
				return 0;
		}
	}

	void SnesSdd1::writeReg(u32 offset, u8 value) {
		switch (offset & 0x0Fu) {
			case 0x0:
				r4800_ = value;
				break;
			case 0x1:
				r4801_ = value;
				break;
			case 0x4:
			case 0x5:
			case 0x6:
			case 0x7:
				bankRegs_[offset & 3u] = static_cast<u8>(value & 0x8Fu);
				break;
			default:
				break;
		}
	}

	void SnesSdd1::onDmaRegWrite(u16 offset, u8 value) {
		const u32 reg = offset & 0x7Fu;
		const u32 ch = (reg >> 4) & 7u;
		switch (reg & 0x0Fu) {
			case 0x2:
				dma_[ch].address = (dma_[ch].address & 0xFFFF00u) | value;
				break;
			case 0x3:
				dma_[ch].address = (dma_[ch].address & 0xFF00FFu) | (static_cast<u32>(value) << 8);
				break;
			case 0x4:
				dma_[ch].address = (dma_[ch].address & 0x00FFFFu) | (static_cast<u32>(value) << 16);
				break;
			case 0x5:
				dma_[ch].size = static_cast<u16>((dma_[ch].size & 0xFF00u) | value);
				break;
			case 0x6:
				dma_[ch].size = static_cast<u16>((dma_[ch].size & 0x00FFu) | (static_cast<u16>(value) << 8));
				break;
			default:
				break;
		}
	}

	u8 SnesSdd1::readMcu(u32 addr) {
		const u32 a = addr & 0xFFFFFFu;
		if ((r4800_ & r4801_) != 0) {
			for (u32 ch = 0; ch < 8; ++ch) {
				if (!(r4800_ & r4801_ & (1u << ch))) {
					continue;
				}
				if (a != dma_[ch].address) {
					continue;
				}
				if (!dmaReady_) {
					decompressorInit(a);
					dmaReady_ = true;
				}
				const u8 data = decompressorRead();
				++readCount_;
				// 16-bit transfer size: 0 written by the CPU means 65536 bytes
				// and wraps back to zero after the full stream.
				dma_[ch].size = static_cast<u16>(dma_[ch].size - 1);
				if (dma_[ch].size == 0) {
					dmaReady_ = false;
					r4801_ = static_cast<u8>(r4801_ & ~(1u << ch));
				}
				return data;
			}
		}
		return mmcRead(a);
	}

	// -----------------------------------------------------------------------
	// Decompressor
	// -----------------------------------------------------------------------

	u8 SnesSdd1::imGetCodeWord(u8 codeLength) {
		u32 codeWord = (static_cast<u32>(mmcRead(imOffset_)) << imBitCount_) & 0xFFu;
		++imBitCount_;
		if (codeWord & 0x80u) {
			codeWord |= static_cast<u32>(mmcRead(imOffset_ + 1)) >> (9 - imBitCount_);
			imBitCount_ = static_cast<u8>(imBitCount_ + codeLength);
		}
		if (imBitCount_ & 0x08u) {
			++imOffset_;
			imBitCount_ &= 0x07u;
		}
		return static_cast<u8>(codeWord & 0xFFu);
	}

	u8 SnesSdd1::gcdGetRunCount(u8 codeNumber, u8 &mpsCount, u8 &lpsIndex) {
		const u8 codeWord = imGetCodeWord(codeNumber);
		if (codeWord & 0x80u) {
			lpsIndex = 1;
			const u32 index = static_cast<u32>(codeWord >> (codeNumber ^ 0x07u)) & 0xFFu;
			mpsCount = kRunCount[index];
		} else {
			mpsCount = static_cast<u8>(1u << codeNumber);
		}
		return 0;
	}

	u8 SnesSdd1::bgGetBit(u8 index, bool &endOfRun) {
		BitGenerator &bg = bg_[index & 7u];
		if (!(bg.mpsCount || bg.lpsIndex)) {
			(void)gcdGetRunCount(bg.codeNumber, bg.mpsCount, bg.lpsIndex);
		}
		u8 bit = 0;
		if (bg.mpsCount) {
			bit = 0;
			--bg.mpsCount;
		} else {
			bit = 1;
			bg.lpsIndex = 0;
		}
		endOfRun = !(bg.mpsCount || bg.lpsIndex);
		return bit;
	}

	u8 SnesSdd1::pemGetBit(u8 context) {
		ContextInfo &info = context_[context & 31u];
		const u8 currentStatus = info.status;
		const u8 currentMps = info.mps;
		static constexpr EvolutionState kEvolutionTable[kEvolutionTableSize] = {
			{ 0, 25, 25 },
			{ 0, 2, 1 },
			{ 0, 3, 1 },
			{ 0, 4, 2 },
			{ 0, 5, 3 },
			{ 1, 6, 4 },
			{ 1, 7, 5 },
			{ 1, 8, 6 },
			{ 1, 9, 7 },
			{ 2, 10, 8 },
			{ 2, 11, 9 },
			{ 2, 12, 10 },
			{ 2, 13, 11 },
			{ 3, 14, 12 },
			{ 3, 15, 13 },
			{ 3, 16, 14 },
			{ 3, 17, 15 },
			{ 4, 18, 16 },
			{ 4, 19, 17 },
			{ 5, 20, 18 },
			{ 5, 21, 19 },
			{ 6, 22, 20 },
			{ 6, 23, 21 },
			{ 7, 24, 22 },
			{ 7, 24, 23 },
			{ 0, 26, 1 },
			{ 1, 27, 2 },
			{ 2, 28, 4 },
			{ 3, 29, 8 },
			{ 4, 30, 12 },
			{ 5, 31, 16 },
			{ 6, 32, 18 },
			{ 7, 24, 22 },
		};
		const EvolutionState &s = kEvolutionTable[currentStatus < kEvolutionTableSize ? currentStatus : 0u];
		bool endOfRun = false;
		const u8 bit = bgGetBit(s.codeNumber, endOfRun);
		if (endOfRun) {
			if (bit) {
				if (!(currentStatus & 0xFEu)) {
					info.mps ^= 1u;
				}
				info.status = s.nextIfLps;
			} else {
				info.status = s.nextIfMps;
			}
		}
		return static_cast<u8>(bit ^ currentMps);
	}

	void SnesSdd1::cmInit(u32 offset) {
		bitplanesInfo_ = static_cast<u8>(mmcRead(offset) & 0xC0u);
		contextBitsInfo_ = static_cast<u8>(mmcRead(offset) & 0x30u);
		bitNumber_ = 0;
		for (auto &bits : prevBitplaneBits_) {
			bits = 0;
		}
		switch (bitplanesInfo_) {
			case 0x00:
				currentBitplane_ = 1;
				break;
			case 0x40:
				currentBitplane_ = 7;
				break;
			case 0x80:
				currentBitplane_ = 3;
				break;
			default:
				currentBitplane_ = 0;
				break;
		}
	}

	u8 SnesSdd1::cmGetBit() {
		switch (bitplanesInfo_) {
			case 0x00:
				currentBitplane_ ^= 0x01;
				break;
			case 0x40:
				currentBitplane_ ^= 0x01;
				if (!(bitNumber_ & 0x7Fu)) {
					currentBitplane_ = static_cast<u8>((currentBitplane_ + 2) & 0x07);
				}
				break;
			case 0x80:
				currentBitplane_ ^= 0x01;
				if (!(bitNumber_ & 0x7Fu)) {
					currentBitplane_ ^= 0x02;
				}
				break;
			case 0xC0:
				currentBitplane_ = static_cast<u8>(bitNumber_ & 0x07u);
				break;
			default:
				break;
		}
		u16 &contextBits = prevBitplaneBits_[currentBitplane_ & 0x07u];
		u32 currentContext = static_cast<u32>(currentBitplane_ & 0x01) << 4;
		switch (contextBitsInfo_) {
			case 0x00:
				currentContext |= ((contextBits & 0x01C0u) >> 5) | (contextBits & 0x0001u);
				break;
			case 0x10:
				currentContext |= ((contextBits & 0x0180u) >> 5) | (contextBits & 0x0001u);
				break;
			case 0x20:
				currentContext |= ((contextBits & 0x00C0u) >> 5) | (contextBits & 0x0001u);
				break;
			case 0x30:
				currentContext |= ((contextBits & 0x0180u) >> 5) | (contextBits & 0x0003u);
				break;
			default:
				break;
		}
		const u8 bit = pemGetBit(static_cast<u8>(currentContext & 0x1Fu));
		contextBits = static_cast<u16>((static_cast<u32>(contextBits) << 1) | bit);
		++bitNumber_;
		return bit;
	}

	void SnesSdd1::olInit(u32 offset) {
		bitplanesInfo_ = static_cast<u8>(mmcRead(offset) & 0xC0u);
		olR0_ = 0x01;
		olR1_ = 0;
		olR2_ = 0;
	}

	u8 SnesSdd1::decompressorRead() {
		switch (bitplanesInfo_) {
			case 0x00:
			case 0x40:
			case 0x80:
				if (olR0_ == 0) {
					olR0_ = static_cast<u8>(~olR0_);
					return olR2_;
				}
				olR1_ = 0;
				olR2_ = 0;
				for (olR0_ = 0x80; olR0_ != 0; olR0_ = static_cast<u8>(olR0_ >> 1)) {
					if (cmGetBit()) {
						olR1_ = static_cast<u8>(olR1_ | olR0_);
					}
					if (cmGetBit()) {
						olR2_ = static_cast<u8>(olR2_ | olR0_);
					}
				}
				return olR1_;
			case 0xC0: {
				u8 value = 0;
				for (u8 bit = 0; bit < 8; ++bit) {
					if (cmGetBit()) {
						value = static_cast<u8>(value | (1u << bit));
					}
				}
				olR1_ = value;
				return value;
			}
			default:
				return 0;
		}
	}

	void SnesSdd1::decompressorInit(u32 offset) {
		imOffset_ = offset & 0xFFFFFFu;
		imBitCount_ = 4;
		for (u8 i = 0; i < 8; ++i) {
			bg_[i] = BitGenerator {};
			bg_[i].codeNumber = i;
		}
		for (auto &ctx : context_) {
			ctx = ContextInfo {};
		}
		cmInit(offset);
		olInit(offset);
	}

} // namespace RetroRecomp::snes
