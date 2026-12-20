#pragma once
#include "core/megadrive/recompiler/ir/ir.h"
#include "core/megadrive/recompiler/m68k/state.h"

namespace RetroRecomp::ir {

	// Reference IR interpreter. Used for differential testing and as a fallback
	// for code executed outside the recompilable ROM area.
	bool executeBlock(M68KState &state, const Block &block);
	bool evaluateCondition(m68k::Condition c, const M68KState &s);

	// Execute one IR instruction (exposed for unit tests).
	void executeInsn(M68KState &state, const Insn &insn, u32 fallthrough);

} // namespace RetroRecomp::ir
