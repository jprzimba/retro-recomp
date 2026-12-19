#pragma once
// SPC700 CPU used by the SNES Audio Processing Unit.
//
// Separate from the 65C816 main CPU (and from the Mega Drive Z80): its own
// 8-bit opcode set, direct-page/stack addressing, PSW layout and cycle
// counting. One CPU cycle is one read/write/idle access unit; the SnesApu
// advances timers and the S-DSP every cycle (32 CPU cycles per 32 kHz DSP
// sample).
#include "common/types.h"

namespace RetroRecomp::snes {

class SnesApu;

class Spc700 {
public:
    void reset(SnesApu* host);

    // Executes one instruction. The host counts cycles through spcCycle() for
    // every read/write/idle so timers and the DSP stay in step.
    void step();

    bool halted() const { return halted_; }
    u16 pc() const { return pc_; }
    u16 instructionPc() const { return instrPc_; }
    u8 lastOpcode() const { return lastOpcode_; }
    u8 a() const { return a_; }
    u8 x() const { return x_; }
    u8 y() const { return y_; }
    u8 sp() const { return sp_; }
    u8 psw() const { return psw_; }

    // Used by the SnesApu's boot-ROM protocol emulation when handing control
    // to uploaded code (or returning to the boot protocol).
    void enterUserCode(u16 pc);
    void halt() { halted_ = true; }

private:
    enum class AluOp { Or,
                       And,
                       Eor,
                       Cmp,
                       Adc,
                       Sbc,
                       Ld };
    enum class UnaryOp { Asl,
                         Rol,
                         Lsr,
                         Ror,
                         Dec,
                         Inc };
    enum class WordOp { Addw,
                        Subw,
                        Cmpw,
                        Ldw };

    u8 fetch();
    u8 load(u8 address);
    void store(u8 address, u8 value);
    u8 pull();
    void push(u8 value);
    u8 read(u16 address);
    void write(u16 address, u8 value);
    void idle();
    void dummyRead() { read(pc_); }

    u8 alu8(AluOp op, u8 x, u8 y);
    u8 unary8(UnaryOp op, u8 x);
    u16 alu16(WordOp op, u16 x, u16 y);
    void setNZ8(u8 v);
    void setNZ16(u16 v);

    // Instruction families (cycle counts come from the reads/writes/idle
    // calls inside each routine, matching the documented SPC700 timing).
    void opAbsoluteBitModify(u8 mode);
    void opAbsoluteBitSet(u8 bit, bool value);
    void opAbsoluteRead(AluOp op, u8& target);
    void opAbsoluteModify(UnaryOp op);
    void opAbsoluteWrite(u8 value);
    void opAbsoluteIndexedRead(AluOp op, u8 index);
    void opAbsoluteIndexedWrite(u8 index);
    void opBranch(bool take);
    void opBranchBit(u8 bit, bool match);
    void opBranchNotDirect();
    void opBranchNotDirectDecrement();
    void opBranchNotDirectIndexed(u8 index);
    void opBranchNotYDecrement();
    void opBreak();
    void opCallAbsolute();
    void opCallPage();
    void opCallTable(u8 vector);
    void opComplementCarry();
    void opDecimalAdjustAdd();
    void opDecimalAdjustSub();
    void opDirectRead(AluOp op, u8& target);
    void opDirectModify(UnaryOp op);
    void opDirectWrite(u8 value);
    void opDirectDirectCompare(AluOp op);
    void opDirectDirectModify(AluOp op);
    void opDirectDirectWrite();
    void opDirectImmediateCompare(AluOp op);
    void opDirectImmediateModify(AluOp op);
    void opDirectImmediateWrite();
    void opDirectCompareWord(WordOp op);
    void opDirectReadWord(WordOp op);
    void opDirectModifyWord(int adjust);
    void opDirectWriteWord();
    void opDirectIndexedRead(AluOp op, u8& target, u8 index);
    void opDirectIndexedModify(UnaryOp op, u8 index);
    void opDirectIndexedWrite(u8 value, u8 index);
    void opDivide();
    void opExchangeNibble();
    void opFlagSet(u32 flagBit, bool value);
    void opImmediateRead(AluOp op, u8& target);
    void opImpliedModify(UnaryOp op, u8& target);
    void opIndexedIndirectRead(AluOp op, u8 index);
    void opIndexedIndirectWrite(u8 value, u8 index);
    void opIndirectIndexedRead(AluOp op, u8 index);
    void opIndirectIndexedWrite(u8 value, u8 index);
    void opIndirectXRead(AluOp op);
    void opIndirectXWrite(u8 value);
    void opIndirectXIncrementRead(u8& target);
    void opIndirectXIncrementWrite(u8 value);
    void opIndirectXCompareIndirectY(AluOp op);
    void opIndirectXWriteIndirectY(AluOp op);
    void opJumpAbsolute();
    void opJumpIndirectX();
    void opMultiply();
    void opNoOperation();
    void opOverflowClear();
    void opPull(u8& target);
    void opPullP();
    void opPush(u8 value);
    void opReturnInterrupt();
    void opReturnSubroutine();
    void opStop();
    void opTestSetBitsAbsolute(bool set);
    void opTransfer(u8& from, u8& to);
    void opWait();

    SnesApu* host_ = nullptr;
    u16 pc_ = 0xFFC0;
    u16 instrPc_ = 0xFFC0;
    u8 a_ = 0, x_ = 0, y_ = 0, sp_ = 0xEF;
    // PSW: C Z I H B P V N in bits 0..7.
    u8 psw_ = 0x02;
    u8 lastOpcode_ = 0;
    bool halted_ = false;
};

} // namespace RetroRecomp::snes
