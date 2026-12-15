# Recompiler Pipeline

**Scope.** This document describes the recompiler pipeline as implemented for
Retro Recomp's first platform, the Sega Mega Drive: a 68000 guest frontend,
architecture-independent IR, and a Windows x86-64 native backend. It is also
the reference pattern for future platforms — each new guest CPU/backend pair
must provide the same stages (validation, analysis, IR lowering, reference
interpreter, native generation, JIT/cache) with its own decoder and state —
but no second pair exists yet, and none is claimed here.

## 1. ROM validation

`Rom::load` reads the image without modifying it and computes SHA-256 and the
Mega Drive checksum (sum of big-endian words from `$200` to the end). The header
parser validates:

- SEGA signature at `$100`
- reset vector at `$004`
- initial stack pointer sanity
- stored checksum versus computed checksum
- image size and word alignment

Validation warnings are surfaced in the launcher and never hide failures.

## 2. Static analysis

`m68k::analyzeRom` performs recursive descent starting from:

- the reset vector
- exception vectors 2–63 that point inside ROM

For each address it decodes one instruction, marks code bytes, and follows:

- fall-through after ordinary instructions
- Bcc/BRA/BSR/DBcc targets
- JSR/JMP absolute and PC-relative targets
- RTS/RTE/RTR/TRAP/STOP/ILLEGAL as terminators

Indirect JSR/JMP sites are recorded but cannot be followed statically. The result
contains basic-block entries, an instruction histogram, unsupported/truncated
instruction issues, and a coverage report.

For the supplied Shinobi III image the analysis reports:

- 1,664 instructions
- 298 basic blocks
- 1 indirect jump site (`JSR (A6)` at `$000508`, target loaded from RAM)
- 0 unsupported / 0 truncated instructions

The indirect jump is why runtime discovery and JIT compilation are mandatory.

## 3. Basic blocks and IR

`ir::buildBlock` decodes from a block entry until control flow or a size limit
(48 instructions / 512 bytes). It produces IR operations with explicit sizes,
effective addresses, branch targets and flag behavior.

IR is intentionally architecture-neutral: register numbers refer to 68000
registers, sizes are 1/2/4, and memory operands describe base/index/displacement
and pre/post update semantics. See `NATIVE_CODE_GENERATION.md` for the IR shape.

## 4. Optimization

`ir::optimize` performs local block optimization:

- remove NOPs
- backward dead-flag analysis: suppress flag materialization when a later write
  kills all flags before any read (block entry/exit conservatively treats flags
  as live)
- constant folding of immediate arithmetic on data registers when flags are dead
- remove adjacent overwritten register moves with no side-effecting source

Optimization statistics are available in diagnostics; correctness is tested by
differential execution.

## 5. x86-64 generation

`x64::generate` emits machine code with this contract:

```
void block(M68KState* state);   // RCX = state
```

- Prologue preserves R15/R12/R13.
- R15 holds the state pointer for the whole block.
- Results are materialized into `M68KState` after each operation; the block adds
  its approximate guest cycle count at the end.
- Branches set `state->pc` and return to the dispatcher.
- Helpers implement memory, division, shifts with X, BCD, MOVEM-adjacent complex
  operations, exceptions and system instructions.

The generated code ends with `RET`, which is also used by the cache validator.

## 6. JIT and cache

`Jit` maps guest PC → `CompiledBlock`:

```
CompiledBlock {
  start, fallthrough, fallsThrough, cycles, guestBytes, irInstructions,
  codeSize, code pointer
}
```

- Missing blocks are compiled on demand and appended to the cache.
- Blocks that cannot be compiled raise the illegal-instruction exception rather
  than silently skipping work.
- The persistent cache (`cache/<sha256>.mdc`) stores each block's metadata plus
  native bytes, with CRC-32 per entry.
- Cache load requires: magic, cache version, `sizeof(M68KState)`, ROM size,
  ROM SHA-256, plausible entry count, valid size, CRC and final RET byte.
- Any mismatch rejects the cache; the runtime recompiles.
- Runtime-discovered blocks are saved when the game window closes.

## 7. Reference interpreter

`ir::executeBlock` executes the same IR in C++ and is used to:

- differential-test the JIT block by block and frame by frame
- serve as a diagnosis/reference path for non-ROM code
- validate flag, addressing and memory semantics

`retrotool diff` compares JIT and interpreter after every block.
`retrotool diffboot` compares complete machines, including VDP state and RAM, at frame
boundaries (and `blockdiff` can localize the first differing block).

`diff`/`diffboot` drive both machines from reset with no controller input, so they
only reach the attract demo. Gameplay paths that need specific input (bosses,
menus) are reached by replaying a recorded session with `MD_MOVIE=`; the PC,
block and exception traces documented in `TESTING.md` then localize the guilty
instruction. The Round 1 boss reset was exactly such a divergence
(`MOVEM.L (A7)+` with A7 inside the mask) and is now covered by a dedicated JIT
vs. interpreter test.

## 8. Current limitations

- Only one guest frontend / host backend pair is implemented (68000 → IR →
  x86-64). The stage list above is Mega Drive/68000-shaped today; a future
  platform repeats it with its own frontend (and, if needed, its own host
  backend) rather than reinterpreting these modules.
- Static analysis cannot follow computed jumps/tables; runtime JIT fills the gap.
- Non-ROM execution is not JIT-compiled; it would require a memory-view abstraction.
- The optimizer is local to a basic block.
- Cycle counts are approximate (see `M68K.md` and `PERFORMANCE.md`).
