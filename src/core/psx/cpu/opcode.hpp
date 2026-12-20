#pragma once

namespace RetroRecomp::psx::cpu {

	enum class Opcode {
#define OPCODE(mnemonic, opcode, operand1, operand2, operand3) mnemonic,
#include "core/psx/cpu/opcodes.def"
#undef OPCODE
		INVALID
	};

	inline const char* opcode_to_str(Opcode opcode) {
		switch (opcode) {
#define OPCODE(mnemonic, opcode, operand1, operand2, operand3) \
	case Opcode::mnemonic:                                     \
		return #mnemonic;
#include "core/psx/cpu/opcodes.def"
#undef OPCODE
			default:
				return "<INVALID>";
		}
	}

} // namespace cpu
