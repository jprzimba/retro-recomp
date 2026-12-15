# Native Code Generation

**Scope.** This document describes Retro Recomp's current native backend:
Windows x86-64 code generation for the 68000 guest (the Mega Drive platform).
A future guest CPU keeps this backend only if its state/ABI fits; a future
host backend needs its own ABI document and its own cache versioning. The
rules that bind every backend (state-access discipline, helper ABI, cache
validation) are in `AGENTS.md` §5–§6.

## Generated block ABI

```
void block(M68KState* state)
```

Microsoft x64 calling convention:

- RCX = `M68KState*`
- prologue: `push r15; push r12; push r13; sub rsp, 32`
- R15 = state pointer
- R12/R13 are scratch values that must survive helper calls; both are callee-saved
- helpers are called by loading their absolute address into R11 and using `call r11`
- epilogue restores R13/R12/R15 and returns

The 32-byte stack allocation satisfies shadow space and 16-byte alignment.

## State access

D/A registers, PC, flags and cycle counter are accessed through R15 with
`offsetof`-derived displacements. Any field change is an ABI change and requires a
cache version bump.

## Flag materialization

After an operation, `SETcc` writes each architectural flag byte. The emitter uses
DL (not AL) for `SETcc` so result values held in AL survive flag materialization.
This was a real bug caught by the machine differential test.

- ADD/SUB: OF→V, SF→N, ZF→Z, CF→C, CF→X
- CMP: same except X unchanged
- logic/MOVE/TST: N/Z from the result, V/C cleared, X unchanged
- CLR: Z=1, N=V=C=0
- helpers (DIV, shifts, BCD, ADDX) update flags directly in the state

## Helpers

Helpers are ordinary C++ functions:

- memory read/write (8/16/32, big-endian)
- division and multiply helpers
- shifts/rotates with X semantics
- BCD, TAS, CHK, TRAP, RTS/RTE/RTR, LINK/UNLK, MOVEP
- interrupt/exception delivery

Helper calls clobber all caller-saved registers. Codegen keeps live operands in
R12/R13 (callee-saved) across helper calls and reloads addresses when needed.
MOVEM recomputes the base address for each slot because R10/R11 are caller-saved.

Two MOVEM rules are easy to get wrong and are covered by tests:

- With **predecrement**, the registers are stored A7..A0, D7..D0, so `A7` lands
  at the highest address; the value stored for `An` is the register's value
  *before* the decrement.
- With **postincrement**, if the base register is inside the mask the hardware
  leaves the *incremented address* in it and discards the value read from memory.
  The base value is captured before the loads (in R12) because the load of `A7`
  overwrites the state field; adding the increment to the loaded value instead
  walks the stack pointer off the end of RAM.

## Addressing

- base address registers are loaded from state; displacements are added in 32-bit
  arithmetic
- index registers honor `.W` (sign-extend low 16) and `.L`
- predecrement updates the address register before the access; postincrement after
- byte accesses to A7 update by 2
- absolute/PC-relative addresses are compile-time constants

## Control flow

- BRA/JMP write the target PC and return
- Bcc evaluates the architectural flags through a helper, writes either the target
  or fall-through PC, and returns
- DBcc decrements the low word when the condition is false and branches unless the
  result is `$FFFF`
- JSR/BSR push the fall-through PC and jump
- RTS/RTE/RTR and exceptions run helpers that update PC
- a block that reaches its instruction/byte limit stores its fall-through PC

## Emitter

The emitter supports only the forms used by the backend:

- MOV/MOVZX/MOVSX (register, memory, immediate)
- ALU register/register and register/immediate
- TEST, IMUL, NEG, NOT, shifts/rotates
- SETcc, Jcc, JMP, CALL reg, PUSH/POP, stack adjustment, LEA, RET

Encodings are unit-tested byte-for-byte for representative forms. REX, ModRM and
SIB generation include RSP/R12 and RBP/R13 displacement edge cases.

## Validation

- Generated code ends with `RET`.
- A block cannot be executed from invalid executable memory.
- The cache validates version, state size, ROM hash, entry size, CRC and RET.
- The game executes compiled blocks through the same `Jit::run` dispatcher used by
  the tests.

## Performance notes

The backend is deliberately simple: values are loaded and stored per operation.
It trades some host instructions for clear, testable semantics. Measured headless
throughput is far above the required 7.67 MHz guest rate; the remaining performance
work is rendering/audio and compatibility, not raw JIT speed.

## Future optimizations

- keep frequently used guest registers in host registers across blocks
- keep flags in host flags between operations and materialize only at boundaries
- inline RAM/ROM fast paths for memory operands
- superblocks/trace formation with interrupt checks
- register allocation for IR temporaries
