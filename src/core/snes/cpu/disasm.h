#pragma once
// 65C816 disassembler used by snesretrotool and the analyzer reports.
#include "core/snes/cpu/decoder.h"
#include <string>

namespace RetroRecomp::snes {

	// Formats one decoded instruction. `pc` is the address of the opcode within
	// the current program bank (used for relative branch targets).
	std::string snesDisassemble(const SnesInsn &insn, u16 pc);

} // namespace RetroRecomp::snes
