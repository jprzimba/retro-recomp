#pragma once
#include "core/megadrive/recompiler/ir/ir.h"
#include <string>
#include <vector>

namespace RetroRecomp::x64 {

	struct GeneratedBlock {
		bool ok = false;
		std::string error;
		std::vector<u8> code;
		u32 cycles = 0;
	};

	// Lower an IR block to x86-64 machine code for the Microsoft x64 ABI.
	// Calling convention: void block(M68KState* state), state pointer passed in
	// RCX and kept in R15.
	GeneratedBlock generate(const ir::Block &block);

} // namespace RetroRecomp::x64
