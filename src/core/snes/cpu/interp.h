#pragma once
// Reference 65C816 interpreter (the differential oracle for the future
// SNES JIT, AGENTS.md §5). It executes real guest instructions through
// SnesBus; it is not a shortcut for the recompiled main CPU path.
#include "core/snes/cpu/state.h"
#include "core/snes/cpu/decoder.h"
#include <string>

namespace RetroRecomp::snes {

	struct SnesStepResult {
		bool ok = true;
		u32 instructions = 0;
		std::string error;
	};

	// Resets the CPU to the SNES reset state (emulation mode, PC from $00FFFC).
	void snesCpuReset(SnesCpuState &cpu, SnesBus &bus);

	// Executes a single instruction at PBR:PC. Returns ok=false on a truncated
	// instruction (never expected on valid ROM code) or a missing bus.
	SnesStepResult snesCpuStep(SnesCpuState &cpu);

	// Executes one already-decoded instruction against `cpu` (advances PC and
	// updates the CPU state). Shared by the reference step loop and the native
	// JIT helper so both paths execute identical semantics.
	SnesStepResult snesExecuteInsn(SnesCpuState &cpu, const SnesInsn &insn);

	// Executes until an error, a WAI/STP halt, or `maxInstructions`.
	SnesStepResult snesCpuRun(SnesCpuState &cpu, u32 maxInstructions);

	// Interrupt delivery. NMI is edge-triggered by hardware and always taken;
	// IRQ is ignored while the I flag is set. Both return true when an interrupt
	// was delivered (the caller then resumes execution at the handler).
	bool snesCpuNmi(SnesCpuState &cpu, SnesBus &bus);
	bool snesCpuIrq(SnesCpuState &cpu, SnesBus &bus);

} // namespace RetroRecomp::snes
