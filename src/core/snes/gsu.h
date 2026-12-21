#pragma once
// Super FX / Super FX 2 (GSU) coprocessor baseline. The SNES CPU talks to the
// chip through the six system-bank windows mapped at $3000-$32FF and shares
// the 128 KiB GSU RAM through the $00:6000-$7FFF / $70-$71 windows handled by
// SnesBus. Instructions execute from ROM or GSU RAM using the PBR bank.
#include "common/types.h"
#include <array>

namespace RetroRecomp::snes {

	class SnesBus;

	class SnesGsu {
	public:
		friend class SnesMachine;
		SnesGsu();

		void attach(SnesBus* bus);
		void reset();

		u8 readRegister(u16 offset);
		void writeRegister(u16 offset, u8 value);

		// Advance the GSU by at most `masterCycles` 21.477 MHz master clocks.
		// No-op when the G flag is clear.
		void runBudget(u32 masterCycles);

		bool running() const {
			return (regs_[0x30] & 0x20) != 0; // SFR.G
		}
		bool irqPending() const {
			return irqLine_;
		}
		u8 registerByte(u16 offset) const {
			return offset < regs_.size() ? regs_[offset] : 0;
		}

	private:
		SnesBus* bus_ = nullptr;
		// CPU-visible $3000-$32FF register and cache RAM image.
		std::array<u8, 0x300> regs_ {};

		// Internal architectural state synchronized with regs_ around each run.
		std::array<u32, 16> r_ {};
		u32 sfr_ = 0;
		u32 pbr_ = 0;
		u32 rombr_ = 0;
		u32 rambr_ = 0;
		u32 cbr_ = 0;
		u32 pipe_ = 1;
		u32 romBuffer_ = 0;
		u32 lastRamAdr_ = 0;
		u32 color_ = 0;
		u32 plotOption_ = 0;
		u32 sign_ = 0;
		u32 zero_ = 0;
		u32 carry_ = 0;
		s32 overflow_ = 0;
		u8 sreg_ = 0;
		u8 dreg_ = 0;
		bool cacheActive_ = false;
		u32 cacheMask_ = 0;
		bool irqLine_ = false;

		// Per-run cycle budget and CLSR/CFGR-derived costs.
		u32 cycles_ = 0;
		u32 budget_ = 0;
		u32 costCache_ = 2;
		u32 costMem_ = 6;
		u32 costFmult_ = 14;
		u32 costMult_ = 2;

		// Screen configuration/pointers derived from SCMR/SCBR/POR.
		u32 screenBase_ = 0;
		int screenRealHeight_ = 192;
		int screenHeight_ = 192;
		int screenMode_ = 0;
		bool screenDirty_ = true;
		int prevScreenMode_ = -1;
		int prevScreenHeight_ = -1;
		std::array<u32, 32> screenCol_ {};
		std::array<u32, 32> screenX_ {};

		void loadFromRegs();
		void storeToRegs();
		bool checkStartAddress() const;
		void updateScreenConfig();
		void updateRomBuffer();
		void clearFlags();

		u8 readRam(u16 addr) const;
		void writeRam(u16 addr, u8 value);
		u8 readRomByte(u32 addr) const;
		u8 readProgramByte(u16 addr) const;
		void fetchPipe();
		void charge(u32 cycles) {
			cycles_ += cycles;
		}

		void step();
		void execute(u8 op);

		// Memory/register helpers.
		u32 sregValue() const {
			return r_[sreg_];
		}
		u32 dregValue() const {
			return r_[dreg_];
		}
		void setDreg(u32 value) {
			r_[dreg_] = value;
			if (dreg_ == 14) {
				updateRomBuffer();
			}
		}
		bool flag(u32 bit) const {
			return (sfr_ & bit) != 0;
		}

		void opAdd(u32 a, u32 b, bool withCarry);
		void opSub(u32 a, u32 b, bool withCarry, bool compareOnly);
		void setSignZero(u32 v) {
			sign_ = v;
			zero_ = v;
		}
		void doBranch(bool cond);
		void doTo(int reg);
		void doWith(int reg);
		void doFrom(int reg);
		void doStoreWord(int reg);
		void doStoreByte(int reg);
		void doLoadWord(int reg);
		void doLoadByte(int reg);
		void doIbt(int reg);
		void doIwt(int reg);
		void doLms(int reg);
		void doSms(int reg);
		void doLm(int reg);
		void doSm(int reg);
		void doPlot();
		void doRpix();
		void doSwap();
		void doColor();
		void doCmode();
		void doNot();
		void doMerge();
		void doLsr();
		void doRol();
		void doAsr();
		void doDiv2();
		void doRor();
		void doLob();
		void doHib();
		void doSex();
		void doFmult();
		void doLmult();
		void doJmp(int reg, bool longJump);
		void doLink(int reg, int immediate);
		void doLoop();
		void doAlt(int bits);
		void doCache();
		void doStop();
		void doSbk();
		void doGetb(int variant);
		void doGetc();
		void doRamb();
		void doRomb();
		void doInc(int reg);
		void doDec(int reg);
		void doAnd(u32 rhs);
		void doBic(u32 rhs);
		void doOr(u32 rhs);
		void doXor(u32 rhs);
		void doMult8(u32 rhs, bool signedMul, bool immediate = false);
		void doImmediateAdd(int imm, bool withCarry);
		void doImmediateSub(int imm);
		void doRegAdd(int reg, bool withCarry);
		void doRegSub(int reg, bool withCarry, bool compareOnly);
	};

} // namespace RetroRecomp::snes
