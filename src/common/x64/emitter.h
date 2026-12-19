#pragma once
// Minimal x86-64 machine code emitter used by the 68000 recompiler backend.
// Only the instruction forms needed by the backend are implemented. The code
// is position-independent except for absolute helper addresses, which are
// encoded as 64-bit immediates.
#include "common/types.h"
#include <vector>
#include <cstddef>

namespace RetroRecomp::x64 {

enum Reg : u8 {
    RAX = 0,
    RCX = 1,
    RDX = 2,
    RBX = 3,
    RSP = 4,
    RBP = 5,
    RSI = 6,
    RDI = 7,
    R8 = 8,
    R9 = 9,
    R10 = 10,
    R11 = 11,
    R12 = 12,
    R13 = 13,
    R14 = 14,
    R15 = 15
};

enum class CC : u8 {
    O = 0,
    NO = 1,
    B = 2,
    AE = 3,
    E = 4,
    NE = 5,
    BE = 6,
    A = 7,
    S = 8,
    NS = 9,
    P = 10,
    NP = 11,
    L = 12,
    GE = 13,
    LE = 14,
    G = 15
};

enum Size : u8 { B = 1,
                 W = 2,
                 D = 4,
                 Q = 8 };

class Emitter {
public:
    struct Label {
        size_t pos = static_cast<size_t>(-1);
        std::vector<size_t> patches;
    };

    std::vector<u8> code;

    void emit8(u8 v) { code.push_back(v); }
    void emit16(u16 v) {
        emit8(static_cast<u8>(v));
        emit8(static_cast<u8>(v >> 8));
    }
    void emit32(u32 v) {
        for (int i = 0; i < 4; ++i) emit8(static_cast<u8>(v >> (i * 8)));
    }
    void emit64(u64 v) {
        for (int i = 0; i < 8; ++i) emit8(static_cast<u8>(v >> (i * 8)));
    }

    void movRegImm32(Reg dst, u32 imm);
    void movRegImm64(Reg dst, u64 imm);
    void movRegReg(Reg dst, Reg src, Size size);
    void movRegMem(Reg dst, Reg base, s32 disp, Size size);
    void movMemReg(Reg base, s32 disp, Reg src, Size size);
    void movMemImm(Reg base, s32 disp, u32 imm, Size size);
    void movzxRegMem(Reg dst, Reg base, s32 disp, Size srcSize);
    void movsxRegMem(Reg dst, Reg base, s32 disp, Size srcSize);
    void movzxRegReg8(Reg dst, Reg src8);

    void aluRegReg(u8 op, Reg dst, Reg src, Size size);
    void aluRegImm(u8 op, Reg dst, u32 imm, Size size);
    void testRegReg(Reg a, Reg b, Size size);
    void imulRegReg(Reg dst, Reg src);
    void negReg(Reg reg, Size size);
    void notReg(Reg reg, Size size);
    void shlRegImm(Reg reg, u8 count, Size size);
    void shrRegImm(Reg reg, u8 count, Size size);
    void sarRegImm(Reg reg, u8 count, Size size);
    void rolRegImm(Reg reg, u8 count, Size size);

    void setcc(CC cc, Reg reg8);
    void cmovcc(CC cc, Reg dst, Reg src);
    void jcc(CC cc, Label& label);
    void jmp(Label& label);
    void callReg(Reg reg);
    void ret();
    void pushReg(Reg reg);
    void popReg(Reg reg);
    void subRsp(u32 amount);
    void addRsp(u32 amount);
    void leaRegMem(Reg dst, Reg base, s32 disp);
    void nop() { emit8(0x90); }
    void int3() { emit8(0xCC); }

    void bind(Label& label);
    bool hasUnboundLabels() const { return unbound_ > 0; }

private:
    void rex(bool w, Reg r, Reg x, Reg b);
    void modrm(u8 mod, u8 reg, u8 rm) { emit8(static_cast<u8>((mod << 6) | ((reg & 7) << 3) | (rm & 7))); }
    void memModrm(u8 regField, Reg base, s32 disp);
    void sizePrefix(Size size);
    void aluOpcode(u8 op, Size size);

    size_t unbound_ = 0;
};

} // namespace RetroRecomp::x64
