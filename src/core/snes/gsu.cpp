#include "core/snes/gsu.h"
#include "core/snes/bus.h"
#include <algorithm>
#include <cstring>

namespace RetroRecomp::snes {

	namespace {
		constexpr u32 kFlgZ = 1u << 1;
		constexpr u32 kFlgCy = 1u << 2;
		constexpr u32 kFlgS = 1u << 3;
		constexpr u32 kFlgOv = 1u << 4;
		constexpr u32 kFlgG = 1u << 5;
		constexpr u32 kFlgR = 1u << 6;
		constexpr u32 kFlgAlt1 = 1u << 8;
		constexpr u32 kFlgAlt2 = 1u << 9;
		constexpr u32 kFlgIl = 1u << 10;
		constexpr u32 kFlgIh = 1u << 11;
		constexpr u32 kFlgB = 1u << 12;
		constexpr u32 kFlgIrq = 1u << 15;

		constexpr u32 kPlotTransparent = 1u << 0;
		constexpr u32 kPlotDither = 1u << 1;
		constexpr u32 kPlotHighNibble = 1u << 2;
		constexpr u32 kPlotFreezeHigh = 1u << 3;
		constexpr u32 kPlotObject = 1u << 4;
	}

	SnesGsu::SnesGsu() = default;

	void SnesGsu::attach(SnesBus* bus) {
		bus_ = bus;
	}

	void SnesGsu::reset() {
		regs_.fill(0);
		r_.fill(0);
		sfr_ = pbr_ = rombr_ = rambr_ = cbr_ = 0;
		pipe_ = 1;
		romBuffer_ = lastRamAdr_ = color_ = plotOption_ = 0;
		sign_ = zero_ = carry_ = 0;
		overflow_ = 0;
		sreg_ = dreg_ = 0;
		cacheActive_ = false;
		cacheMask_ = 0;
		irqLine_ = false;
		cycles_ = budget_ = 0;
		costCache_ = 2;
		costMem_ = 6;
		costFmult_ = 14;
		costMult_ = 2;
		screenBase_ = 0;
		screenRealHeight_ = 192;
		screenHeight_ = 192;
		screenMode_ = 0;
		screenDirty_ = true;
		prevScreenMode_ = -1;
		prevScreenHeight_ = -1;
		screenCol_.fill(0);
		screenX_.fill(0);
		if (bus_) {
			bus_->clearGsuRam();
		}
	}

	u8 SnesGsu::readRegister(u16 offset) {
		if (offset >= regs_.size()) {
			return 0;
		}
		const u8 value = regs_[offset];
		if (offset == 0x31) {
			// Reading the upper SFR byte acknowledges the GSU IRQ.
			irqLine_ = false;
			regs_[0x31] = static_cast<u8>(value & 0x7F);
		}
		return value;
	}

	void SnesGsu::writeRegister(u16 offset, u8 value) {
		if (offset >= regs_.size()) {
			return;
		}
		switch (offset) {
			case 0x1F:
				// Writing the high PC byte starts the GSU (SFR.G is set by
				// hardware, matching Snes9x).
				regs_[0x1F] = value;
				regs_[0x30] |= static_cast<u8>(kFlgG);
				break;
			case 0x30: {
				const u8 old = regs_[0x30];
				regs_[0x30] = value;
				if (((old ^ value) & kFlgG) != 0 && (value & kFlgG) == 0) {
					cacheActive_ = false;
					cacheMask_ = 0;
					cbr_ = 0;
				}
				break;
			}
			case 0x33:
			case 0x37:
			case 0x39:
			case 0x3E:
			case 0x3F:
				regs_[offset] = value;
				break;
			case 0x34:
				regs_[0x34] = static_cast<u8>(value & 0x7F);
				break;
			case 0x36:
				regs_[0x36] = static_cast<u8>(value & 0x7F);
				break;
			case 0x38:
				regs_[0x38] = value;
				screenDirty_ = true;
				break;
			case 0x3A:
				regs_[0x3A] = value;
				screenDirty_ = true;
				break;
			case 0x3B:
				// VCR is read-only.
				break;
			case 0x3C:
				regs_[0x3C] = value;
				break;
			default:
				regs_[offset] = value;
				break;
		}
	}

	void SnesGsu::loadFromRegs() {
		for (int i = 0; i < 16; ++i) {
			r_[i] = static_cast<u32>(regs_[i * 2]) | (static_cast<u32>(regs_[i * 2 + 1]) << 8);
		}
		sfr_ = static_cast<u32>(regs_[0x30]) | (static_cast<u32>(regs_[0x31]) << 8);
		pbr_ = regs_[0x34];
		rombr_ = regs_[0x36];
		rambr_ = static_cast<u32>(regs_[0x3C]) & 3u;
		cbr_ = static_cast<u32>(regs_[0x3E]) | (static_cast<u32>(regs_[0x3F]) << 8);
		zero_ = (sfr_ & kFlgZ) ? 0u : 1u;
		sign_ = (sfr_ & kFlgS) << 12;
		overflow_ = static_cast<s32>((sfr_ & kFlgOv) << 16);
		carry_ = (sfr_ & kFlgCy) >> 2;
		updateScreenConfig();
	}

	void SnesGsu::storeToRegs() {
		if (static_cast<u16>(zero_) == 0) {
			sfr_ |= kFlgZ;
		} else {
			sfr_ &= ~kFlgZ;
		}
		if (sign_ & 0x8000) {
			sfr_ |= kFlgS;
		} else {
			sfr_ &= ~kFlgS;
		}
		if (overflow_ >= 0x8000 || overflow_ < -0x8000) {
			sfr_ |= kFlgOv;
		} else {
			sfr_ &= ~kFlgOv;
		}
		if (carry_) {
			sfr_ |= kFlgCy;
		} else {
			sfr_ &= ~kFlgCy;
		}
		for (int i = 0; i < 16; ++i) {
			regs_[i * 2] = static_cast<u8>(r_[i] & 0xFF);
			regs_[i * 2 + 1] = static_cast<u8>((r_[i] >> 8) & 0xFF);
		}
		regs_[0x30] = static_cast<u8>(sfr_ & 0xFF);
		regs_[0x31] = static_cast<u8>((sfr_ >> 8) & 0xFF);
		regs_[0x34] = static_cast<u8>(pbr_ & 0x7F);
		regs_[0x36] = static_cast<u8>(rombr_ & 0x7F);
		regs_[0x3C] = static_cast<u8>(rambr_ & 0xFF);
		regs_[0x3E] = static_cast<u8>(cbr_ & 0xFF);
		regs_[0x3F] = static_cast<u8>((cbr_ >> 8) & 0xFF);
	}

	void SnesGsu::clearFlags() {
		sfr_ &= ~(kFlgAlt1 | kFlgAlt2 | kFlgB);
		sreg_ = dreg_ = 0;
	}

	void SnesGsu::updateRomBuffer() {
		if (!bus_) {
			romBuffer_ = 0;
			return;
		}
		const u32 bank = rombr_ & 0x7F;
		romBuffer_ = bus_->gsuRead((bank << 16) | (r_[14] & 0xFFFF));
	}

	u8 SnesGsu::readRam(u16 addr) const {
		return bus_ ? bus_->gsuRamRead((((rambr_ & 1u) << 16) | addr)) : 0;
	}

	void SnesGsu::writeRam(u16 addr, u8 value) {
		if (bus_) {
			bus_->gsuRamWrite((((rambr_ & 1u) << 16) | addr), value);
		}
	}

	u8 SnesGsu::readRomByte(u32 addr) const {
		return bus_ ? bus_->gsuRead(addr) : 0;
	}

	u8 SnesGsu::readProgramByte(u16 addr) const {
		return bus_ ? bus_->gsuRead(((pbr_ & 0x7Fu) << 16) | addr) : 0;
	}

	void SnesGsu::fetchPipe() {
		pipe_ = readProgramByte(static_cast<u16>(r_[15] & 0xFFFF));
		const u32 cacheOffset = static_cast<u16>(r_[15] - cbr_);
		if (cacheActive_ && cacheOffset < 512) {
			const u32 line = 1u << (cacheOffset >> 4);
			if ((cacheMask_ & line) == 0) {
				cacheMask_ |= line;
				charge(costMem_ << 4);
			}
			charge(costCache_);
		} else {
			charge(costMem_);
		}
	}

	void SnesGsu::updateScreenConfig() {
		const u8 scmr = regs_[0x3A];
		const u8 scbr = regs_[0x38];
		static constexpr int kHeights[4] = { 128, 160, 192, 256 };
		static constexpr int kMult[4] = { 16, 32, 32, 64 };
		const int n = ((scmr & 0x04) ? 1 : 0) | ((scmr & 0x20) ? 2 : 0);
		screenMode_ = scmr & 3;
		screenRealHeight_ = kHeights[n];
		screenHeight_ = (plotOption_ & kPlotObject) ? 256 : screenRealHeight_;
		u32 screenSize = 0;
		if (n == 3) {
			screenSize = (256 / 8) * (256 / 8) * 32;
		} else {
			screenSize = static_cast<u32>((screenRealHeight_ / 8) * (256 / 8) * kMult[screenMode_]);
		}
		screenBase_ = static_cast<u32>(scbr) << 10;
		if (screenBase_ + screenSize > kSnesGsuRamSize) {
			screenBase_ = kSnesGsuRamSize - screenSize;
		}

		if (!screenDirty_ && screenMode_ == prevScreenMode_ && screenHeight_ == prevScreenHeight_) {
			return;
		}
		screenDirty_ = false;
		prevScreenMode_ = screenMode_;
		prevScreenHeight_ = screenHeight_;

		for (int i = 0; i < 32; ++i) {
			u32 col = 0;
			u32 xpos = 0;
			switch (screenHeight_) {
				case 128:
					if (screenMode_ == 0) {
						col = static_cast<u32>(i) << 4;
						xpos = static_cast<u32>(i) << 8;
					} else if (screenMode_ == 1) {
						col = static_cast<u32>(i) << 5;
						xpos = static_cast<u32>(i) << 9;
					} else {
						col = static_cast<u32>(i) << 6;
						xpos = static_cast<u32>(i) << 10;
					}
					break;
				case 160:
					if (screenMode_ == 0) {
						col = static_cast<u32>(i) << 4;
						xpos = (static_cast<u32>(i) << 8) + (static_cast<u32>(i) << 6);
					} else if (screenMode_ == 1) {
						col = static_cast<u32>(i) << 5;
						xpos = (static_cast<u32>(i) << 9) + (static_cast<u32>(i) << 7);
					} else {
						col = static_cast<u32>(i) << 6;
						xpos = (static_cast<u32>(i) << 10) + (static_cast<u32>(i) << 8);
					}
					break;
				case 192:
					if (screenMode_ == 0) {
						col = static_cast<u32>(i) << 4;
						xpos = (static_cast<u32>(i) << 8) + (static_cast<u32>(i) << 7);
					} else if (screenMode_ == 1) {
						col = static_cast<u32>(i) << 5;
						xpos = (static_cast<u32>(i) << 9) + (static_cast<u32>(i) << 8);
					} else {
						col = static_cast<u32>(i) << 6;
						xpos = (static_cast<u32>(i) << 10) + (static_cast<u32>(i) << 9);
					}
					break;
				default: // 256
					if (screenMode_ == 0) {
						col = ((static_cast<u32>(i) & 0x10) << 9) + ((static_cast<u32>(i) & 0x0F) << 8);
						xpos = ((static_cast<u32>(i) & 0x10) << 8) + ((static_cast<u32>(i) & 0x0F) << 4);
					} else if (screenMode_ == 1) {
						col = ((static_cast<u32>(i) & 0x10) << 10) + ((static_cast<u32>(i) & 0x0F) << 9);
						xpos = ((static_cast<u32>(i) & 0x10) << 9) + ((static_cast<u32>(i) & 0x0F) << 5);
					} else {
						col = ((static_cast<u32>(i) & 0x10) << 11) + ((static_cast<u32>(i) & 0x0F) << 10);
						xpos = ((static_cast<u32>(i) & 0x10) << 10) + ((static_cast<u32>(i) & 0x0F) << 6);
					}
					break;
			}
			screenCol_[i] = col;
			screenX_[i] = xpos;
		}
	}

	void SnesGsu::doBranch(bool cond) {
		const u8 displacement = static_cast<u8>(pipe_);
		r_[15]++;
		fetchPipe();
		if (cond) {
			r_[15] += static_cast<u32>(static_cast<s32>(static_cast<s8>(displacement)));
		} else {
			r_[15]++;
		}
	}

	void SnesGsu::doStop() {
		sfr_ &= ~kFlgG;
		if ((regs_[0x37] & 0x80) == 0) {
			sfr_ |= kFlgIrq;
		}
		plotOption_ = 0;
		pipe_ = 1;
		clearFlags();
		r_[15]++;
	}

	void SnesGsu::doCache() {
		const u32 c = r_[15] & 0xFFF0;
		if (cbr_ != c || !cacheActive_) {
			cbr_ = 0;
			cacheActive_ = false;
			cacheMask_ = 0;
			cbr_ = c;
			cacheActive_ = true;
		}
		clearFlags();
		r_[15]++;
	}

	void SnesGsu::doJmp(int reg, bool longJump) {
		if (!longJump) {
			r_[15] = r_[reg];
			clearFlags();
			return;
		}
		pbr_ = r_[reg] & 0x7F;
		r_[15] = sregValue();
		cacheActive_ = false;
		doCache();
		r_[15]--;
	}

	void SnesGsu::doLink(int reg, int immediate) {
		(void)reg;
		r_[11] = r_[15] + static_cast<u32>(immediate);
		clearFlags();
		r_[15]++;
	}

	void SnesGsu::doLoop() {
		r_[12]--;
		sign_ = r_[12];
		zero_ = r_[12];
		if (static_cast<u16>(r_[12]) != 0) {
			r_[15] = r_[13];
		} else {
			r_[15]++;
		}
		clearFlags();
	}

	void SnesGsu::doAlt(int bits) {
		sfr_ |= static_cast<u32>(bits);
		sfr_ &= ~kFlgB;
		r_[15]++;
	}

	void SnesGsu::doTo(int reg) {
		if (flag(kFlgB)) {
			r_[reg] = sregValue();
			clearFlags();
			if (reg == 14) {
				updateRomBuffer();
			}
			if (reg != 15) {
				r_[15]++;
			}
			return;
		}
		if (reg == 15) {
			dreg_ = 15;
			r_[15]++;
			return;
		}
		dreg_ = static_cast<u8>(reg);
		r_[15]++;
	}

	void SnesGsu::doWith(int reg) {
		sfr_ |= kFlgB;
		sreg_ = dreg_ = static_cast<u8>(reg);
		r_[15]++;
	}

	void SnesGsu::doFrom(int reg) {
		if (flag(kFlgB)) {
			const u32 v = r_[reg];
			r_[15]++;
			setDreg(v);
			overflow_ = static_cast<s32>((v & 0x80u) << 16);
			sign_ = v;
			zero_ = v;
			clearFlags();
		} else {
			sreg_ = static_cast<u8>(reg);
			r_[15]++;
		}
	}

	void SnesGsu::doStoreWord(int reg) {
		charge(costMem_ << 1);
		lastRamAdr_ = r_[reg];
		const u16 addr = static_cast<u16>(lastRamAdr_);
		const u32 src = sregValue();
		writeRam(addr, static_cast<u8>(src & 0xFF));
		writeRam(static_cast<u16>(addr ^ 1), static_cast<u8>((src >> 8) & 0xFF));
		clearFlags();
		r_[15]++;
	}

	void SnesGsu::doStoreByte(int reg) {
		charge(costMem_);
		lastRamAdr_ = r_[reg];
		writeRam(static_cast<u16>(lastRamAdr_), static_cast<u8>(sregValue() & 0xFF));
		clearFlags();
		r_[15]++;
	}

	void SnesGsu::doLoadWord(int reg) {
		charge(costMem_ << 1);
		lastRamAdr_ = r_[reg];
		const u16 addr = static_cast<u16>(lastRamAdr_);
		const u32 v = static_cast<u32>(readRam(addr)) | (static_cast<u32>(readRam(static_cast<u16>(addr ^ 1))) << 8);
		r_[15]++;
		setDreg(v);
		clearFlags();
	}

	void SnesGsu::doLoadByte(int reg) {
		charge(costMem_);
		lastRamAdr_ = r_[reg];
		const u32 v = readRam(static_cast<u16>(lastRamAdr_));
		r_[15]++;
		setDreg(v);
		clearFlags();
	}

	void SnesGsu::doIbt(int reg) {
		const u8 v = static_cast<u8>(pipe_);
		r_[15]++;
		fetchPipe();
		r_[15]++;
		r_[reg] = static_cast<u32>(static_cast<s32>(static_cast<s8>(v)));
		if (reg == 14) {
			updateRomBuffer();
		}
		clearFlags();
	}

	void SnesGsu::doIwt(int reg) {
		u32 v = pipe_;
		r_[15]++;
		fetchPipe();
		r_[15]++;
		v |= (pipe_ & 0xFF) << 8;
		fetchPipe();
		r_[15]++;
		r_[reg] = v;
		if (reg == 14) {
			updateRomBuffer();
		}
		clearFlags();
	}

	void SnesGsu::doLms(int reg) {
		charge(costMem_ << 1);
		lastRamAdr_ = (pipe_ & 0xFF) << 1;
		r_[15]++;
		fetchPipe();
		r_[15]++;
		const u16 addr = static_cast<u16>(lastRamAdr_);
		r_[reg] = static_cast<u32>(readRam(addr)) | (static_cast<u32>(readRam(static_cast<u16>(addr + 1))) << 8);
		if (reg == 14) {
			updateRomBuffer();
		}
		clearFlags();
	}

	void SnesGsu::doSms(int reg) {
		charge(costMem_ << 1);
		const u32 v = r_[reg];
		lastRamAdr_ = (pipe_ & 0xFF) << 1;
		r_[15]++;
		fetchPipe();
		const u16 addr = static_cast<u16>(lastRamAdr_);
		writeRam(addr, static_cast<u8>(v & 0xFF));
		writeRam(static_cast<u16>(addr + 1), static_cast<u8>((v >> 8) & 0xFF));
		clearFlags();
		r_[15]++;
	}

	void SnesGsu::doLm(int reg) {
		charge(costMem_ << 1);
		lastRamAdr_ = pipe_ & 0xFF;
		r_[15]++;
		fetchPipe();
		r_[15]++;
		lastRamAdr_ |= static_cast<u32>(pipe_ & 0xFF) << 8;
		fetchPipe();
		r_[15]++;
		const u16 addr = static_cast<u16>(lastRamAdr_);
		r_[reg] = static_cast<u32>(readRam(addr)) | (static_cast<u32>(readRam(static_cast<u16>(addr ^ 1))) << 8);
		if (reg == 14) {
			updateRomBuffer();
		}
		clearFlags();
	}

	void SnesGsu::doSm(int reg) {
		charge(costMem_ << 1);
		const u32 v = r_[reg];
		lastRamAdr_ = pipe_ & 0xFF;
		r_[15]++;
		fetchPipe();
		r_[15]++;
		lastRamAdr_ |= static_cast<u32>(pipe_ & 0xFF) << 8;
		fetchPipe();
		const u16 addr = static_cast<u16>(lastRamAdr_);
		writeRam(addr, static_cast<u8>(v & 0xFF));
		writeRam(static_cast<u16>(addr ^ 1), static_cast<u8>((v >> 8) & 0xFF));
		clearFlags();
		r_[15]++;
	}

	void SnesGsu::doSbk() {
		charge(costMem_ << 1);
		const u16 addr = static_cast<u16>(lastRamAdr_);
		const u32 src = sregValue();
		writeRam(addr, static_cast<u8>(src & 0xFF));
		writeRam(static_cast<u16>(addr ^ 1), static_cast<u8>((src >> 8) & 0xFF));
		clearFlags();
		r_[15]++;
	}

	void SnesGsu::doGetb(int variant) {
		charge(costMem_);
		u32 v = 0;
		switch (variant) {
			case 0:
				v = romBuffer_;
				break;
			case 1:
				v = (sregValue() & 0xFFu) | ((romBuffer_ & 0xFFu) << 8);
				break;
			case 2:
				v = (sregValue() & 0xFF00u) | (romBuffer_ & 0xFFu);
				break;
			default:
				v = static_cast<u32>(static_cast<s32>(static_cast<s8>(romBuffer_ & 0xFF)));
				break;
		}
		r_[15]++;
		setDreg(v);
		clearFlags();
	}

	void SnesGsu::doGetc() {
		u8 c = static_cast<u8>(romBuffer_);
		if (plotOption_ & kPlotHighNibble) {
			c = static_cast<u8>((c & 0xF0) | (c >> 4));
		}
		if (plotOption_ & kPlotFreezeHigh) {
			color_ = (color_ & 0xF0u) | (c & 0x0Fu);
		} else {
			color_ = c;
		}
		clearFlags();
		r_[15]++;
	}

	void SnesGsu::doRamb() {
		rambr_ = sregValue() & 3u;
		clearFlags();
		r_[15]++;
	}

	void SnesGsu::doRomb() {
		rombr_ = sregValue() & 0x7Fu;
		clearFlags();
		r_[15]++;
	}

	void SnesGsu::doInc(int reg) {
		r_[reg] += 1;
		sign_ = r_[reg];
		zero_ = r_[reg];
		clearFlags();
		r_[15]++;
		if (reg == 14) {
			updateRomBuffer();
		}
	}

	void SnesGsu::doDec(int reg) {
		r_[reg] -= 1;
		sign_ = r_[reg];
		zero_ = r_[reg];
		clearFlags();
		r_[15]++;
		if (reg == 14) {
			updateRomBuffer();
		}
	}

	void SnesGsu::doAnd(u32 rhs) {
		const u32 v = sregValue() & rhs;
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		clearFlags();
	}

	void SnesGsu::doBic(u32 rhs) {
		const u32 v = sregValue() & ~rhs;
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		clearFlags();
	}

	void SnesGsu::doOr(u32 rhs) {
		const u32 v = sregValue() | rhs;
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		clearFlags();
	}

	void SnesGsu::doXor(u32 rhs) {
		const u32 v = sregValue() ^ rhs;
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		clearFlags();
	}

	void SnesGsu::doMult8(u32 rhs, bool signedMul, bool immediate) {
		charge(costMult_);
		s32 a = 0;
		s32 b = 0;
		if (signedMul) {
			a = static_cast<s8>(sregValue() & 0xFF);
			b = immediate ? static_cast<s32>(rhs & 0x0F) : static_cast<s32>(static_cast<s8>(rhs & 0xFF));
		} else {
			a = static_cast<u8>(sregValue() & 0xFF);
			b = immediate ? static_cast<s32>(rhs & 0x0F) : static_cast<s32>(static_cast<u8>(rhs & 0xFF));
		}
		const u32 v = static_cast<u32>(a * b);
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		clearFlags();
	}

	void SnesGsu::doRegAdd(int reg, bool withCarry) {
		const u32 a = sregValue();
		const u32 b = r_[reg];
		const s32 s = static_cast<s32>(static_cast<u16>(a)) + static_cast<s32>(static_cast<u16>(b)) + (withCarry ? static_cast<s32>(static_cast<s16>(carry_)) : 0);
		carry_ = (s >= 0x10000) ? 1u : 0u;
		overflow_ = static_cast<s32>(~(a ^ b) & (b ^ static_cast<u32>(s)) & 0x8000u);
		sign_ = static_cast<u32>(s);
		zero_ = static_cast<u32>(s);
		r_[15]++;
		setDreg(static_cast<u32>(s));
		clearFlags();
	}

	void SnesGsu::doImmediateAdd(int imm, bool withCarry) {
		const u32 a = sregValue();
		const s32 s = static_cast<s32>(static_cast<u16>(a)) + imm + (withCarry ? static_cast<s32>(static_cast<s16>(carry_)) : 0);
		carry_ = (s >= 0x10000) ? 1u : 0u;
		overflow_ = static_cast<s32>(~(a ^ static_cast<u32>(imm)) & (static_cast<u32>(imm) ^ static_cast<u32>(s)) & 0x8000u);
		sign_ = static_cast<u32>(s);
		zero_ = static_cast<u32>(s);
		r_[15]++;
		setDreg(static_cast<u32>(s));
		clearFlags();
	}

	void SnesGsu::doRegSub(int reg, bool withCarry, bool compareOnly) {
		const u32 a = sregValue();
		const u32 b = r_[reg];
		const s32 borrow = withCarry ? static_cast<s32>(static_cast<u16>(carry_ ^ 1u)) : 0;
		const s32 s = static_cast<s32>(static_cast<u16>(a)) - static_cast<s32>(static_cast<u16>(b)) - borrow;
		carry_ = (s >= 0) ? 1u : 0u;
		overflow_ = static_cast<s32>((a ^ b) & (a ^ static_cast<u32>(s)) & 0x8000u);
		sign_ = static_cast<u32>(s);
		zero_ = static_cast<u32>(s);
		r_[15]++;
		if (!compareOnly) {
			setDreg(static_cast<u32>(s));
		}
		clearFlags();
	}

	void SnesGsu::doImmediateSub(int imm) {
		const u32 a = sregValue();
		const s32 s = static_cast<s32>(static_cast<u16>(a)) - imm;
		carry_ = (s >= 0) ? 1u : 0u;
		overflow_ = static_cast<s32>((a ^ static_cast<u32>(imm)) & (a ^ static_cast<u32>(s)) & 0x8000u);
		sign_ = static_cast<u32>(s);
		zero_ = static_cast<u32>(s);
		r_[15]++;
		setDreg(static_cast<u32>(s));
		clearFlags();
	}

	void SnesGsu::doLsr() {
		carry_ = sregValue() & 1u;
		const u32 v = static_cast<u16>(sregValue()) >> 1;
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		clearFlags();
	}

	void SnesGsu::doRol() {
		const u32 v = static_cast<u16>((sregValue() << 1) + carry_);
		carry_ = (sregValue() >> 15) & 1u;
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		clearFlags();
	}

	void SnesGsu::doAsr() {
		carry_ = sregValue() & 1u;
		const u32 v = static_cast<u32>(static_cast<s16>(sregValue()) >> 1);
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		clearFlags();
	}

	void SnesGsu::doDiv2() {
		const s32 s = static_cast<s16>(sregValue());
		carry_ = static_cast<u32>(s & 1);
		const u32 v = (s == -1) ? 0u : static_cast<u32>(s >> 1);
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		clearFlags();
	}

	void SnesGsu::doRor() {
		const u32 v = (static_cast<u16>(sregValue()) >> 1) | ((carry_ & 1u) << 15);
		carry_ = sregValue() & 1u;
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		clearFlags();
	}

	void SnesGsu::doSex() {
		const u32 v = static_cast<u32>(static_cast<s32>(static_cast<s8>(sregValue() & 0xFF)));
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		clearFlags();
	}

	void SnesGsu::doLob() {
		const u32 v = sregValue() & 0xFFu;
		r_[15]++;
		setDreg(v);
		sign_ = v << 8;
		zero_ = v << 8;
		clearFlags();
	}

	void SnesGsu::doHib() {
		const u32 v = (sregValue() >> 8) & 0xFFu;
		r_[15]++;
		setDreg(v);
		sign_ = v << 8;
		zero_ = v << 8;
		clearFlags();
	}

	void SnesGsu::doFmult() {
		charge(costFmult_);
		const u32 c = static_cast<u32>(static_cast<s32>(static_cast<s16>(sregValue())) * static_cast<s32>(static_cast<s16>(r_[6])));
		const u32 v = c >> 16;
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		carry_ = (c >> 15) & 1u;
		clearFlags();
	}

	void SnesGsu::doLmult() {
		charge(costFmult_);
		const u32 c = static_cast<u32>(static_cast<s32>(static_cast<s16>(sregValue())) * static_cast<s32>(static_cast<s16>(r_[6])));
		r_[4] = c;
		const u32 v = c >> 16;
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		carry_ = (r_[4] >> 15) & 1u;
		clearFlags();
	}

	void SnesGsu::doMerge() {
		const u32 v = (r_[7] & 0xFF00u) | ((r_[8] & 0xFF00u) >> 8);
		r_[15]++;
		setDreg(v);
		overflow_ = static_cast<s32>((v & 0xC0C0u) << 16);
		zero_ = (v & 0xF0F0u) ? 0u : 1u;
		sign_ = (v | (v << 8)) & 0x8000u;
		carry_ = (v & 0xE0E0u) ? 1u : 0u;
		clearFlags();
	}

	void SnesGsu::doSwap() {
		const u8 c = static_cast<u8>(sregValue() & 0xFF);
		const u8 d = static_cast<u8>((sregValue() >> 8) & 0xFF);
		const u32 v = (static_cast<u32>(c) << 8) | d;
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		clearFlags();
	}

	void SnesGsu::doColor() {
		u8 c = static_cast<u8>(sregValue() & 0xFF);
		if (plotOption_ & kPlotHighNibble) {
			c = static_cast<u8>((c & 0xF0) | (c >> 4));
		}
		if (plotOption_ & kPlotFreezeHigh) {
			color_ = (color_ & 0xF0u) | (c & 0x0Fu);
		} else {
			color_ = c;
		}
		clearFlags();
		r_[15]++;
	}

	void SnesGsu::doCmode() {
		plotOption_ = sregValue();
		updateScreenConfig();
		clearFlags();
		r_[15]++;
	}

	void SnesGsu::doNot() {
		const u32 v = ~sregValue();
		r_[15]++;
		setDreg(v);
		setSignZero(v);
		clearFlags();
	}

	void SnesGsu::doPlot() {
		const u32 x = r_[1] & 0xFFu;
		const u32 y = r_[2] & 0xFFu;
		const int mode = screenMode_;
		if (mode == 0) {
			charge(((costMem_ << 1) >> 3) + 1);
		} else if (mode == 3) {
			charge(costMem_ + 1);
		} else {
			charge(((costMem_ << 2) >> 3) + 1);
		}
		r_[15]++;
		clearFlags();
		r_[1]++;
		if (static_cast<int>(y) >= screenHeight_) {
			return;
		}

		const u32 addr = (screenBase_ + screenCol_[y >> 3] + screenX_[x >> 3] + ((y & 7) << 1)) & (kSnesGsuRamSize - 1);
		const u8 bit = static_cast<u8>(0x80u >> (x & 7));
		u8 c = static_cast<u8>(color_ & 0xFF);
		if (mode == 0) {
			if ((plotOption_ & kPlotTransparent) == 0 && (c & 0x0F) == 0) {
				return;
			}
			if (plotOption_ & kPlotDither) {
				c = ((x ^ y) & 1) ? static_cast<u8>(color_ >> 4) : static_cast<u8>(color_);
			}
			u8 a0 = bus_->gsuRamRead(addr);
			u8 a1 = bus_->gsuRamRead(addr + 1);
			a0 = (c & 1) ? static_cast<u8>(a0 | bit) : static_cast<u8>(a0 & ~bit);
			a1 = (c & 2) ? static_cast<u8>(a1 | bit) : static_cast<u8>(a1 & ~bit);
			bus_->gsuRamWrite(addr, a0);
			bus_->gsuRamWrite(addr + 1, a1);
			return;
		}
		if (mode == 1 || mode == 2) {
			if ((plotOption_ & kPlotTransparent) == 0 && (c & 0x0F) == 0) {
				return;
			}
			if (plotOption_ & kPlotDither) {
				c = ((x ^ y) & 1) ? static_cast<u8>(color_ >> 4) : static_cast<u8>(color_);
			}
			const u16 offsets[4] = { 0, 1, 0x10, 0x11 };
			for (int j = 0; j < 4; ++j) {
				const u32 a = (addr + offsets[j]) & (kSnesGsuRamSize - 1);
				u8 v = bus_->gsuRamRead(a);
				v = (c & (1u << j)) ? static_cast<u8>(v | bit) : static_cast<u8>(v & ~bit);
				bus_->gsuRamWrite(a, v);
			}
			return;
		}
		if ((plotOption_ & kPlotTransparent) == 0) {
			if ((plotOption_ & kPlotFreezeHigh) && (c & 0x0F) == 0) {
				return;
			}
			if ((plotOption_ & kPlotFreezeHigh) == 0 && c == 0) {
				return;
			}
		}
		const u16 offsets[8] = { 0, 1, 0x10, 0x11, 0x20, 0x21, 0x30, 0x31 };
		for (int j = 0; j < 8; ++j) {
			const u32 a = (addr + offsets[j]) & (kSnesGsuRamSize - 1);
			u8 v = bus_->gsuRamRead(a);
			v = (c & (1u << j)) ? static_cast<u8>(v | bit) : static_cast<u8>(v & ~bit);
			bus_->gsuRamWrite(a, v);
		}
	}

	void SnesGsu::doRpix() {
		const u32 x = r_[1] & 0xFFu;
		const u32 y = r_[2] & 0xFFu;
		const int mode = screenMode_;
		if (mode == 0) {
			charge(costMem_ << 1);
		} else if (mode == 3) {
			charge(costMem_ << 3);
		} else {
			charge(costMem_ << 2);
		}
		r_[15]++;
		if (static_cast<int>(y) >= screenHeight_) {
			return;
		}
		const u32 addr = (screenBase_ + screenCol_[y >> 3] + screenX_[x >> 3] + ((y & 7) << 1)) & (kSnesGsuRamSize - 1);
		const u8 bit = static_cast<u8>(0x80u >> (x & 7));
		u32 result = 0;
		if (mode == 0) {
			result |= (bus_->gsuRamRead(addr) & bit) ? 1u : 0u;
			result |= (bus_->gsuRamRead(addr + 1) & bit) ? 2u : 0u;
		} else if (mode == 1 || mode == 2) {
			const u16 offsets[4] = { 0, 1, 0x10, 0x11 };
			for (int j = 0; j < 4; ++j) {
				const u32 a = (addr + offsets[j]) & (kSnesGsuRamSize - 1);
				if (bus_->gsuRamRead(a) & bit) {
					result |= 1u << j;
				}
			}
		} else {
			const u16 offsets[8] = { 0, 1, 0x10, 0x11, 0x20, 0x21, 0x30, 0x31 };
			for (int j = 0; j < 8; ++j) {
				const u32 a = (addr + offsets[j]) & (kSnesGsuRamSize - 1);
				if (bus_->gsuRamRead(a) & bit) {
					result |= 1u << j;
				}
			}
		}
		setDreg(result);
		if (mode == 3) {
			zero_ = dregValue();
		}
		clearFlags();
	}

	void SnesGsu::step() {
		const u8 op = static_cast<u8>(pipe_);
		fetchPipe();
		execute(op);
	}

	void SnesGsu::execute(u8 op) {
		const int reg = op & 0x0F;
		const int alt = ((sfr_ & kFlgAlt1) ? 1 : 0) | ((sfr_ & kFlgAlt2) ? 2 : 0);
		const bool alt1Bit = (sfr_ & kFlgAlt1) != 0;
		const bool testOv = (overflow_ >= 0x8000 || overflow_ < -0x8000);
		const bool testS = (sign_ & 0x8000) != 0;
		const bool testZ = static_cast<u16>(zero_) == 0;
		const bool testCy = (carry_ & 1u) != 0;

		switch (op >> 4) {
			case 0x0:
				switch (op) {
					case 0x00:
						doStop();
						break;
					case 0x01:
						clearFlags();
						r_[15]++;
						break;
					case 0x02:
						doCache();
						break;
					case 0x03:
						doLsr();
						break;
					case 0x04:
						doRol();
						break;
					case 0x05:
						doBranch(true);
						break;
					case 0x06:
						doBranch(testS == testOv);
						break;
					case 0x07:
						doBranch(testS != testOv);
						break;
					case 0x08:
						doBranch(!testZ);
						break;
					case 0x09:
						doBranch(testZ);
						break;
					case 0x0A:
						doBranch(!testS);
						break;
					case 0x0B:
						doBranch(testS);
						break;
					case 0x0C:
						doBranch(!testCy);
						break;
					case 0x0D:
						doBranch(testCy);
						break;
					case 0x0E:
						doBranch(!testOv);
						break;
					case 0x0F:
						doBranch(testOv);
						break;
				}
				break;
			case 0x1:
				doTo(reg);
				break;
			case 0x2:
				doWith(reg);
				break;
			case 0x3:
				if (op <= 0x3B) {
					if (alt1Bit) {
						doStoreByte(reg);
					} else {
						doStoreWord(reg);
					}
				} else if (op == 0x3C) {
					doLoop();
				} else if (op == 0x3D) {
					doAlt(kFlgAlt1);
				} else if (op == 0x3E) {
					doAlt(kFlgAlt2);
				} else {
					doAlt(kFlgAlt1 | kFlgAlt2);
				}
				break;
			case 0x4:
				if (op <= 0x4B) {
					if (alt1Bit) {
						doLoadByte(reg);
					} else {
						doLoadWord(reg);
					}
				} else if (op == 0x4C) {
					if (alt1Bit) {
						doRpix();
					} else {
						doPlot();
					}
				} else if (op == 0x4D) {
					doSwap();
				} else if (op == 0x4E) {
					if (alt1Bit) {
						doCmode();
					} else {
						doColor();
					}
				} else {
					doNot();
				}
				break;
			case 0x5:
				if (alt == 0) {
					doRegAdd(reg, false);
				} else if (alt == 1) {
					doRegAdd(reg, true);
				} else if (alt == 2) {
					doImmediateAdd(reg, false);
				} else {
					doImmediateAdd(reg, true);
				}
				break;
			case 0x6:
				if (alt == 0) {
					doRegSub(reg, false, false);
				} else if (alt == 1) {
					doRegSub(reg, true, false);
				} else if (alt == 2) {
					doImmediateSub(reg);
				} else {
					doRegSub(reg, false, true);
				}
				break;
			case 0x7:
				if (op == 0x70) {
					doMerge();
				} else if (alt == 0) {
					doAnd(r_[reg]);
				} else if (alt == 1) {
					doBic(r_[reg]);
				} else if (alt == 2) {
					doAnd(static_cast<u32>(reg));
				} else {
					doBic(static_cast<u32>(reg));
				}
				break;
			case 0x8:
				if (alt == 0) {
					doMult8(r_[reg], true, false);
				} else if (alt == 1) {
					doMult8(r_[reg], false, false);
				} else if (alt == 2) {
					doMult8(static_cast<u32>(reg), true, true);
				} else {
					doMult8(static_cast<u32>(reg), false, true);
				}
				break;
			case 0x9:
				if (op == 0x90) {
					doSbk();
				} else if (op >= 0x91 && op <= 0x94) {
					doLink(reg, reg);
				} else if (op == 0x95) {
					doSex();
				} else if (op == 0x96) {
					if (alt1Bit) {
						doDiv2();
					} else {
						doAsr();
					}
				} else if (op == 0x97) {
					doRor();
				} else if (op >= 0x98 && op <= 0x9D) {
					doJmp(reg, alt1Bit);
				} else if (op == 0x9E) {
					doLob();
				} else {
					if (alt1Bit) {
						doLmult();
					} else {
						doFmult();
					}
				}
				break;
			case 0xA:
				if (alt == 0) {
					doIbt(reg);
				} else if (alt == 2) {
					doSms(reg);
				} else {
					doLms(reg);
				}
				break;
			case 0xB:
				doFrom(reg);
				break;
			case 0xC:
				if (op == 0xC0) {
					doHib();
				} else if (alt == 0) {
					doOr(r_[reg]);
				} else if (alt == 1) {
					doXor(r_[reg]);
				} else if (alt == 2) {
					doOr(static_cast<u32>(reg));
				} else {
					doXor(static_cast<u32>(reg));
				}
				break;
			case 0xD:
				if (op <= 0xDE) {
					doInc(reg);
				} else if (alt == 0 || alt == 1) {
					doGetc();
				} else if (alt == 2) {
					doRamb();
				} else {
					doRomb();
				}
				break;
			case 0xE:
				if (op <= 0xEE) {
					doDec(reg);
				} else if (alt == 0) {
					doGetb(0);
				} else if (alt == 1) {
					doGetb(1);
				} else if (alt == 2) {
					doGetb(2);
				} else {
					doGetb(3);
				}
				break;
			case 0xF:
				if (alt == 0) {
					doIwt(reg);
				} else if (alt == 2) {
					doSm(reg);
				} else {
					doLm(reg);
				}
				break;
			default:
				break;
		}
	}

	bool SnesGsu::checkStartAddress() const {
		if (cacheActive_ && r_[15] >= cbr_ && r_[15] < cbr_ + 512) {
			return true;
		}
		const u8 scmr = regs_[0x3A];
		if ((scmr & 0x10) != 0) {
			if (pbr_ <= 0x5F || pbr_ >= 0x80) {
				return true;
			}
		}
		if (pbr_ <= 0x7F && (scmr & 0x08) != 0) {
			return true;
		}
		return false;
	}

	void SnesGsu::runBudget(u32 masterCycles) {
		if (masterCycles == 0 || !running() || !bus_) {
			return;
		}
		loadFromRegs();

		if (!checkStartAddress()) {
			sfr_ &= ~kFlgG;
			storeToRegs();
			return;
		}

		const bool fastClock = (regs_[0x39] & 1) != 0;
		const bool fastMul = (regs_[0x37] & 0x20) != 0;
		costCache_ = fastClock ? 1 : 2;
		costMem_ = fastClock ? 5 : 6;
		costFmult_ = (fastMul ? 3 : 7) * (fastClock ? 1 : 2);
		costMult_ = fastMul ? 1 : 2;

		sfr_ &= ~kFlgIrq;
		cycles_ = 0;
		budget_ = masterCycles;
		while ((sfr_ & kFlgG) != 0 && cycles_ < budget_) {
			step();
		}
		storeToRegs();
		if ((sfr_ & kFlgG) == 0 && (sfr_ & kFlgIrq) != 0) {
			irqLine_ = true;
		}
	}

} // namespace RetroRecomp::snes
