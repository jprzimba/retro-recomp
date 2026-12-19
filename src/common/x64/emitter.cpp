#include "common/x64/emitter.h"

namespace RetroRecomp::x64 {

void Emitter::rex(bool w, Reg r, Reg x, Reg b) {
    u8 v = static_cast<u8>(0x40 | (w ? 8 : 0) | (((r >> 3) & 1) << 2) | (((x >> 3) & 1) << 1) | ((b >> 3) & 1));
    if (v != 0x40) emit8(v);
}

void Emitter::memModrm(u8 regField, Reg base, s32 disp) {
    u8 b = base & 7;
    bool needSib = (b == 4); // RSP/R12
    bool forceDisp = (b == 5); // RBP/R13 with no displacement needs disp8=0
    u8 mod;
    if (disp == 0 && !forceDisp)
        mod = 0;
    else if (disp >= -128 && disp <= 127)
        mod = 1;
    else
        mod = 2;
    if (needSib) {
        modrm(mod, regField, 4);
        emit8(static_cast<u8>((0 << 6) | (4 << 3) | b)); // scale=1, no index
        if (mod == 1)
            emit8(static_cast<u8>(disp));
        else if (mod == 2)
            emit32(static_cast<u32>(disp));
    } else {
        modrm(mod, regField, base);
        if (mod == 1)
            emit8(static_cast<u8>(disp));
        else if (mod == 2)
            emit32(static_cast<u32>(disp));
    }
}

void Emitter::sizePrefix(Size size) {
    if (size == W) emit8(0x66);
}

void Emitter::movRegImm32(Reg dst, u32 imm) {
    if (dst >= 8) emit8(0x41);
    emit8(static_cast<u8>(0xB8 + (dst & 7)));
    emit32(imm);
}

void Emitter::movRegImm64(Reg dst, u64 imm) {
    rex(true, dst, RAX, dst);
    emit8(static_cast<u8>(0xB8 + (dst & 7)));
    emit64(imm);
}

void Emitter::movRegReg(Reg dst, Reg src, Size size) {
    sizePrefix(size);
    rex(size == Q, src, RAX, dst);
    emit8(size == B ? 0x88 : 0x89);
    modrm(3, src, dst);
}

void Emitter::movRegMem(Reg dst, Reg base, s32 disp, Size size) {
    sizePrefix(size);
    rex(size == Q, dst, RAX, base);
    emit8(size == B ? 0x8A : 0x8B);
    memModrm(dst, base, disp);
}

void Emitter::movMemReg(Reg base, s32 disp, Reg src, Size size) {
    sizePrefix(size);
    rex(size == Q, src, RAX, base);
    emit8(size == B ? 0x88 : 0x89);
    memModrm(src, base, disp);
}

void Emitter::movMemImm(Reg base, s32 disp, u32 imm, Size size) {
    sizePrefix(size);
    rex(size == Q, RAX, RAX, base);
    emit8(size == B ? 0xC6 : 0xC7);
    memModrm(0, base, disp);
    if (size == B)
        emit8(static_cast<u8>(imm));
    else if (size == W)
        emit16(static_cast<u16>(imm));
    else
        emit32(imm);
}

void Emitter::movzxRegMem(Reg dst, Reg base, s32 disp, Size srcSize) {
    rex(false, dst, RAX, base);
    emit8(0x0F);
    emit8(srcSize == B ? 0xB6 : 0xB7);
    memModrm(dst, base, disp);
}

void Emitter::movsxRegMem(Reg dst, Reg base, s32 disp, Size srcSize) {
    rex(false, dst, RAX, base);
    emit8(0x0F);
    emit8(srcSize == B ? 0xBE : 0xBF);
    memModrm(dst, base, disp);
}

void Emitter::movzxRegReg8(Reg dst, Reg src8) {
    rex(false, dst, RAX, src8);
    emit8(0x0F);
    emit8(0xB6);
    modrm(3, dst, src8);
}

void Emitter::aluOpcode(u8 op, Size size) {
    // op is the group index for ALU operations (0=add,1=or,2=adc,3=sbb,4=and,5=sub,6=xor,7=cmp).
    static const u8 bases[8] = { 0x00, 0x08, 0x10, 0x18, 0x20, 0x28, 0x30, 0x38 };
    emit8(static_cast<u8>(bases[op & 7] + (size == B ? 0 : 1)));
}

void Emitter::aluRegReg(u8 op, Reg dst, Reg src, Size size) {
    sizePrefix(size);
    rex(size == Q, src, RAX, dst);
    aluOpcode(op, size);
    modrm(3, src, dst);
}

void Emitter::aluRegImm(u8 op, Reg dst, u32 imm, Size size) {
    sizePrefix(size);
    rex(size == Q, RAX, RAX, dst);
    emit8(size == B ? 0x80 : 0x81);
    modrm(3, op & 7, dst);
    if (size == B)
        emit8(static_cast<u8>(imm));
    else if (size == W)
        emit16(static_cast<u16>(imm));
    else
        emit32(imm);
}

void Emitter::testRegReg(Reg a, Reg b, Size size) {
    sizePrefix(size);
    rex(size == Q, b, RAX, a);
    emit8(size == B ? 0x84 : 0x85);
    modrm(3, b, a);
}

void Emitter::imulRegReg(Reg dst, Reg src) {
    rex(false, dst, RAX, src);
    emit8(0x0F);
    emit8(0xAF);
    modrm(3, dst, src);
}

void Emitter::negReg(Reg reg, Size size) {
    sizePrefix(size);
    rex(size == Q, RAX, RAX, reg);
    emit8(size == B ? 0xF6 : 0xF7);
    modrm(3, 3, reg);
}

void Emitter::notReg(Reg reg, Size size) {
    sizePrefix(size);
    rex(size == Q, RAX, RAX, reg);
    emit8(size == B ? 0xF6 : 0xF7);
    modrm(3, 2, reg);
}

void Emitter::shlRegImm(Reg reg, u8 count, Size size) {
    sizePrefix(size);
    rex(size == Q, RAX, RAX, reg);
    emit8(size == B ? 0xC0 : 0xC1);
    modrm(3, 4, reg);
    emit8(count & 63);
}
void Emitter::shrRegImm(Reg reg, u8 count, Size size) {
    sizePrefix(size);
    rex(size == Q, RAX, RAX, reg);
    emit8(size == B ? 0xC0 : 0xC1);
    modrm(3, 5, reg);
    emit8(count & 63);
}
void Emitter::sarRegImm(Reg reg, u8 count, Size size) {
    sizePrefix(size);
    rex(size == Q, RAX, RAX, reg);
    emit8(size == B ? 0xC0 : 0xC1);
    modrm(3, 7, reg);
    emit8(count & 63);
}
void Emitter::rolRegImm(Reg reg, u8 count, Size size) {
    sizePrefix(size);
    rex(size == Q, RAX, RAX, reg);
    emit8(size == B ? 0xC0 : 0xC1);
    modrm(3, 0, reg);
    emit8(count & 63);
}

void Emitter::setcc(CC cc, Reg reg8) {
    rex(false, RAX, RAX, reg8);
    emit8(0x0F);
    emit8(static_cast<u8>(0x90 + static_cast<u8>(cc)));
    modrm(3, 0, reg8);
}

void Emitter::cmovcc(CC cc, Reg dst, Reg src) {
    rex(false, dst, RAX, src);
    emit8(0x0F);
    emit8(static_cast<u8>(0x40 + static_cast<u8>(cc)));
    modrm(3, dst, src);
}

void Emitter::jcc(CC cc, Label& label) {
    emit8(0x0F);
    emit8(static_cast<u8>(0x80 + static_cast<u8>(cc)));
    if (label.pos != static_cast<size_t>(-1)) {
        s32 rel = static_cast<s32>(label.pos) - static_cast<s32>(code.size() + 4);
        emit32(static_cast<u32>(rel));
    } else {
        label.patches.push_back(code.size());
        emit32(0);
        ++unbound_;
    }
}

void Emitter::jmp(Label& label) {
    emit8(0xE9);
    if (label.pos != static_cast<size_t>(-1)) {
        s32 rel = static_cast<s32>(label.pos) - static_cast<s32>(code.size() + 4);
        emit32(static_cast<u32>(rel));
    } else {
        label.patches.push_back(code.size());
        emit32(0);
        ++unbound_;
    }
}

void Emitter::callReg(Reg reg) {
    rex(false, RAX, RAX, reg);
    emit8(0xFF);
    modrm(3, 2, reg);
}

void Emitter::ret() { emit8(0xC3); }

void Emitter::pushReg(Reg reg) {
    if (reg >= 8) emit8(0x41);
    emit8(static_cast<u8>(0x50 + (reg & 7)));
}
void Emitter::popReg(Reg reg) {
    if (reg >= 8) emit8(0x41);
    emit8(static_cast<u8>(0x58 + (reg & 7)));
}

void Emitter::subRsp(u32 amount) {
    emit8(0x48);
    if (amount <= 127) {
        emit8(0x83);
        emit8(0xEC);
        emit8(static_cast<u8>(amount));
    } else {
        emit8(0x81);
        emit8(0xEC);
        emit32(amount);
    }
}
void Emitter::addRsp(u32 amount) {
    emit8(0x48);
    if (amount <= 127) {
        emit8(0x83);
        emit8(0xC4);
        emit8(static_cast<u8>(amount));
    } else {
        emit8(0x81);
        emit8(0xC4);
        emit32(amount);
    }
}

void Emitter::leaRegMem(Reg dst, Reg base, s32 disp) {
    rex(false, dst, RAX, base);
    emit8(0x8D);
    memModrm(dst, base, disp);
}

void Emitter::bind(Label& label) {
    label.pos = code.size();
    for (size_t patch : label.patches) {
        s32 rel = static_cast<s32>(label.pos) - static_cast<s32>(patch + 4);
        code[patch] = static_cast<u8>(rel);
        code[patch + 1] = static_cast<u8>(rel >> 8);
        code[patch + 2] = static_cast<u8>(rel >> 16);
        code[patch + 3] = static_cast<u8>(rel >> 24);
        if (unbound_) --unbound_;
    }
    label.patches.clear();
}

} // namespace RetroRecomp::x64
