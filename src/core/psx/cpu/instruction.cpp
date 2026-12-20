#include "core/psx/cpu/cpu.h"
#include "core/psx/cpu/instruction.h"
#include <cstdio>
#include <string>

namespace RetroRecomp::psx::cpu {

	Instruction::Instruction(u32 word) :
		m_word(word), m_opcode(decode()) { }

	// TODO: Using X-Macros for instruction decoding & disassembly sounded like a good idea initially, but it
	// got a bit out of hand. This should be refactored, if not to completely remove X-Macros use, to remove
	// the disassembly part of it for some simplicty.

	Opcode Instruction::decode() {
		const auto primary_opcode = op_prim();

		const bool is_cop_instr = m_word >> 30 & 1;

		// Disable formattinig to keep macro defs in a single line for brevity
		// clang-format off

  if (is_cop_instr) {  // Co-processor insruction
    const auto cop_opcode = op_cop();

    if (is_cop2_cmd()) {
      m_operands = { OPERAND_IMM25, OPERAND_NONE, OPERAND_NONE };
      return Opcode::COP2;
    }
    else if (cop_opcode == 0b010000'1'0000) { // COP0 instruction
      // RFE is the only COP0 instruction implemented on PlayStation hardware with this encoding
      return Opcode::RFE;
    } else {
      switch (cop_opcode) {  // Other COPn instruction
#define OPCODE_COP(mnemonic, opcode, operand1, operand2, operand3) \
  case opcode: m_operands = { operand1, operand2, operand3 }; return Opcode::mnemonic;
#include "core/psx/cpu/opcodes.def"
#undef OPCODE_COP
        default: goto prim_encoding; // LWC/SWC instructions use this encoding (op is first 6 bits)
      }
    }
  } else if (primary_opcode != 0) {  // non-SPECIAL insruction
  prim_encoding:
    switch (primary_opcode) {
#define OPCODE_PRIM(mnemonic, opcode, operand1, operand2, operand3) \
  case opcode: m_operands = { operand1, operand2, operand3 }; return Opcode::mnemonic;
#include "core/psx/cpu/opcodes.def"
#undef OPCODE_PRIM
      default: return Opcode::INVALID;
    }
  } else {  // SPECIAL insruction
    const u8 secondary_opcode = op_sec();

    switch (secondary_opcode) {
#define OPCODE_SEC(mnemonic, opcode, operand1, operand2, operand3) \
  case opcode: m_operands = { operand1, operand2, operand3 }; return Opcode::mnemonic;
#include "core/psx/cpu/opcodes.def"
#undef OPCODE_SEC
      default: return Opcode::INVALID;
    }
  }
		// clang-format on
	}

	std::string Instruction::disassemble() const {
		char buf[64];
		std::snprintf(buf, sizeof(buf), "%s 0x%08X", opcode_to_str(m_opcode), m_word);
		return std::string(buf);
	}

} // namespace RetroRecomp::psx::cpu
