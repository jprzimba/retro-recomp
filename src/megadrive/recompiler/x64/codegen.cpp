#include "megadrive/recompiler/x64/codegen.h"
#include "common/x64/emitter.h"
#include "megadrive/recompiler/m68k/state.h"
#include "megadrive/recompiler/ir/ir_interp.h"
#include "common/log.h"
#include <bit>
#include <cstddef>
#include <cstring>

namespace RetroRecomp::x64 {
namespace {

using namespace RetroRecomp;

constexpr int offD(int n) { return static_cast<int>(offsetof(M68KState, d) + n * 4); }
constexpr int offA(int n) { return static_cast<int>(offsetof(M68KState, a) + n * 4); }
constexpr int offPC = static_cast<int>(offsetof(M68KState, pc));
constexpr int offSR = static_cast<int>(offsetof(M68KState, sr));
constexpr int offUSP = static_cast<int>(offsetof(M68KState, usp));
constexpr int offISP = static_cast<int>(offsetof(M68KState, isp));
constexpr int offN = static_cast<int>(offsetof(M68KState, flagN));
constexpr int offZ = static_cast<int>(offsetof(M68KState, flagZ));
constexpr int offV = static_cast<int>(offsetof(M68KState, flagV));
constexpr int offC = static_cast<int>(offsetof(M68KState, flagC));
constexpr int offX = static_cast<int>(offsetof(M68KState, flagX));
constexpr int offStopped = static_cast<int>(offsetof(M68KState, stopped));
constexpr int offExc = static_cast<int>(offsetof(M68KState, exc));
constexpr int offCycles = static_cast<int>(offsetof(M68KState, cycles));

Size sz(u8 s) { return s == 1 ? B : s == 2 ? W :
                                             D; }

class Codegen {
public:
    explicit Codegen(const ir::Block& block) : b_(block), e_() {}

    GeneratedBlock run() {
        GeneratedBlock out;
        e_.pushReg(R15);
        e_.pushReg(R12);
        e_.pushReg(R13);
        e_.subRsp(0x20);
        e_.movRegReg(R15, RCX, Q);
        emitAddCycles(b_.cycles);

        for (size_t i = 0; i < b_.code.size(); ++i) {
            const ir::Insn& in = b_.code[i];
            bool last = i + 1 == b_.code.size();
            lower(in, last);
        }
        if (!b_.code.empty()) {
            const ir::Insn& last = b_.code.back();
            bool writesPc = false;
            switch (last.op) {
            case ir::Op::Bcc:
            case ir::Op::Bra:
            case ir::Op::Jmp:
            case ir::Op::Jsr:
            case ir::Op::Rts:
            case ir::Op::Rte:
            case ir::Op::Rtr:
            case ir::Op::DBcc:
            case ir::Op::Trap:
            case ir::Op::TrapV:
            case ir::Op::Stop:
            case ir::Op::Illegal:
            case ir::Op::LineException:
                writesPc = true;
                break;
            default: break;
            }
            if (!writesPc && b_.fallsThrough) {
                e_.movMemImm(R15, offPC, b_.fallthrough, D);
            }
        } else if (b_.fallsThrough) {
            e_.movMemImm(R15, offPC, b_.fallthrough, D);
        }

        e_.bind(epilogue_);
        e_.addRsp(0x20);
        e_.popReg(R13);
        e_.popReg(R12);
        e_.popReg(R15);
        e_.ret();

        out.ok = true;
        out.code = std::move(e_.code);
        out.cycles = b_.cycles;
        return out;
    }

private:
    void emitHelper(void* fn) {
        e_.movRegImm64(R11, reinterpret_cast<u64>(fn));
        e_.callReg(R11);
    }

    void emitAddCycles(u32 cycles) {
        if (!cycles) return;
        e_.movRegMem(RAX, R15, offCycles, D);
        e_.aluRegImm(0, RAX, cycles, D);
        e_.movMemReg(R15, offCycles, RAX, D);
    }

    void emitStateArg() { e_.movRegReg(RCX, R15, Q); }

    void emitRead(u8 size) {
        emitStateArg();
        // RDX contains the address.
        using ReadFn = u32 (*)(M68KState*, u32);
        ReadFn fn = size == 1 ? static_cast<ReadFn>(&m68k_read8) :
            size == 2         ? static_cast<ReadFn>(&m68k_read16) :
                                static_cast<ReadFn>(&m68k_read32);
        emitHelper(reinterpret_cast<void*>(fn));
    }

    void emitWrite(u8 size) {
        emitStateArg();
        // RDX address, R8D value.
        using WriteFn = void (*)(M68KState*, u32, u32);
        WriteFn fn = size == 1 ? static_cast<WriteFn>(&m68k_write8) :
            size == 2          ? static_cast<WriteFn>(&m68k_write16) :
                                 static_cast<WriteFn>(&m68k_write32);
        emitHelper(reinterpret_cast<void*>(fn));
    }

    void emitAddressRaw(const ir::MemOperand& m, Reg dst) {
        if (m.baseReg == 0xFF) {
            e_.movRegImm32(dst, static_cast<u32>(m.disp));
        } else {
            e_.movRegMem(dst, R15, offA(m.baseReg), D);
            if (m.disp) e_.aluRegImm(0, dst, static_cast<u32>(m.disp), D);
        }
        if (m.indexReg != 0xFF) {
            if (m.indexIsLong)
                e_.movRegMem(R11, R15, m.indexIsAn ? offA(m.indexReg) : offD(m.indexReg), D);
            else
                e_.movsxRegMem(R11, R15, m.indexIsAn ? offA(m.indexReg) : offD(m.indexReg), W);
            if (m.scale > 1) e_.shlRegImm(R11, static_cast<u8>(std::countr_zero(static_cast<unsigned>(m.scale))), D);
            e_.aluRegReg(0, dst, R11, D);
        }
    }

    void updateAn(const ir::MemOperand& m, int delta) {
        if (m.baseReg == 0xFF) return;
        e_.movRegMem(R11, R15, offA(m.baseReg), D);
        e_.aluRegImm(delta > 0 ? 0 : 5, R11, static_cast<u32>(delta > 0 ? delta : -delta), D);
        e_.movMemReg(R15, offA(m.baseReg), R11, D);
    }

    void emitAddress(const ir::MemOperand& m, Reg dst) {
        if (m.preDec) updateAn(m, -static_cast<int>(m.accessSize ? m.accessSize : 1));
        emitAddressRaw(m, dst);
    }

    // Load an IR operand into a 32-bit register, zero-extended for byte/word.
    void load(const ir::Operand& o, u8 size, Reg reg) {
        switch (o.kind) {
        case ir::Operand::Kind::Dn:
            if (size == 1)
                e_.movzxRegMem(reg, R15, offD(o.reg), B);
            else if (size == 2)
                e_.movzxRegMem(reg, R15, offD(o.reg), W);
            else
                e_.movRegMem(reg, R15, offD(o.reg), D);
            break;
        case ir::Operand::Kind::An:
            if (size == 1)
                e_.movzxRegMem(reg, R15, offA(o.reg), B);
            else if (size == 2)
                e_.movzxRegMem(reg, R15, offA(o.reg), W);
            else
                e_.movRegMem(reg, R15, offA(o.reg), D);
            break;
        case ir::Operand::Kind::Imm:
            e_.movRegImm32(reg, o.imm);
            break;
        case ir::Operand::Kind::Mem: {
            emitAddress(o.mem, R10);
            e_.movRegReg(RDX, R10, D);
            emitRead(size);
            if (reg != RAX) e_.movRegReg(reg, RAX, D);
            if (o.mem.postInc) updateAn(o.mem, static_cast<int>(o.mem.accessSize ? o.mem.accessSize : 1));
            break;
        }
        default:
            e_.movRegImm32(reg, 0);
            break;
        }
    }

    void store(const ir::Operand& o, u8 size, Reg reg) {
        switch (o.kind) {
        case ir::Operand::Kind::Dn:
            e_.movMemReg(R15, offD(o.reg), reg, sz(size));
            break;
        case ir::Operand::Kind::An:
            e_.movMemReg(R15, offA(o.reg), reg, D);
            break;
        case ir::Operand::Kind::Mem: {
            emitAddress(o.mem, R10);
            e_.movRegReg(R8, reg, D);
            e_.movRegReg(RDX, R10, D);
            emitWrite(size);
            if (o.mem.postInc) updateAn(o.mem, static_cast<int>(o.mem.accessSize ? o.mem.accessSize : 1));
            break;
        }
        default: break;
        }
    }

    // Read-modify-write pair: load() already advanced the base register for
    // a postincrement operand (and decremented it for predecrement), so a
    // plain store() would recompute the address from the updated base and
    // advance it a second time. loadRmw() performs the predecrement but
    // defers the postincrement; storeRmw() recomputes the raw address from
    // the not-yet-advanced base and applies the postincrement once.
    void loadRmw(const ir::Operand& o, u8 size, Reg reg) {
        if (o.kind != ir::Operand::Kind::Mem) {
            load(o, size, reg);
            return;
        }
        if (o.mem.preDec) updateAn(o.mem, -static_cast<int>(o.mem.accessSize ? o.mem.accessSize : 1));
        emitAddressRaw(o.mem, R10);
        e_.movRegReg(RDX, R10, D);
        emitRead(size);
        if (reg != RAX) e_.movRegReg(reg, RAX, D);
    }

    void storeRmw(const ir::Operand& o, u8 size, Reg reg) {
        if (o.kind != ir::Operand::Kind::Mem) {
            store(o, size, reg);
            return;
        }
        emitAddressRaw(o.mem, R10);
        e_.movRegReg(R8, reg, D);
        e_.movRegReg(RDX, R10, D);
        emitWrite(size);
        if (o.mem.postInc) updateAn(o.mem, static_cast<int>(o.mem.accessSize ? o.mem.accessSize : 1));
    }

    void flagStore(int offset, CC cc) {
        // Use DL so materializing flags does not clobber the result value
        // (which may live in AL) or the other operand registers.
        e_.setcc(cc, RDX);
        e_.movMemReg(R15, offset, RDX, B);
    }
    void flagClear(int offset) { e_.movMemImm(R15, offset, 0, B); }
    void flagSet(int offset) { e_.movMemImm(R15, offset, 1, B); }

    void flagsArith(u8 size, bool setX) {
        flagStore(offV, CC::O);
        flagStore(offN, CC::S);
        flagStore(offZ, CC::E);
        flagStore(offC, CC::B);
        if (setX) flagStore(offX, CC::B);
        (void)size;
    }
    void flagsNZClearVC(u8 size) {
        flagStore(offN, CC::S);
        flagStore(offZ, CC::E);
        flagClear(offV);
        flagClear(offC);
        (void)size;
    }
    void flagsCmpA() {
        flagStore(offV, CC::O);
        flagStore(offN, CC::S);
        flagStore(offZ, CC::E);
        flagStore(offC, CC::B);
    }

    void testResult(u8 size) {
        e_.testRegReg(RAX, RAX, sz(size));
    }
    void testReg(Reg reg, u8 size) {
        e_.testRegReg(reg, reg, sz(size));
    }

    void signExtendLow16(Reg reg) {
        e_.shlRegImm(reg, 16, D);
        e_.sarRegImm(reg, 16, D);
    }

    void signExtendLow8(Reg reg) {
        e_.shlRegImm(reg, 24, D);
        e_.sarRegImm(reg, 24, D);
    }

    void emitCondTest(m68k::Condition cond) {
        emitStateArg();
        e_.movRegImm32(RDX, static_cast<u32>(cond));
        emitHelper(reinterpret_cast<void*>(&m68k_test_condition));
        e_.testRegReg(RAX, RAX, D);
    }

    void jumpEpilogue() { e_.jmp(epilogue_); }

    void emitExceptionExit(u32 guestNext) {
        e_.movMemImm(R15, offPC, guestNext, D);
        jumpEpilogue();
    }

    void moveMemHelper(u32 guestNext) {
        // Check the pending-exception byte after helper operations that can
        // fault (DIV/CHK).
        Emitter::Label ok;
        e_.movRegReg(R10, RAX, D); // preserve helper result
        e_.movzxRegMem(RAX, R15, offExc, B);
        e_.testRegReg(RAX, RAX, D);
        e_.jcc(CC::E, ok);
        emitExceptionExit(guestNext);
        e_.bind(ok);
        e_.movRegReg(RAX, R10, D);
    }

    void lowerMovem(const ir::Insn& in) {
        u32 count = static_cast<u32>(std::popcount(static_cast<unsigned>(in.mask)));
        u8 size = in.size;
        u32 predecAdjust = in.a.mem.preDec ? count * size : 0;

        auto addressFor = [&](u32 offset, Reg dst) {
            emitAddressRaw(in.a.mem, dst);
            if (predecAdjust) e_.aluRegImm(5, dst, predecAdjust, D);
            if (offset) e_.aluRegImm(0, dst, offset, D);
        };

        if (in.toMemory) {
            u32 slot = 0;
            if (in.a.mem.preDec) {
                // Predecrement: bit 15 maps to D0, memory ascending D0..A7.
                for (int bit = 15; bit >= 0; --bit) {
                    if (!(in.mask & (1u << bit))) continue;
                    int regIndex = 15 - bit;
                    if (regIndex < 8)
                        e_.movRegMem(RAX, R15, offD(regIndex), D);
                    else
                        e_.movRegMem(RAX, R15, offA(regIndex - 8), D);
                    addressFor(slot * size, RDX);
                    e_.movRegReg(R8, RAX, D);
                    emitWrite(size);
                    ++slot;
                }
            } else {
                for (int bit = 0; bit < 16; ++bit) {
                    if (!(in.mask & (1u << bit))) continue;
                    if (bit < 8)
                        e_.movRegMem(RAX, R15, offD(bit), D);
                    else
                        e_.movRegMem(RAX, R15, offA(bit - 8), D);
                    addressFor(slot * size, RDX);
                    e_.movRegReg(R8, RAX, D);
                    emitWrite(size);
                    ++slot;
                }
            }
        } else {
            u32 slot = 0;
            // A load whose register mask contains the base register must use
            // the original effective address for every slot: loading An from
            // memory overwrites the state field, so recomputing the address
            // from state on the next slot would walk off the loaded value.
            // This hit F-15 Strike Eagle II's decompressor: MOVEM.L
            // 10(A0),A0-A3 loaded A0 first and then used it as the base for
            // A1-A3, corrupting the title/name-entry graphics on the JIT only.
            // Park the original address in R12 (callee-saved, preserved by the
            // read helpers). Postincrement additionally leaves the advanced
            // address in the base register (hardware behavior; needed for the
            // stack-walk fix on A7 in the mask).
            const bool baseInList = in.a.mem.baseReg != 0xFF &&
                (in.mask & (1u << (8 + in.a.mem.baseReg))) != 0;
            if (baseInList) {
                emitAddressRaw(in.a.mem, R12);
                if (in.a.mem.preDec) e_.aluRegImm(5, R12, predecAdjust, D);
            }
            for (int bit = 0; bit < 16; ++bit) {
                if (!(in.mask & (1u << bit))) continue;
                if (baseInList) {
                    e_.movRegReg(RDX, R12, D);
                    if (slot * size) e_.aluRegImm(0, RDX, slot * size, D);
                } else {
                    addressFor(slot * size, RDX);
                }
                emitRead(size);
                if (bit < 8) {
                    if (size == 2) {
                        // Original 68000: MOVEM.W loads sign-extend into data
                        // registers as well (68010+ preserves the high word).
                        signExtendLow16(RAX);
                        e_.movMemReg(R15, offD(bit), RAX, D);
                    } else {
                        e_.movMemReg(R15, offD(bit), RAX, sz(size));
                    }
                } else {
                    if (size == 2) signExtendLow16(RAX);
                    e_.movMemReg(R15, offA(bit - 8), RAX, D);
                }
                ++slot;
            }
            if (baseInList) {
                if (in.a.mem.postInc) {
                    e_.aluRegImm(0, R12, count * size, D);
                    e_.movMemReg(R15, offA(in.a.mem.baseReg), R12, D);
                }
                return;
            }
        }
        if (in.a.mem.baseReg != 0xFF) {
            // Final address-register update, recomputed from the state because
            // helper calls may clobber caller-saved registers.
            e_.movRegMem(RAX, R15, offA(in.a.mem.baseReg), D);
            if (in.a.mem.preDec)
                e_.aluRegImm(5, RAX, predecAdjust, D);
            else if (in.a.mem.postInc)
                e_.aluRegImm(0, RAX, count * size, D);
            else
                return;
            e_.movMemReg(R15, offA(in.a.mem.baseReg), RAX, D);
        }
    }

    void lower(const ir::Insn& in, bool last) {
        u8 size = in.size ? in.size : 4;
        Emitter::Label l1, l2;

        switch (in.op) {
        case ir::Op::Nop: break;
        case ir::Op::Mov: {
            load(in.a, size, RAX);
            if (in.b.kind == ir::Operand::Kind::An) {
                // MOVEA does not affect the condition codes.
                if (size == 2) signExtendLow16(RAX);
                e_.movMemReg(R15, offA(in.b.reg), RAX, D);
            } else {
                testResult(size);
                if (!in.suppressFlags) flagsNZClearVC(size);
                store(in.b, size, RAX);
            }
            break;
        }
        case ir::Op::Add:
        case ir::Op::Sub:
        case ir::Op::Cmp:
        case ir::Op::And:
        case ir::Op::Or:
        case ir::Op::Eor: {
            load(in.a, size, R12);
            if (in.op == ir::Op::Cmp)
                load(in.b, size, R13);
            else
                loadRmw(in.b, size, R13);
            u8 alu = 0;
            if (in.op == ir::Op::Add)
                alu = 0;
            else if (in.op == ir::Op::Sub || in.op == ir::Op::Cmp)
                alu = 5;
            else if (in.op == ir::Op::And)
                alu = 4;
            else if (in.op == ir::Op::Or)
                alu = 1;
            else
                alu = 6;
            e_.aluRegReg(alu, R13, R12, sz(size));
            if (in.op == ir::Op::Add || in.op == ir::Op::Sub) {
                if (!in.suppressFlags) flagsArith(size, true);
            } else if (in.op == ir::Op::Cmp) {
                flagsArith(size, false);
            } else {
                if (!in.suppressFlags) flagsNZClearVC(size);
            }
            if (in.op != ir::Op::Cmp) storeRmw(in.b, size, R13);
            break;
        }
        case ir::Op::AddA:
        case ir::Op::SubA:
        case ir::Op::CmpA: {
            load(in.a, size, R12);
            if (size == 2) signExtendLow16(R12);
            e_.movRegMem(R13, R15, offA(in.b.reg), D);
            if (in.op == ir::Op::AddA) {
                e_.aluRegReg(0, R13, R12, D);
                e_.movMemReg(R15, offA(in.b.reg), R13, D);
            } else if (in.op == ir::Op::SubA) {
                e_.aluRegReg(5, R13, R12, D);
                e_.movMemReg(R15, offA(in.b.reg), R13, D);
            } else {
                e_.aluRegReg(7, R13, R12, D);
                flagsCmpA();
            }
            break;
        }
        case ir::Op::AddQ:
        case ir::Op::SubQ: {
            loadRmw(in.b, size, R13);
            e_.aluRegImm(in.op == ir::Op::AddQ ? 0 : 5, R13, in.imm, sz(size));
            if (!in.suppressFlags) flagsArith(size, true);
            storeRmw(in.b, size, R13);
            break;
        }
        case ir::Op::AddAn:
        case ir::Op::SubAn: {
            e_.movRegMem(R13, R15, offA(in.b.reg), D);
            e_.aluRegImm(in.op == ir::Op::AddAn ? 0 : 5, R13, in.imm, D);
            e_.movMemReg(R15, offA(in.b.reg), R13, D);
            break;
        }
        case ir::Op::AddX:
        case ir::Op::SubX: {
            load(in.a, size, R12);
            loadRmw(in.b, size, R13);
            e_.movRegReg(R8, R12, D);
            e_.movRegReg(RDX, R13, D);
            e_.movRegImm32(R9, size);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(in.op == ir::Op::AddX ? &m68k_addx_call : &m68k_subx_call));
            storeRmw(in.b, size, RAX);
            break;
        }
        case ir::Op::Neg: {
            loadRmw(in.b, size, R13);
            e_.negReg(R13, sz(size));
            if (!in.suppressFlags) flagsArith(size, true);
            storeRmw(in.b, size, R13);
            break;
        }
        case ir::Op::NegX: {
            loadRmw(in.b, size, R13);
            e_.movRegReg(RDX, R13, D);
            e_.movRegImm32(R8, size);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_negx_call));
            storeRmw(in.b, size, RAX);
            break;
        }
        case ir::Op::Not: {
            loadRmw(in.b, size, R13);
            e_.notReg(R13, sz(size));
            // x86 NOT does not affect the flags, so materializing N/Z from
            // the host flags would read stale values; TEST the result at
            // the operand size first (as TST does).
            testReg(R13, size);
            if (!in.suppressFlags) flagsNZClearVC(size);
            storeRmw(in.b, size, R13);
            break;
        }
        case ir::Op::Clr: {
            e_.movRegImm32(RAX, 0);
            store(in.b, size, RAX);
            if (!in.suppressFlags) {
                flagClear(offN);
                flagSet(offZ);
                flagClear(offV);
                flagClear(offC);
            }
            break;
        }
        case ir::Op::Tst: {
            load(in.b, size, R13);
            testReg(R13, size);
            if (!in.suppressFlags) flagsNZClearVC(size);
            break;
        }
        case ir::Op::Ext: {
            load(in.b, in.srcSize, R13);
            if (in.srcSize == 1)
                signExtendLow8(R13);
            else
                signExtendLow16(R13);
            testReg(R13, size);
            if (!in.suppressFlags) flagsNZClearVC(size);
            e_.movMemReg(R15, offD(in.b.reg), R13, sz(size));
            break;
        }
        case ir::Op::Swap: {
            e_.movRegMem(R13, R15, offD(in.b.reg), D);
            e_.rolRegImm(R13, 16, D);
            testReg(R13, 4);
            if (!in.suppressFlags) flagsNZClearVC(4);
            e_.movMemReg(R15, offD(in.b.reg), R13, D);
            break;
        }
        case ir::Op::Abcd:
        case ir::Op::Sbcd: {
            load(in.a, 1, R12);
            loadRmw(in.b, 1, R13);
            e_.movRegReg(R8, R12, D);
            e_.movRegReg(RDX, R13, D);
            e_.movRegImm32(R9, in.op == ir::Op::Sbcd ? 1 : 0);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_abcd));
            storeRmw(in.b, 1, RAX);
            break;
        }
        case ir::Op::Nbcd: {
            loadRmw(in.b, 1, R13);
            e_.movRegReg(RDX, R13, D);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_nbcd));
            storeRmw(in.b, 1, RAX);
            break;
        }
        case ir::Op::Tas: {
            loadRmw(in.b, 1, R13);
            e_.movRegReg(RDX, R13, D);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_tas));
            storeRmw(in.b, 1, RAX);
            break;
        }
        case ir::Op::MulU:
        case ir::Op::MulS: {
            load(in.a, 2, R12);
            load(in.b, 2, R13);
            if (in.op == ir::Op::MulS) {
                signExtendLow16(R12);
                signExtendLow16(R13);
            }
            e_.imulRegReg(R13, R12);
            testReg(R13, 4);
            if (!in.suppressFlags) flagsNZClearVC(4);
            e_.movMemReg(R15, offD(in.b.reg), R13, D);
            break;
        }
        case ir::Op::DivU:
        case ir::Op::DivS: {
            load(in.a, 2, R12);
            load(in.b, 4, R13);
            e_.movRegReg(R8, R12, D);
            e_.movRegReg(RDX, R13, D);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(in.op == ir::Op::DivU ? &m68k_divu : &m68k_divs));
            moveMemHelper(in.guestNext);
            e_.movMemReg(R15, offD(in.b.reg), RAX, D);
            break;
        }
        case ir::Op::Asl:
        case ir::Op::Asr:
        case ir::Op::Lsl:
        case ir::Op::Lsr:
        case ir::Op::Rol:
        case ir::Op::Ror:
        case ir::Op::Roxl:
        case ir::Op::Roxr: {
            u32 opt = in.op == ir::Op::Asl ? 0 : in.op == ir::Op::Asr ? 1 :
                in.op == ir::Op::Lsl                                  ? 2 :
                in.op == ir::Op::Lsr                                  ? 3 :
                in.op == ir::Op::Rol                                  ? 4 :
                in.op == ir::Op::Ror                                  ? 5 :
                in.op == ir::Op::Roxl                                 ? 6 :
                                                                        7;
            u32 packed = opt | (static_cast<u32>(size) << 8);
            loadRmw(in.b, size, R13);
            if (in.a.kind == ir::Operand::Kind::Dn) {
                e_.movRegMem(RDX, R15, offD(in.a.reg), D);
                e_.aluRegImm(4, RDX, 63, D);
                e_.shlRegImm(RDX, 16, D);
                e_.aluRegImm(1, RDX, packed, D);
            } else {
                packed |= (in.imm & 0xFFFF) << 16;
                e_.movRegImm32(RDX, packed);
            }
            e_.movRegReg(R8, R13, D);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_shift_call));
            storeRmw(in.b, size, RAX);
            break;
        }
        case ir::Op::Btst:
        case ir::Op::Bset:
        case ir::Op::Bclr:
        case ir::Op::Bchg: {
            u32 opt = in.op == ir::Op::Btst ? 0 : in.op == ir::Op::Bset ? 1 :
                in.op == ir::Op::Bclr                                   ? 2 :
                                                                          3;
            u32 packed = opt | (static_cast<u32>(size) << 8);
            if (in.op == ir::Op::Btst)
                load(in.b, size, R13);
            else
                loadRmw(in.b, size, R13);
            if (in.a.kind == ir::Operand::Kind::Dn) {
                e_.movRegMem(RDX, R15, offD(in.a.reg), D);
                e_.aluRegImm(4, RDX, 0xFF, D);
                e_.shlRegImm(RDX, 16, D);
                e_.aluRegImm(1, RDX, packed, D);
            } else {
                packed |= (in.a.imm & 0xFF) << 16;
                e_.movRegImm32(RDX, packed);
            }
            e_.movRegReg(R8, R13, D);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_bitop_call));
            if (in.op != ir::Op::Btst) storeRmw(in.b, size, RAX);
            break;
        }
        case ir::Op::Lea: {
            if (in.a.kind == ir::Operand::Kind::Mem) {
                emitAddressRaw(in.a.mem, R10);
                e_.movMemReg(R15, offA(in.b.reg), R10, D);
            }
            break;
        }
        case ir::Op::Pea: {
            if (in.a.kind == ir::Operand::Kind::Mem) {
                emitAddressRaw(in.a.mem, R10);
                e_.movRegReg(RDX, R10, D);
                emitStateArg();
                emitHelper(reinterpret_cast<void*>(&m68k_push32));
            }
            break;
        }
        case ir::Op::Bcc: {
            emitCondTest(in.cond);
            e_.jcc(CC::NE, l1);
            e_.movMemImm(R15, offPC, b_.fallthrough, D);
            jumpEpilogue();
            e_.bind(l1);
            e_.movMemImm(R15, offPC, in.target, D);
            jumpEpilogue();
            break;
        }
        case ir::Op::Bra:
            e_.movMemImm(R15, offPC, in.target, D);
            jumpEpilogue();
            break;
        case ir::Op::Jmp: {
            if (in.a.kind == ir::Operand::Kind::Imm)
                e_.movRegImm32(RDX, in.a.imm);
            else if (in.a.kind == ir::Operand::Kind::Mem) {
                emitAddressRaw(in.a.mem, R10);
                e_.movRegReg(RDX, R10, D);
            } else if (in.a.kind == ir::Operand::Kind::An)
                e_.movRegMem(RDX, R15, offA(in.a.reg), D);
            e_.movMemReg(R15, offPC, RDX, D);
            jumpEpilogue();
            break;
        }
        case ir::Op::Jsr: {
            e_.movRegImm32(RDX, b_.fallthrough);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_push32));
            if (in.a.kind == ir::Operand::Kind::Imm)
                e_.movRegImm32(RDX, in.a.imm);
            else if (in.a.kind == ir::Operand::Kind::Mem) {
                emitAddressRaw(in.a.mem, R10);
                e_.movRegReg(RDX, R10, D);
            } else if (in.a.kind == ir::Operand::Kind::An)
                e_.movRegMem(RDX, R15, offA(in.a.reg), D);
            e_.movMemReg(R15, offPC, RDX, D);
            jumpEpilogue();
            break;
        }
        case ir::Op::Rts:
        case ir::Op::Rte:
        case ir::Op::Rtr: {
            emitStateArg();
            if (in.op == ir::Op::Rts)
                emitHelper(reinterpret_cast<void*>(&m68k_rts));
            else if (in.op == ir::Op::Rte)
                emitHelper(reinterpret_cast<void*>(&m68k_rte));
            else
                emitHelper(reinterpret_cast<void*>(&m68k_rtr));
            jumpEpilogue();
            break;
        }
        case ir::Op::DBcc: {
            emitCondTest(in.cond);
            e_.jcc(CC::NE, l1); // condition true -> no decrement, fall through
            // condition false: decrement low word, branch if result != $FFFF
            e_.movzxRegMem(RAX, R15, offD(in.b.reg), W);
            e_.aluRegImm(5, RAX, 1, W);
            e_.movMemReg(R15, offD(in.b.reg), RAX, W);
            e_.aluRegImm(7, RAX, 0xFFFF, W);
            e_.jcc(CC::NE, l2);
            e_.movMemImm(R15, offPC, b_.fallthrough, D);
            jumpEpilogue();
            e_.bind(l1);
            e_.movMemImm(R15, offPC, b_.fallthrough, D);
            jumpEpilogue();
            e_.bind(l2);
            e_.movMemImm(R15, offPC, in.target, D);
            jumpEpilogue();
            break;
        }
        case ir::Op::Scc: {
            emitCondTest(in.cond);
            e_.jcc(CC::E, l1);
            e_.movRegImm32(RAX, 0xFF);
            e_.jmp(l2);
            e_.bind(l1);
            e_.movRegImm32(RAX, 0);
            e_.bind(l2);
            store(in.b, 1, RAX);
            break;
        }
        case ir::Op::Link: {
            e_.movRegImm32(RDX, in.b.reg);
            e_.movRegImm32(R8, static_cast<u32>(static_cast<s16>(in.imm)));
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_link));
            break;
        }
        case ir::Op::Unlk: {
            e_.movRegImm32(RDX, in.b.reg);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_unlk));
            break;
        }
        case ir::Op::MoveM:
            lowerMovem(in);
            break;
        case ir::Op::MoveP: {
            if (in.a.kind != ir::Operand::Kind::Dn) break;
            if (in.toMemory) {
                e_.movRegMem(R9, R15, offD(in.a.reg), D);
                emitAddressRaw(in.b.mem, R10);
                e_.movRegReg(RDX, R10, D);
                e_.movRegImm32(R8, size);
                emitStateArg();
                emitHelper(reinterpret_cast<void*>(&m68k_movep_write));
            } else {
                emitAddressRaw(in.b.mem, R10);
                e_.movRegReg(RDX, R10, D);
                e_.movRegImm32(R8, size);
                emitStateArg();
                emitHelper(reinterpret_cast<void*>(&m68k_movep_read));
                if (size == 2) {
                    e_.movRegReg(RDX, RAX, D);
                    e_.movRegMem(RAX, R15, offD(in.a.reg), D);
                    e_.movMemReg(R15, offD(in.a.reg), RDX, W);
                } else {
                    e_.movMemReg(R15, offD(in.a.reg), RAX, D);
                }
            }
            break;
        }
        case ir::Op::MoveFromSR: {
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_get_sr));
            store(in.b, 2, RAX);
            break;
        }
        case ir::Op::MoveToSR: {
            load(in.a, 2, RDX);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_set_sr));
            break;
        }
        case ir::Op::MoveFromCCR: {
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_get_ccr));
            store(in.b, 2, RAX);
            break;
        }
        case ir::Op::MoveToCCR: {
            load(in.a, 2, RDX);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_set_ccr));
            break;
        }
        case ir::Op::LogicalStatus: {
            e_.movRegImm32(RDX, in.imm);
            e_.movRegImm32(R8, in.subop);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_logical_status));
            break;
        }
        case ir::Op::MoveUSP: {
            e_.movRegImm32(RDX, in.a.reg);
            e_.movRegImm32(R8, in.toMemory ? 1 : 0);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_move_usp));
            break;
        }
        case ir::Op::Exg: {
            if (in.a.kind == ir::Operand::Kind::An)
                e_.movRegMem(RDX, R15, offA(in.a.reg), D);
            else
                e_.movRegMem(RDX, R15, offD(in.a.reg), D);
            if (in.b.kind == ir::Operand::Kind::An)
                e_.movRegMem(RAX, R15, offA(in.b.reg), D);
            else
                e_.movRegMem(RAX, R15, offD(in.b.reg), D);
            if (in.a.kind == ir::Operand::Kind::An)
                e_.movMemReg(R15, offA(in.a.reg), RAX, D);
            else
                e_.movMemReg(R15, offD(in.a.reg), RAX, D);
            if (in.b.kind == ir::Operand::Kind::An)
                e_.movMemReg(R15, offA(in.b.reg), RDX, D);
            else
                e_.movMemReg(R15, offD(in.b.reg), RDX, D);
            break;
        }
        case ir::Op::Chk: {
            load(in.a, 2, RDX);
            e_.movRegMem(RAX, R15, offD(in.b.reg), D);
            e_.movRegReg(R8, RDX, D);
            e_.movRegReg(RDX, RAX, D);
            e_.movRegImm32(R9, in.b.reg);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_chk));
            Emitter::Label ok;
            e_.movzxRegMem(RAX, R15, offExc, B);
            e_.testRegReg(RAX, RAX, D);
            e_.jcc(CC::E, ok);
            emitExceptionExit(in.guestNext);
            e_.bind(ok);
            break;
        }
        case ir::Op::Trap: {
            e_.movMemImm(R15, offPC, b_.fallthrough, D);
            e_.movRegImm32(RDX, in.imm);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_trap));
            jumpEpilogue();
            break;
        }
        case ir::Op::LineException: {
            // Stacked PC must be the Line-A/Line-F instruction itself,
            // not the fallthrough: handlers adjust it by +2 and RTE.
            e_.movMemImm(R15, offPC, in.guestAddress, D);
            e_.movRegImm32(RDX, in.imm);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_take_exception));
            jumpEpilogue();
            break;
        }
        case ir::Op::TrapV: {
            e_.movzxRegMem(RAX, R15, offV, B);
            e_.testRegReg(RAX, RAX, D);
            e_.jcc(CC::E, l1);
            e_.movMemImm(R15, offPC, b_.fallthrough, D);
            e_.movRegImm32(RDX, 7);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_trap));
            jumpEpilogue();
            e_.bind(l1);
            e_.movMemImm(R15, offPC, b_.fallthrough, D);
            jumpEpilogue();
            break;
        }
        case ir::Op::Stop: {
            e_.movMemImm(R15, offPC, b_.fallthrough, D);
            e_.movRegImm32(RDX, in.imm);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_set_sr));
            e_.movMemImm(R15, offStopped, 1, B);
            jumpEpilogue();
            break;
        }
        case ir::Op::Illegal: {
            e_.movMemImm(R15, offPC, b_.fallthrough, D);
            emitStateArg();
            emitHelper(reinterpret_cast<void*>(&m68k_illegal));
            jumpEpilogue();
            break;
        }
        case ir::Op::Reset:
            break;
        }
        (void)last;
    }

    const ir::Block& b_;
    Emitter e_;
    Emitter::Label epilogue_;
};

} // namespace

GeneratedBlock generate(const ir::Block& block) {
    Codegen cg(block);
    return cg.run();
}

} // namespace RetroRecomp::x64
