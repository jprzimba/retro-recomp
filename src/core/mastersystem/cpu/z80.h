#pragma once
// Zilog Z80 CPU used by the Master System core.
// The Z80 is the Master System's main CPU; it runs on the SMS bus (ROM mapper,
// 8 KiB RAM, VDP and I/O ports). This is the platform's own CPU frontend under
// src/core/mastersystem/cpu/, kept separate from the Mega Drive sound Z80.
#include "core/mastersystem/cpu/z80_bus.h"
#include "common/types.h"
#include <functional>
#include <deque>
#include <string>

namespace RetroRecomp::mastersystem {

	class Z80 {
	public:
		friend class SmsMachine;
		void init(Z80Bus* bus);
		void reset();

		int run(int cyclesBudget);
		// Executes exactly one instruction and advances the cycle counter.
		// Used by the reference exerciser harness and CPU tests.
		int stepOne();
		void requestInterrupt(bool state);
		void nmi();
		bool halted() const {
			return halted_;
		}
		bool interruptPending() const {
			return irq_;
		}

		u16 pc() const {
			return pc_;
		}
		u16 sp() const {
			return sp_;
		}
		u8 a() const {
			return a_;
		}
		u8 f() const {
			return f_;
		}
		u64 cycles() const {
			return cycles_;
		}
		u64 instructions() const {
			return instructions_;
		}

		void setPC(u16 pc) {
			pc_ = pc;
		}
		void setSP(u16 sp) {
			sp_ = sp;
		}
		// Snapshot for tests/diagnostics.
		struct Regs {
			u16 af, bc, de, hl, ix, iy, sp, pc;
			u16 af2, bc2, de2, hl2;
			u8 i, r, iff1, iff2, im;
			bool halted;
		};
		Regs save() const;
		void load(const Regs &r);
		const char* lastError() const {
			return error_;
		}
		// Most recent executed PCs (oldest first), for hang diagnostics.
		const std::deque<u16> &recentPcs() const {
			return recentPc_;
		}

	private:
		u8 fetch8();
		u16 fetch16();
		void push16(u16 v);
		u16 pop16();
		void setFlag(u8 bit, bool on);
		bool flag(u8 bit) const;
		u8 read8(u16 addr);
		void write8(u16 addr, u8 v);

		void executeOne();
		int executeCB();
		int executeED();
		int executeDD(bool iy);

		u8 getR(int idx);
		void setR(int idx, u8 v);
		void alu(u8 op, u8 value);
		void add8(u8 value, bool carry);
		void sub8(u8 value, bool carry);
		void logic(u8 op, u8 value);
		void inc8(u8 &reg);
		void dec8(u8 &reg);
		void inc16(u16 &reg);
		void dec16(u16 &reg);
		u8 fetchDisp();
		void setFlagsSZP(u8 value);
		bool cond(int cc) const;
		void doRet();
		void doCall(u16 addr);
		void blockOp(u8 op);
		void resetPrefix() {
			prefix_ = 0;
			ixDisp_ = 0;
		}

		Z80Bus* bus_ = nullptr;
		u8 a_ = 0, f_ = 0, b_ = 0, c_ = 0, d_ = 0, e_ = 0, h_ = 0, l_ = 0;
		u8 a2_ = 0, f2_ = 0, b2_ = 0, c2_ = 0, d2_ = 0, e2_ = 0, h2_ = 0, l2_ = 0;
		u16 ix_ = 0, iy_ = 0, sp_ = 0xDFF0, pc_ = 0;
		u8 i_ = 0, r_ = 0;
		bool iff1_ = false, iff2_ = false;
		u8 im_ = 1;
		bool halted_ = false;
		bool irq_ = false;
		bool nmiPending_ = false;
		u64 cycles_ = 0;
		u64 instructions_ = 0;
		const char* error_ = nullptr;
		int opCycles_ = 4;
		u8 prefix_ = 0; // 0xDD or 0xFD while executing an indexed instruction
		u8 ixDisp_ = 0;
		bool blockRepeat_ = false;
		std::deque<u16> recentPc_;
		bool reportedInvalidPc_ = false;
	};

} // namespace RetroRecomp
