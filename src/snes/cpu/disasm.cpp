#include "snes/cpu/disasm.h"
#include <cstdio>

namespace RetroRecomp::snes {
namespace {

std::string hex(unsigned value, int digits) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "$%0*X", digits, value);
    return buf;
}

} // namespace

std::string snesDisassemble(const SnesInsn& insn, u16 pc) {
    const char* name = snesMnemonicName(insn.mnemonic);
    switch (insn.mode) {
    case SnesAddrMode::Implied:
        return name;
    case SnesAddrMode::Accumulator:
        return std::string(name) + " A";
    case SnesAddrMode::Immediate:
        return std::string(name) + " #" + hex(insn.operand, insn.wide ? 4 : 2);
    case SnesAddrMode::Direct:
        return std::string(name) + " " + hex(insn.operand & 0xFF, 2);
    case SnesAddrMode::DirectX:
        return std::string(name) + " " + hex(insn.operand & 0xFF, 2) + ",X";
    case SnesAddrMode::DirectY:
        return std::string(name) + " " + hex(insn.operand & 0xFF, 2) + ",Y";
    case SnesAddrMode::DirectIndirect:
        return std::string(name) + " (" + hex(insn.operand & 0xFF, 2) + ")";
    case SnesAddrMode::DirectIndirectX:
        return std::string(name) + " (" + hex(insn.operand & 0xFF, 2) + ",X)";
    case SnesAddrMode::DirectIndirectY:
        return std::string(name) + " (" + hex(insn.operand & 0xFF, 2) + "),Y";
    case SnesAddrMode::DirectIndirectLong:
        return std::string(name) + " [" + hex(insn.operand & 0xFF, 2) + "]";
    case SnesAddrMode::DirectIndirectLongY:
        return std::string(name) + " [" + hex(insn.operand & 0xFF, 2) + "],Y";
    case SnesAddrMode::Absolute:
        return std::string(name) + " " + hex(insn.operand & 0xFFFF, 4);
    case SnesAddrMode::AbsoluteX:
        return std::string(name) + " " + hex(insn.operand & 0xFFFF, 4) + ",X";
    case SnesAddrMode::AbsoluteY:
        return std::string(name) + " " + hex(insn.operand & 0xFFFF, 4) + ",Y";
    case SnesAddrMode::AbsoluteLong:
        return std::string(name) + " " + hex(insn.operand & 0xFFFFFF, 6);
    case SnesAddrMode::AbsoluteLongX:
        return std::string(name) + " " + hex(insn.operand & 0xFFFFFF, 6) + ",X";
    case SnesAddrMode::AbsoluteIndirect:
        return std::string(name) + " (" + hex(insn.operand & 0xFFFF, 4) + ")";
    case SnesAddrMode::AbsoluteIndirectX:
        return std::string(name) + " (" + hex(insn.operand & 0xFFFF, 4) + ",X)";
    case SnesAddrMode::AbsoluteIndirectLong:
        return std::string(name) + " [" + hex(insn.operand & 0xFFFF, 4) + "]";
    case SnesAddrMode::StackRelative:
        return std::string(name) + " " + hex(insn.operand & 0xFF, 2) + ",S";
    case SnesAddrMode::StackRelativeIndirectY:
        return std::string(name) + " (" + hex(insn.operand & 0xFF, 2) + ",S),Y";
    case SnesAddrMode::Relative8:
    case SnesAddrMode::Relative16: {
        const u16 target = static_cast<u16>(pc + insn.length + insn.displacement);
        return std::string(name) + " " + hex(target, 4);
    }
    case SnesAddrMode::BlockMove: {
        // Encoded operands are destination bank then source bank; assemblers
        // write the mnemonic as "MVN src,dst" (verified against Super Mario
        // World's 54 7E 00 = copy from bank $00 into WRAM $7E).
        const unsigned dst = insn.operand & 0xFF;
        const unsigned src = (insn.operand >> 8) & 0xFF;
        return std::string(name) + " " + hex(src, 2) + "," + hex(dst, 2);
    }
    }
    return name;
}

} // namespace RetroRecomp::snes
