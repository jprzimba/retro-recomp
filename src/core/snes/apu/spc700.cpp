#include "core/snes/apu/spc700.h"
#include "core/snes/apu.h"

namespace RetroRecomp::snes {

	namespace {
		constexpr u8 kC = 0x01;
		constexpr u8 kZ = 0x02;
		constexpr u8 kI = 0x04;
		constexpr u8 kH = 0x08;
		constexpr u8 kB = 0x10;
		constexpr u8 kP = 0x20;
		constexpr u8 kV = 0x40;
		constexpr u8 kN = 0x80;
	} // namespace

	void Spc700::reset(SnesApu* host) {
		host_ = host;
		pc_ = 0xFFC0;
		instrPc_ = 0xFFC0;
		a_ = x_ = y_ = 0;
		sp_ = 0xEF;
		psw_ = 0x02;
		lastOpcode_ = 0;
		halted_ = false;
	}

	void Spc700::enterUserCode(u16 pc) {
		pc_ = pc;
		a_ = x_ = y_ = 0;
		sp_ = 0xEF;
		psw_ = 0x02;
		halted_ = false;
	}

	u8 Spc700::fetch() {
		return read(pc_++);
	}
	u8 Spc700::load(u8 address) {
		return read(static_cast<u16>(((psw_ & kP) ? 0x0100 : 0x0000) | address));
	}
	void Spc700::store(u8 address, u8 value) {
		write(static_cast<u16>(((psw_ & kP) ? 0x0100 : 0x0000) | address), value);
	}
	u8 Spc700::pull() {
		return read(static_cast<u16>(0x0100 | ++sp_));
	}
	void Spc700::push(u8 value) {
		write(static_cast<u16>(0x0100 | sp_--), value);
	}
	u8 Spc700::read(u16 address) {
		host_->spcCycle();
		return host_->spcRead(address);
	}
	void Spc700::write(u16 address, u8 value) {
		host_->spcCycle();
		host_->spcWrite(address, value);
	}
	void Spc700::idle() {
		host_->spcCycle();
	}

	void Spc700::setNZ8(u8 v) {
		psw_ = static_cast<u8>((psw_ & ~(kZ | kN)) | (v == 0 ? kZ : 0) | (v & 0x80 ? kN : 0));
	}
	void Spc700::setNZ16(u16 v) {
		psw_ = static_cast<u8>((psw_ & ~(kZ | kN)) | (v == 0 ? kZ : 0) | (v & 0x8000 ? kN : 0));
	}

	u8 Spc700::alu8(AluOp op, u8 x, u8 y) {
		switch (op) {
			case AluOp::Or: {
				const u8 r = static_cast<u8>(x | y);
				setNZ8(r);
				return r;
			}
			case AluOp::And: {
				const u8 r = static_cast<u8>(x & y);
				setNZ8(r);
				return r;
			}
			case AluOp::Eor: {
				const u8 r = static_cast<u8>(x ^ y);
				setNZ8(r);
				return r;
			}
			case AluOp::Cmp: {
				const int z = static_cast<int>(x) - static_cast<int>(y);
				psw_ = static_cast<u8>((psw_ & ~(kC | kZ | kN)) | (z >= 0 ? kC : 0) | ((z & 0xFF) == 0 ? kZ : 0) | (z & 0x80 ? kN : 0));
				return x;
			}
			case AluOp::Adc: {
				const int z = static_cast<int>(x) + static_cast<int>(y) + (psw_ & kC ? 1 : 0);
				const u8 r = static_cast<u8>(z);
				const u8 carry = z > 0xFF ? kC : 0;
				const u8 half = ((x ^ y ^ r) & 0x10) ? kH : 0;
				const u8 overflow = (~(x ^ y) & (x ^ r) & 0x80) ? kV : 0;
				psw_ = static_cast<u8>((psw_ & ~(kC | kZ | kH | kV | kN)) | carry | (r == 0 ? kZ : 0) | half | overflow | (r & 0x80));
				return r;
			}
			case AluOp::Sbc:
				return alu8(AluOp::Adc, x, static_cast<u8>(~y));
			case AluOp::Ld:
				setNZ8(y);
				return y;
		}
		return x;
	}

	u8 Spc700::unary8(UnaryOp op, u8 x) {
		u8 r = x;
		switch (op) {
			case UnaryOp::Asl:
				psw_ = static_cast<u8>((psw_ & ~kC) | ((x & 0x80) ? kC : 0));
				r = static_cast<u8>(x << 1);
				setNZ8(r);
				break;
			case UnaryOp::Rol: {
				const bool c = (psw_ & kC) != 0;
				psw_ = static_cast<u8>((psw_ & ~kC) | ((x & 0x80) ? kC : 0));
				r = static_cast<u8>((x << 1) | (c ? 1 : 0));
				setNZ8(r);
				break;
			}
			case UnaryOp::Lsr:
				psw_ = static_cast<u8>((psw_ & ~kC) | ((x & 0x01) ? kC : 0));
				r = static_cast<u8>(x >> 1);
				setNZ8(r);
				break;
			case UnaryOp::Ror: {
				const bool c = (psw_ & kC) != 0;
				psw_ = static_cast<u8>((psw_ & ~kC) | ((x & 0x01) ? kC : 0));
				r = static_cast<u8>((x >> 1) | (c ? 0x80 : 0));
				setNZ8(r);
				break;
			}
			case UnaryOp::Dec:
				r = static_cast<u8>(x - 1);
				setNZ8(r);
				break;
			case UnaryOp::Inc:
				r = static_cast<u8>(x + 1);
				setNZ8(r);
				break;
		}
		return r;
	}

	u16 Spc700::alu16(WordOp op, u16 x, u16 y) {
		switch (op) {
			case WordOp::Addw: {
				psw_ &= ~kC;
				u8 lo = alu8(AluOp::Adc, static_cast<u8>(x), static_cast<u8>(y));
				u8 hi = alu8(AluOp::Adc, static_cast<u8>(x >> 8), static_cast<u8>(y >> 8));
				const u16 r = static_cast<u16>(lo | (static_cast<u16>(hi) << 8));
				psw_ = static_cast<u8>((psw_ & ~(kZ | kN)) | (r == 0 ? kZ : 0) | (r & 0x8000 ? kN : 0));
				return r;
			}
			case WordOp::Subw: {
				psw_ |= kC;
				u8 lo = alu8(AluOp::Sbc, static_cast<u8>(x), static_cast<u8>(y));
				u8 hi = alu8(AluOp::Sbc, static_cast<u8>(x >> 8), static_cast<u8>(y >> 8));
				const u16 r = static_cast<u16>(lo | (static_cast<u16>(hi) << 8));
				psw_ = static_cast<u8>((psw_ & ~(kZ | kN)) | (r == 0 ? kZ : 0) | (r & 0x8000 ? kN : 0));
				return r;
			}
			case WordOp::Cmpw: {
				const int z = static_cast<int>(x) - static_cast<int>(y);
				psw_ = static_cast<u8>((psw_ & ~(kC | kZ | kN)) | (z >= 0 ? kC : 0) | ((z & 0xFFFF) == 0 ? kZ : 0) | (z & 0x8000 ? kN : 0));
				return x;
			}
			case WordOp::Ldw:
				setNZ16(y);
				return y;
		}
		return x;
	}

	void Spc700::opAbsoluteBitModify(u8 mode) {
		u16 address = fetch();
		address = static_cast<u16>(address | (static_cast<u16>(fetch()) << 8));
		const u8 bit = static_cast<u8>(address >> 13);
		address &= 0x1FFF;
		u8 data = read(address);
		const bool value = (data & (1u << bit)) != 0;
		switch (mode) {
			case 0: // or addr:bit
				idle();
				if (value) {
					psw_ |= kC;
				}
				break;
			case 1: // or !addr:bit
				idle();
				if (!value) {
					psw_ |= kC;
				}
				break;
			case 2: // and addr:bit
				if (!value) {
					psw_ &= static_cast<u8>(~kC);
				}
				break;
			case 3: // and !addr:bit
				if (value) {
					psw_ &= static_cast<u8>(~kC);
				}
				break;
			case 4: // eor addr:bit
				idle();
				if (value) {
					psw_ ^= kC;
				}
				break;
			case 5: // ld addr:bit
				psw_ = static_cast<u8>((psw_ & ~kC) | (value ? kC : 0));
				break;
			case 6: // st addr:bit
				idle();
				if (psw_ & kC) {
					data |= static_cast<u8>(1u << bit);
				} else {
					data &= static_cast<u8>(~(1u << bit));
				}
				write(address, data);
				break;
			case 7: // not addr:bit
				data ^= static_cast<u8>(1u << bit);
				write(address, data);
				break;
			default:
				break;
		}
	}

	void Spc700::opAbsoluteBitSet(u8 bit, bool value) {
		const u8 address = fetch();
		u8 data = load(address);
		if (value) {
			data |= static_cast<u8>(1u << bit);
		} else {
			data &= static_cast<u8>(~(1u << bit));
		}
		store(address, data);
	}

	void Spc700::opAbsoluteRead(AluOp op, u8 &target) {
		u16 address = fetch();
		address = static_cast<u16>(address | (static_cast<u16>(fetch()) << 8));
		const u8 data = read(address);
		target = alu8(op, target, data);
	}

	void Spc700::opAbsoluteModify(UnaryOp op) {
		u16 address = fetch();
		address = static_cast<u16>(address | (static_cast<u16>(fetch()) << 8));
		const u8 data = read(address);
		write(address, unary8(op, data));
	}

	void Spc700::opAbsoluteWrite(u8 value) {
		u16 address = fetch();
		address = static_cast<u16>(address | (static_cast<u16>(fetch()) << 8));
		read(address);
		write(address, value);
	}

	void Spc700::opAbsoluteIndexedRead(AluOp op, u8 index) {
		u16 address = fetch();
		address = static_cast<u16>(address | (static_cast<u16>(fetch()) << 8));
		idle();
		const u8 data = read(static_cast<u16>(address + index));
		a_ = alu8(op, a_, data);
	}

	void Spc700::opAbsoluteIndexedWrite(u8 index) {
		u16 address = fetch();
		address = static_cast<u16>(address | (static_cast<u16>(fetch()) << 8));
		idle();
		read(static_cast<u16>(address + index));
		write(static_cast<u16>(address + index), a_);
	}

	void Spc700::opBranch(bool take) {
		const u8 data = fetch();
		if (!take) {
			return;
		}
		idle();
		idle();
		pc_ = static_cast<u16>(pc_ + static_cast<s8>(data));
	}

	void Spc700::opBranchBit(u8 bit, bool match) {
		const u8 address = fetch();
		const u8 data = load(address);
		idle();
		const u8 displacement = fetch();
		if (((data >> bit) & 1) != (match ? 1 : 0)) {
			return;
		}
		idle();
		idle();
		pc_ = static_cast<u16>(pc_ + static_cast<s8>(displacement));
	}

	void Spc700::opBranchNotDirect() {
		const u8 address = fetch();
		const u8 data = load(address);
		idle();
		const u8 displacement = fetch();
		if (a_ == data) {
			return;
		}
		idle();
		idle();
		pc_ = static_cast<u16>(pc_ + static_cast<s8>(displacement));
	}

	void Spc700::opBranchNotDirectDecrement() {
		const u8 address = fetch();
		u8 data = load(address);
		data = static_cast<u8>(data - 1);
		store(address, data);
		const u8 displacement = fetch();
		if (data == 0) {
			return;
		}
		idle();
		idle();
		pc_ = static_cast<u16>(pc_ + static_cast<s8>(displacement));
	}

	void Spc700::opBranchNotDirectIndexed(u8 index) {
		const u8 address = fetch();
		idle();
		const u8 data = load(static_cast<u8>(address + index));
		idle();
		const u8 displacement = fetch();
		if (a_ == data) {
			return;
		}
		idle();
		idle();
		pc_ = static_cast<u16>(pc_ + static_cast<s8>(displacement));
	}

	void Spc700::opBranchNotYDecrement() {
		read(pc_);
		idle();
		const u8 displacement = fetch();
		y_ = static_cast<u8>(y_ - 1);
		if (y_ == 0) {
			return;
		}
		idle();
		idle();
		pc_ = static_cast<u16>(pc_ + static_cast<s8>(displacement));
	}

	void Spc700::opBreak() {
		read(pc_);
		push(static_cast<u8>(pc_ >> 8));
		push(static_cast<u8>(pc_));
		push(psw_);
		idle();
		u16 address = read(0xFFDE);
		address = static_cast<u16>(address | (static_cast<u16>(read(0xFFDF)) << 8));
		pc_ = address;
		psw_ = static_cast<u8>((psw_ & ~kI) | kB);
	}

	void Spc700::opCallAbsolute() {
		u16 address = fetch();
		address = static_cast<u16>(address | (static_cast<u16>(fetch()) << 8));
		idle();
		push(static_cast<u8>(pc_ >> 8));
		push(static_cast<u8>(pc_));
		idle();
		idle();
		pc_ = address;
	}

	void Spc700::opCallPage() {
		const u8 address = fetch();
		idle();
		push(static_cast<u8>(pc_ >> 8));
		push(static_cast<u8>(pc_));
		idle();
		pc_ = static_cast<u16>(0xFF00 | address);
	}

	void Spc700::opCallTable(u8 vector) {
		read(pc_);
		idle();
		push(static_cast<u8>(pc_ >> 8));
		push(static_cast<u8>(pc_));
		idle();
		const u16 address = static_cast<u16>(0xFFDE - (static_cast<u16>(vector) << 1));
		u16 target = read(address);
		target = static_cast<u16>(target | (static_cast<u16>(read(static_cast<u16>(address + 1))) << 8));
		pc_ = target;
	}

	void Spc700::opComplementCarry() {
		read(pc_);
		idle();
		psw_ ^= kC;
	}

	void Spc700::opDecimalAdjustAdd() {
		read(pc_);
		idle();
		if ((psw_ & kC) || a_ > 0x99) {
			a_ = static_cast<u8>(a_ + 0x60);
			psw_ |= kC;
		}
		if ((psw_ & kH) || (a_ & 15) > 0x09) {
			a_ = static_cast<u8>(a_ + 0x06);
		}
		setNZ8(a_);
	}

	void Spc700::opDecimalAdjustSub() {
		read(pc_);
		idle();
		if (!(psw_ & kC) || a_ > 0x99) {
			a_ = static_cast<u8>(a_ - 0x60);
			psw_ &= static_cast<u8>(~kC);
		}
		if (!(psw_ & kH) || (a_ & 15) > 0x09) {
			a_ = static_cast<u8>(a_ - 0x06);
		}
		setNZ8(a_);
	}

	void Spc700::opDirectRead(AluOp op, u8 &target) {
		const u8 address = fetch();
		const u8 data = load(address);
		target = alu8(op, target, data);
	}

	void Spc700::opDirectModify(UnaryOp op) {
		const u8 address = fetch();
		const u8 data = load(address);
		store(address, unary8(op, data));
	}

	void Spc700::opDirectWrite(u8 value) {
		const u8 address = fetch();
		load(address);
		store(address, value);
	}

	void Spc700::opDirectDirectCompare(AluOp op) {
		const u8 source = fetch();
		const u8 rhs = load(source);
		const u8 target = fetch();
		const u8 lhs = load(target);
		alu8(op, lhs, rhs);
		idle();
	}

	void Spc700::opDirectDirectModify(AluOp op) {
		const u8 source = fetch();
		const u8 rhs = load(source);
		const u8 target = fetch();
		const u8 lhs = load(target);
		store(target, alu8(op, lhs, rhs));
	}

	void Spc700::opDirectDirectWrite() {
		const u8 source = fetch();
		const u8 data = load(source);
		const u8 target = fetch();
		store(target, data);
	}

	void Spc700::opDirectImmediateCompare(AluOp op) {
		const u8 immediate = fetch();
		const u8 address = fetch();
		const u8 data = load(address);
		alu8(op, data, immediate);
		idle();
	}

	void Spc700::opDirectImmediateModify(AluOp op) {
		const u8 immediate = fetch();
		const u8 address = fetch();
		const u8 data = load(address);
		store(address, alu8(op, data, immediate));
	}

	void Spc700::opDirectImmediateWrite() {
		const u8 immediate = fetch();
		const u8 address = fetch();
		load(address);
		store(address, immediate);
	}

	void Spc700::opDirectCompareWord(WordOp op) {
		const u8 address = fetch();
		u16 data = load(address);
		data = static_cast<u16>(data | (static_cast<u16>(load(static_cast<u8>(address + 1))) << 8));
		const u16 ya = static_cast<u16>(a_ | (static_cast<u16>(y_) << 8));
		alu16(op, ya, data);
	}

	void Spc700::opDirectReadWord(WordOp op) {
		const u8 address = fetch();
		u16 data = load(address);
		idle();
		data = static_cast<u16>(data | (static_cast<u16>(load(static_cast<u8>(address + 1))) << 8));
		const u16 ya = static_cast<u16>(a_ | (static_cast<u16>(y_) << 8));
		const u16 result = alu16(op, ya, data);
		a_ = static_cast<u8>(result);
		y_ = static_cast<u8>(result >> 8);
	}

	void Spc700::opDirectModifyWord(int adjust) {
		const u8 address = fetch();
		u16 data = static_cast<u16>(load(address) + adjust);
		store(address, static_cast<u8>(data));
		data = static_cast<u16>(data + (static_cast<u16>(load(static_cast<u8>(address + 1))) << 8));
		store(static_cast<u8>(address + 1), static_cast<u8>(data >> 8));
		psw_ = static_cast<u8>((psw_ & ~(kZ | kN)) | (data == 0 ? kZ : 0) | (data & 0x8000 ? kN : 0));
	}

	void Spc700::opDirectWriteWord() {
		const u8 address = fetch();
		load(address);
		store(address, a_);
		store(static_cast<u8>(address + 1), y_);
	}

	void Spc700::opDirectIndexedRead(AluOp op, u8 &target, u8 index) {
		const u8 address = fetch();
		idle();
		const u8 data = load(static_cast<u8>(address + index));
		target = alu8(op, target, data);
	}

	void Spc700::opDirectIndexedModify(UnaryOp op, u8 index) {
		const u8 address = fetch();
		idle();
		const u8 data = load(static_cast<u8>(address + index));
		store(static_cast<u8>(address + index), unary8(op, data));
	}

	void Spc700::opDirectIndexedWrite(u8 value, u8 index) {
		const u8 address = fetch();
		idle();
		load(static_cast<u8>(address + index));
		store(static_cast<u8>(address + index), value);
	}

	void Spc700::opDivide() {
		read(pc_);
		for (int i = 0; i < 10; ++i) {
			idle();
		}
		const u16 ya = static_cast<u16>(a_ | (static_cast<u16>(y_) << 8));
		const u8 x = x_;
		psw_ = static_cast<u8>((psw_ & ~(kH | kV)) | ((y_ & 15) >= (x & 15) ? kH : 0) | (y_ >= x ? kV : 0));
		if (x == 0) {
			a_ = 0xFF;
			y_ = 0;
		} else if (y_ < static_cast<u16>(x << 1)) {
			a_ = static_cast<u8>(ya / x);
			y_ = static_cast<u8>(ya % x);
		} else {
			const u16 adjusted = static_cast<u16>(ya - (static_cast<u16>(x) << 9));
			a_ = static_cast<u8>(255 - adjusted / (256 - x));
			y_ = static_cast<u8>(x + adjusted % (256 - x));
		}
		setNZ8(a_);
	}

	void Spc700::opExchangeNibble() {
		read(pc_);
		for (int i = 0; i < 3; ++i) {
			idle();
		}
		a_ = static_cast<u8>((a_ >> 4) | (a_ << 4));
		setNZ8(a_);
	}

	void Spc700::opFlagSet(u32 flagBit, bool value) {
		read(pc_);
		if (flagBit == kI) {
			idle();
		}
		if (value) {
			psw_ |= static_cast<u8>(flagBit);
		} else {
			psw_ &= static_cast<u8>(~flagBit);
		}
	}

	void Spc700::opImmediateRead(AluOp op, u8 &target) {
		const u8 data = fetch();
		target = alu8(op, target, data);
	}

	void Spc700::opImpliedModify(UnaryOp op, u8 &target) {
		read(pc_);
		target = unary8(op, target);
	}

	void Spc700::opIndexedIndirectRead(AluOp op, u8 index) {
		const u8 indirect = fetch();
		idle();
		u16 address = load(static_cast<u8>(indirect + index));
		address = static_cast<u16>(address | (static_cast<u16>(load(static_cast<u8>(indirect + index + 1))) << 8));
		const u8 data = read(address);
		a_ = alu8(op, a_, data);
	}

	void Spc700::opIndexedIndirectWrite(u8 value, u8 index) {
		const u8 indirect = fetch();
		idle();
		u16 address = load(static_cast<u8>(indirect + index));
		address = static_cast<u16>(address | (static_cast<u16>(load(static_cast<u8>(indirect + index + 1))) << 8));
		read(address);
		write(address, value);
	}

	void Spc700::opIndirectIndexedRead(AluOp op, u8 index) {
		const u8 indirect = fetch();
		idle();
		u16 address = load(indirect);
		address = static_cast<u16>(address | (static_cast<u16>(load(static_cast<u8>(indirect + 1))) << 8));
		const u8 data = read(static_cast<u16>(address + index));
		a_ = alu8(op, a_, data);
	}

	void Spc700::opIndirectIndexedWrite(u8 value, u8 index) {
		const u8 indirect = fetch();
		u16 address = load(indirect);
		address = static_cast<u16>(address | (static_cast<u16>(load(static_cast<u8>(indirect + 1))) << 8));
		idle();
		read(static_cast<u16>(address + index));
		write(static_cast<u16>(address + index), value);
	}

	void Spc700::opIndirectXRead(AluOp op) {
		read(pc_);
		const u8 data = load(x_);
		a_ = alu8(op, a_, data);
	}

	void Spc700::opIndirectXWrite(u8 value) {
		read(pc_);
		load(x_);
		store(x_, value);
	}

	void Spc700::opIndirectXIncrementRead(u8 &target) {
		read(pc_);
		target = load(x_++);
		idle();
		setNZ8(target);
	}

	void Spc700::opIndirectXIncrementWrite(u8 value) {
		read(pc_);
		idle();
		store(x_++, value);
	}

	void Spc700::opIndirectXCompareIndirectY(AluOp op) {
		read(pc_);
		const u8 rhs = load(y_);
		const u8 lhs = load(x_);
		alu8(op, lhs, rhs);
		idle();
	}

	void Spc700::opIndirectXWriteIndirectY(AluOp op) {
		read(pc_);
		const u8 rhs = load(y_);
		const u8 lhs = load(x_);
		store(x_, alu8(op, lhs, rhs));
	}

	void Spc700::opJumpAbsolute() {
		u16 address = fetch();
		address = static_cast<u16>(address | (static_cast<u16>(fetch()) << 8));
		pc_ = address;
	}

	void Spc700::opJumpIndirectX() {
		u16 address = fetch();
		address = static_cast<u16>(address | (static_cast<u16>(fetch()) << 8));
		idle();
		const u16 effective = static_cast<u16>(address + x_);
		u16 target = read(effective);
		target = static_cast<u16>(target | (static_cast<u16>(read(static_cast<u16>(effective + 1))) << 8));
		pc_ = target;
	}

	void Spc700::opMultiply() {
		read(pc_);
		for (int i = 0; i < 7; ++i) {
			idle();
		}
		const u16 ya = static_cast<u16>(y_ * a_);
		a_ = static_cast<u8>(ya);
		y_ = static_cast<u8>(ya >> 8);
		setNZ8(y_);
	}

	void Spc700::opNoOperation() {
		read(pc_);
	}

	void Spc700::opOverflowClear() {
		read(pc_);
		psw_ &= static_cast<u8>(~(kH | kV));
	}

	void Spc700::opPull(u8 &target) {
		read(pc_);
		idle();
		target = pull();
	}

	void Spc700::opPullP() {
		read(pc_);
		idle();
		psw_ = pull();
	}

	void Spc700::opPush(u8 value) {
		read(pc_);
		push(value);
		idle();
	}

	void Spc700::opReturnInterrupt() {
		read(pc_);
		idle();
		psw_ = pull();
		u16 address = pull();
		address = static_cast<u16>(address | (static_cast<u16>(pull()) << 8));
		pc_ = address;
	}

	void Spc700::opReturnSubroutine() {
		read(pc_);
		idle();
		u16 address = pull();
		address = static_cast<u16>(address | (static_cast<u16>(pull()) << 8));
		pc_ = address;
	}

	void Spc700::opStop() {
		halted_ = true;
	}

	void Spc700::opTestSetBitsAbsolute(bool set) {
		u16 address = fetch();
		address = static_cast<u16>(address | (static_cast<u16>(fetch()) << 8));
		const u8 data = read(address);
		const u8 diff = static_cast<u8>(a_ - data);
		psw_ = static_cast<u8>((psw_ & ~(kZ | kN)) | (diff == 0 ? kZ : 0) | (diff & 0x80));
		read(address);
		write(address, set ? static_cast<u8>(data | a_) : static_cast<u8>(data & ~a_));
	}

	void Spc700::opTransfer(u8 &from, u8 &to) {
		read(pc_);
		to = from;
		if (&to != &sp_) {
			setNZ8(to);
		}
	}

	void Spc700::opWait() {
		halted_ = true;
	}

	void Spc700::step() {
		if (halted_ || !host_) {
			return;
		}
		instrPc_ = pc_;
		const u8 op = fetch();
		lastOpcode_ = op;
		switch (op) {
			case 0x00:
				opNoOperation();
				break;
			case 0x01:
				opCallTable(0);
				break;
			case 0x02:
				opAbsoluteBitSet(0, true);
				break;
			case 0x03:
				opBranchBit(0, true);
				break;
			case 0x04:
				opDirectRead(AluOp::Or, a_);
				break;
			case 0x05:
				opAbsoluteRead(AluOp::Or, a_);
				break;
			case 0x06:
				opIndirectXRead(AluOp::Or);
				break;
			case 0x07:
				opIndexedIndirectRead(AluOp::Or, x_);
				break;
			case 0x08:
				opImmediateRead(AluOp::Or, a_);
				break;
			case 0x09:
				opDirectDirectModify(AluOp::Or);
				break;
			case 0x0A:
				opAbsoluteBitModify(0);
				break;
			case 0x0B:
				opDirectModify(UnaryOp::Asl);
				break;
			case 0x0C:
				opAbsoluteModify(UnaryOp::Asl);
				break;
			case 0x0D:
				opPush(psw_);
				break;
			case 0x0E:
				opTestSetBitsAbsolute(true);
				break;
			case 0x0F:
				opBreak();
				break;
			case 0x10:
				opBranch((psw_ & kN) == 0);
				break;
			case 0x11:
				opCallTable(1);
				break;
			case 0x12:
				opAbsoluteBitSet(0, false);
				break;
			case 0x13:
				opBranchBit(0, false);
				break;
			case 0x14:
				opDirectIndexedRead(AluOp::Or, a_, x_);
				break;
			case 0x15:
				opAbsoluteIndexedRead(AluOp::Or, x_);
				break;
			case 0x16:
				opAbsoluteIndexedRead(AluOp::Or, y_);
				break;
			case 0x17:
				opIndirectIndexedRead(AluOp::Or, y_);
				break;
			case 0x18:
				opDirectImmediateModify(AluOp::Or);
				break;
			case 0x19:
				opIndirectXWriteIndirectY(AluOp::Or);
				break;
			case 0x1A:
				opDirectModifyWord(-1);
				break;
			case 0x1B:
				opDirectIndexedModify(UnaryOp::Asl, x_);
				break;
			case 0x1C:
				opImpliedModify(UnaryOp::Asl, a_);
				break;
			case 0x1D:
				opImpliedModify(UnaryOp::Dec, x_);
				break;
			case 0x1E:
				opAbsoluteRead(AluOp::Cmp, x_);
				break;
			case 0x1F:
				opJumpIndirectX();
				break;

			case 0x20:
				opFlagSet(kP, false);
				break;
			case 0x21:
				opCallTable(2);
				break;
			case 0x22:
				opAbsoluteBitSet(1, true);
				break;
			case 0x23:
				opBranchBit(1, true);
				break;
			case 0x24:
				opDirectRead(AluOp::And, a_);
				break;
			case 0x25:
				opAbsoluteRead(AluOp::And, a_);
				break;
			case 0x26:
				opIndirectXRead(AluOp::And);
				break;
			case 0x27:
				opIndexedIndirectRead(AluOp::And, x_);
				break;
			case 0x28:
				opImmediateRead(AluOp::And, a_);
				break;
			case 0x29:
				opDirectDirectModify(AluOp::And);
				break;
			case 0x2A:
				opAbsoluteBitModify(1);
				break;
			case 0x2B:
				opDirectModify(UnaryOp::Rol);
				break;
			case 0x2C:
				opAbsoluteModify(UnaryOp::Rol);
				break;
			case 0x2D:
				opPush(a_);
				break;
			case 0x2E:
				opBranchNotDirect();
				break;
			case 0x2F:
				opBranch(true);
				break;
			case 0x30:
				opBranch((psw_ & kN) != 0);
				break;
			case 0x31:
				opCallTable(3);
				break;
			case 0x32:
				opAbsoluteBitSet(1, false);
				break;
			case 0x33:
				opBranchBit(1, false);
				break;
			case 0x34:
				opDirectIndexedRead(AluOp::And, a_, x_);
				break;
			case 0x35:
				opAbsoluteIndexedRead(AluOp::And, x_);
				break;
			case 0x36:
				opAbsoluteIndexedRead(AluOp::And, y_);
				break;
			case 0x37:
				opIndirectIndexedRead(AluOp::And, y_);
				break;
			case 0x38:
				opDirectImmediateModify(AluOp::And);
				break;
			case 0x39:
				opIndirectXWriteIndirectY(AluOp::And);
				break;
			case 0x3A:
				opDirectModifyWord(+1);
				break;
			case 0x3B:
				opDirectIndexedModify(UnaryOp::Rol, x_);
				break;
			case 0x3C:
				opImpliedModify(UnaryOp::Rol, a_);
				break;
			case 0x3D:
				opImpliedModify(UnaryOp::Inc, x_);
				break;
			case 0x3E:
				opDirectRead(AluOp::Cmp, x_);
				break;
			case 0x3F:
				opCallAbsolute();
				break;

			case 0x40:
				opFlagSet(kP, true);
				break;
			case 0x41:
				opCallTable(4);
				break;
			case 0x42:
				opAbsoluteBitSet(2, true);
				break;
			case 0x43:
				opBranchBit(2, true);
				break;
			case 0x44:
				opDirectRead(AluOp::Eor, a_);
				break;
			case 0x45:
				opAbsoluteRead(AluOp::Eor, a_);
				break;
			case 0x46:
				opIndirectXRead(AluOp::Eor);
				break;
			case 0x47:
				opIndexedIndirectRead(AluOp::Eor, x_);
				break;
			case 0x48:
				opImmediateRead(AluOp::Eor, a_);
				break;
			case 0x49:
				opDirectDirectModify(AluOp::Eor);
				break;
			case 0x4A:
				opAbsoluteBitModify(2);
				break;
			case 0x4B:
				opDirectModify(UnaryOp::Lsr);
				break;
			case 0x4C:
				opAbsoluteModify(UnaryOp::Lsr);
				break;
			case 0x4D:
				opPush(x_);
				break;
			case 0x4E:
				opTestSetBitsAbsolute(false);
				break;
			case 0x4F:
				opCallPage();
				break;
			case 0x50:
				opBranch((psw_ & kV) == 0);
				break;
			case 0x51:
				opCallTable(5);
				break;
			case 0x52:
				opAbsoluteBitSet(2, false);
				break;
			case 0x53:
				opBranchBit(2, false);
				break;
			case 0x54:
				opDirectIndexedRead(AluOp::Eor, a_, x_);
				break;
			case 0x55:
				opAbsoluteIndexedRead(AluOp::Eor, x_);
				break;
			case 0x56:
				opAbsoluteIndexedRead(AluOp::Eor, y_);
				break;
			case 0x57:
				opIndirectIndexedRead(AluOp::Eor, y_);
				break;
			case 0x58:
				opDirectImmediateModify(AluOp::Eor);
				break;
			case 0x59:
				opIndirectXWriteIndirectY(AluOp::Eor);
				break;
			case 0x5A:
				opDirectCompareWord(WordOp::Cmpw);
				break;
			case 0x5B:
				opDirectIndexedModify(UnaryOp::Lsr, x_);
				break;
			case 0x5C:
				opImpliedModify(UnaryOp::Lsr, a_);
				break;
			case 0x5D:
				opTransfer(a_, x_);
				break;
			case 0x5E:
				opAbsoluteRead(AluOp::Cmp, y_);
				break;
			case 0x5F:
				opJumpAbsolute();
				break;

			case 0x60:
				opFlagSet(kC, false);
				break;
			case 0x61:
				opCallTable(6);
				break;
			case 0x62:
				opAbsoluteBitSet(3, true);
				break;
			case 0x63:
				opBranchBit(3, true);
				break;
			case 0x64:
				opDirectRead(AluOp::Cmp, a_);
				break;
			case 0x65:
				opAbsoluteRead(AluOp::Cmp, a_);
				break;
			case 0x66:
				opIndirectXRead(AluOp::Cmp);
				break;
			case 0x67:
				opIndexedIndirectRead(AluOp::Cmp, x_);
				break;
			case 0x68:
				opImmediateRead(AluOp::Cmp, a_);
				break;
			case 0x69:
				opDirectDirectCompare(AluOp::Cmp);
				break;
			case 0x6A:
				opAbsoluteBitModify(3);
				break;
			case 0x6B:
				opDirectModify(UnaryOp::Ror);
				break;
			case 0x6C:
				opAbsoluteModify(UnaryOp::Ror);
				break;
			case 0x6D:
				opPush(y_);
				break;
			case 0x6E:
				opBranchNotDirectDecrement();
				break;
			case 0x6F:
				opReturnSubroutine();
				break;
			case 0x70:
				opBranch((psw_ & kV) != 0);
				break;
			case 0x71:
				opCallTable(7);
				break;
			case 0x72:
				opAbsoluteBitSet(3, false);
				break;
			case 0x73:
				opBranchBit(3, false);
				break;
			case 0x74:
				opDirectIndexedRead(AluOp::Cmp, a_, x_);
				break;
			case 0x75:
				opAbsoluteIndexedRead(AluOp::Cmp, x_);
				break;
			case 0x76:
				opAbsoluteIndexedRead(AluOp::Cmp, y_);
				break;
			case 0x77:
				opIndirectIndexedRead(AluOp::Cmp, y_);
				break;
			case 0x78:
				opDirectImmediateCompare(AluOp::Cmp);
				break;
			case 0x79:
				opIndirectXCompareIndirectY(AluOp::Cmp);
				break;
			case 0x7A:
				opDirectReadWord(WordOp::Addw);
				break;
			case 0x7B:
				opDirectIndexedModify(UnaryOp::Ror, x_);
				break;
			case 0x7C:
				opImpliedModify(UnaryOp::Ror, a_);
				break;
			case 0x7D:
				opTransfer(x_, a_);
				break;
			case 0x7E:
				opDirectRead(AluOp::Cmp, y_);
				break;
			case 0x7F:
				opReturnInterrupt();
				break;

			case 0x80:
				opFlagSet(kC, true);
				break;
			case 0x81:
				opCallTable(8);
				break;
			case 0x82:
				opAbsoluteBitSet(4, true);
				break;
			case 0x83:
				opBranchBit(4, true);
				break;
			case 0x84:
				opDirectRead(AluOp::Adc, a_);
				break;
			case 0x85:
				opAbsoluteRead(AluOp::Adc, a_);
				break;
			case 0x86:
				opIndirectXRead(AluOp::Adc);
				break;
			case 0x87:
				opIndexedIndirectRead(AluOp::Adc, x_);
				break;
			case 0x88:
				opImmediateRead(AluOp::Adc, a_);
				break;
			case 0x89:
				opDirectDirectModify(AluOp::Adc);
				break;
			case 0x8A:
				opAbsoluteBitModify(4);
				break;
			case 0x8B:
				opDirectModify(UnaryOp::Dec);
				break;
			case 0x8C:
				opAbsoluteModify(UnaryOp::Dec);
				break;
			case 0x8D:
				opImmediateRead(AluOp::Ld, y_);
				break;
			case 0x8E:
				opPullP();
				break;
			case 0x8F:
				opDirectImmediateWrite();
				break;
			case 0x90:
				opBranch((psw_ & kC) == 0);
				break;
			case 0x91:
				opCallTable(9);
				break;
			case 0x92:
				opAbsoluteBitSet(4, false);
				break;
			case 0x93:
				opBranchBit(4, false);
				break;
			case 0x94:
				opDirectIndexedRead(AluOp::Adc, a_, x_);
				break;
			case 0x95:
				opAbsoluteIndexedRead(AluOp::Adc, x_);
				break;
			case 0x96:
				opAbsoluteIndexedRead(AluOp::Adc, y_);
				break;
			case 0x97:
				opIndirectIndexedRead(AluOp::Adc, y_);
				break;
			case 0x98:
				opDirectImmediateModify(AluOp::Adc);
				break;
			case 0x99:
				opIndirectXWriteIndirectY(AluOp::Adc);
				break;
			case 0x9A:
				opDirectReadWord(WordOp::Subw);
				break;
			case 0x9B:
				opDirectIndexedModify(UnaryOp::Dec, x_);
				break;
			case 0x9C:
				opImpliedModify(UnaryOp::Dec, a_);
				break;
			case 0x9D:
				opTransfer(sp_, x_);
				break;
			case 0x9E:
				opDivide();
				break;
			case 0x9F:
				opExchangeNibble();
				break;

			case 0xA0:
				opFlagSet(kI, true);
				break;
			case 0xA1:
				opCallTable(10);
				break;
			case 0xA2:
				opAbsoluteBitSet(5, true);
				break;
			case 0xA3:
				opBranchBit(5, true);
				break;
			case 0xA4:
				opDirectRead(AluOp::Sbc, a_);
				break;
			case 0xA5:
				opAbsoluteRead(AluOp::Sbc, a_);
				break;
			case 0xA6:
				opIndirectXRead(AluOp::Sbc);
				break;
			case 0xA7:
				opIndexedIndirectRead(AluOp::Sbc, x_);
				break;
			case 0xA8:
				opImmediateRead(AluOp::Sbc, a_);
				break;
			case 0xA9:
				opDirectDirectModify(AluOp::Sbc);
				break;
			case 0xAA:
				opAbsoluteBitModify(5);
				break;
			case 0xAB:
				opDirectModify(UnaryOp::Inc);
				break;
			case 0xAC:
				opAbsoluteModify(UnaryOp::Inc);
				break;
			case 0xAD:
				opImmediateRead(AluOp::Cmp, y_);
				break;
			case 0xAE:
				opPull(a_);
				break;
			case 0xAF:
				opIndirectXIncrementWrite(a_);
				break;
			case 0xB0:
				opBranch((psw_ & kC) != 0);
				break;
			case 0xB1:
				opCallTable(11);
				break;
			case 0xB2:
				opAbsoluteBitSet(5, false);
				break;
			case 0xB3:
				opBranchBit(5, false);
				break;
			case 0xB4:
				opDirectIndexedRead(AluOp::Sbc, a_, x_);
				break;
			case 0xB5:
				opAbsoluteIndexedRead(AluOp::Sbc, x_);
				break;
			case 0xB6:
				opAbsoluteIndexedRead(AluOp::Sbc, y_);
				break;
			case 0xB7:
				opIndirectIndexedRead(AluOp::Sbc, y_);
				break;
			case 0xB8:
				opDirectImmediateModify(AluOp::Sbc);
				break;
			case 0xB9:
				opIndirectXWriteIndirectY(AluOp::Sbc);
				break;
			case 0xBA:
				opDirectReadWord(WordOp::Ldw);
				break;
			case 0xBB:
				opDirectIndexedModify(UnaryOp::Inc, x_);
				break;
			case 0xBC:
				opImpliedModify(UnaryOp::Inc, a_);
				break;
			case 0xBD:
				opTransfer(x_, sp_);
				break;
			case 0xBE:
				opDecimalAdjustSub();
				break;
			case 0xBF:
				opIndirectXIncrementRead(a_);
				break;

			case 0xC0:
				opFlagSet(kI, false);
				break;
			case 0xC1:
				opCallTable(12);
				break;
			case 0xC2:
				opAbsoluteBitSet(6, true);
				break;
			case 0xC3:
				opBranchBit(6, true);
				break;
			case 0xC4:
				opDirectWrite(a_);
				break;
			case 0xC5:
				opAbsoluteWrite(a_);
				break;
			case 0xC6:
				opIndirectXWrite(a_);
				break;
			case 0xC7:
				opIndexedIndirectWrite(a_, x_);
				break;
			case 0xC8:
				opImmediateRead(AluOp::Cmp, x_);
				break;
			case 0xC9:
				opAbsoluteWrite(x_);
				break;
			case 0xCA:
				opAbsoluteBitModify(6);
				break;
			case 0xCB:
				opDirectWrite(y_);
				break;
			case 0xCC:
				opAbsoluteWrite(y_);
				break;
			case 0xCD:
				opImmediateRead(AluOp::Ld, x_);
				break;
			case 0xCE:
				opPull(x_);
				break;
			case 0xCF:
				opMultiply();
				break;
			case 0xD0:
				opBranch((psw_ & kZ) == 0);
				break;
			case 0xD1:
				opCallTable(13);
				break;
			case 0xD2:
				opAbsoluteBitSet(6, false);
				break;
			case 0xD3:
				opBranchBit(6, false);
				break;
			case 0xD4:
				opDirectIndexedWrite(a_, x_);
				break;
			case 0xD5:
				opAbsoluteIndexedWrite(x_);
				break;
			case 0xD6:
				opAbsoluteIndexedWrite(y_);
				break;
			case 0xD7:
				opIndirectIndexedWrite(a_, y_);
				break;
			case 0xD8:
				opDirectWrite(x_);
				break;
			case 0xD9:
				opDirectIndexedWrite(x_, y_);
				break;
			case 0xDA:
				opDirectWriteWord();
				break;
			case 0xDB:
				opDirectIndexedWrite(y_, x_);
				break;
			case 0xDC:
				opImpliedModify(UnaryOp::Dec, y_);
				break;
			case 0xDD:
				opTransfer(y_, a_);
				break;
			case 0xDE:
				opBranchNotDirectIndexed(x_);
				break;
			case 0xDF:
				opDecimalAdjustAdd();
				break;

			case 0xE0:
				opOverflowClear();
				break;
			case 0xE1:
				opCallTable(14);
				break;
			case 0xE2:
				opAbsoluteBitSet(7, true);
				break;
			case 0xE3:
				opBranchBit(7, true);
				break;
			case 0xE4:
				opDirectRead(AluOp::Ld, a_);
				break;
			case 0xE5:
				opAbsoluteRead(AluOp::Ld, a_);
				break;
			case 0xE6:
				opIndirectXRead(AluOp::Ld);
				break;
			case 0xE7:
				opIndexedIndirectRead(AluOp::Ld, x_);
				break;
			case 0xE8:
				opImmediateRead(AluOp::Ld, a_);
				break;
			case 0xE9:
				opAbsoluteRead(AluOp::Ld, x_);
				break;
			case 0xEA:
				opAbsoluteBitModify(7);
				break;
			case 0xEB:
				opDirectRead(AluOp::Ld, y_);
				break;
			case 0xEC:
				opAbsoluteRead(AluOp::Ld, y_);
				break;
			case 0xED:
				opComplementCarry();
				break;
			case 0xEE:
				opPull(y_);
				break;
			case 0xEF:
				opWait();
				break;
			case 0xF0:
				opBranch((psw_ & kZ) != 0);
				break;
			case 0xF1:
				opCallTable(15);
				break;
			case 0xF2:
				opAbsoluteBitSet(7, false);
				break;
			case 0xF3:
				opBranchBit(7, false);
				break;
			case 0xF4:
				opDirectIndexedRead(AluOp::Ld, a_, x_);
				break;
			case 0xF5:
				opAbsoluteIndexedRead(AluOp::Ld, x_);
				break;
			case 0xF6:
				opAbsoluteIndexedRead(AluOp::Ld, y_);
				break;
			case 0xF7:
				opIndirectIndexedRead(AluOp::Ld, y_);
				break;
			case 0xF8:
				opDirectRead(AluOp::Ld, x_);
				break;
			case 0xF9:
				opDirectIndexedRead(AluOp::Ld, x_, y_);
				break;
			case 0xFA:
				opDirectDirectWrite();
				break;
			case 0xFB:
				opDirectIndexedRead(AluOp::Ld, y_, x_);
				break;
			case 0xFC:
				opImpliedModify(UnaryOp::Inc, y_);
				break;
			case 0xFD:
				opTransfer(a_, y_);
				break;
			case 0xFE:
				opBranchNotYDecrement();
				break;
			case 0xFF:
				opStop();
				break;
		}
	}

} // namespace RetroRecomp::snes
