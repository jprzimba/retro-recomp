# AGENTS.md — Development Instructions

This file is mandatory reading for any AI agent or developer modifying the
project. It describes the architecture, standards, and rules that keep the
recompiler genuine and testable.

## 1. Mission

Build a real Sega Mega Drive → Windows x86-64 native recompilation system.
Shinobi III is the primary compatibility target. Native execution means
translating 68000 instructions into host machine code; an interpreter must not be
substituted for the recompiled main CPU path.

## 2. Before modifying code

1. Inspect the existing implementation and tests first.
2. Read the relevant document under `docs/`.
3. Reproduce the current behaviour with `mdtool` or `mdtests`.
4. Identify whether a change affects the generated-code ABI, cache format, or
   `M68KState` layout.
5. Make the smallest coherent change; compile and test immediately.

Do not delete or rewrite files you do not understand. The ROM is user data and
must never be modified, moved into the repository, or committed.

## 3. Build and test requirements

- Windows x64, MSVC C++20, CMake 3.25+.
- Build with `compile.bat` or:
  ```bat
  cmake --build build --config Release
  ```
- Run `build\Release\mdtests.exe` after every major change.
- A change to semantics requires a test. Prefer differential tests against the
  IR interpreter for new JIT behaviour.
- Keep the build warning-free under `/W4`. Do not silence warnings that indicate
  real bugs.
- Never commit without explicit authorization from the user.

## 4. C++ conventions

- Standard: C++20. No compiler-specific extensions except Win32 APIs.
- Namespace `md`; submodules `md::m68k`, `md::ir`, `md::x64`.
- Types: `u8/u16/u32/u64/s8/...` from `common/types.h`.
- Classes: `PascalCase`; functions/variables: `camelCase`; members end with `_`.
- Prefer `const`, `constexpr`, and `[[nodiscard]]` where meaningful.
- Do not use exceptions for emulation control flow. Use explicit status values.
- Avoid hidden allocations in hot paths. The emulation loop and rendering path
  should not allocate per frame.
- Comments must be in English and explain hardware/ABI decisions, not trivial code.

## 5. Recompiler rules

- The decoder is the single source of truth for instruction encodings.
- Never silently ignore an unsupported instruction. Either implement it, or
  report it in the analysis/coverage report and raise the correct exception at
  runtime.
- IR must stay architecture-independent. Do not leak x86 register numbers into
  the IR.
- Flags are architectural state. Any change to flag semantics must be tested for
  8/16/32-bit operands, including X, Z-on-clear rules for ADDX/SUBX/NEGX and BCD.
- Effective addresses, especially `(d8,An,Xn)` and `(d8,PC,Xn)`, must respect the
  68000 index-size bit: `.W` sign-extends the low 16 bits; `.L` uses all 32 bits.
- Postincrement/predecrement must use the correct byte/word/long increment and
  A7 byte alignment (2 bytes).
- MOVEM uses contiguous slots for set mask bits, not `bitIndex * size` offsets.
  Predecrement uses the reversed mask layout.
- JIT blocks may be entered only at valid instruction boundaries.
- The generated-code ABI is:
  - Microsoft x64 calling convention
  - `void block(M68KState*)`
  - state pointer passed in RCX and retained in R15
  - R12/R13 preserved by generated code
  - helper calls use the standard Windows x64 ABI
- Any change to the state layout, helper ABI, or code generation must bump
  `kRecompilerCacheVersion` in `src/recompiler/jit.h`.

## 6. Cache rules

- Cache entries are keyed by ROM SHA-256 and validated by version, state size,
  ROM size, entry CRC-32, and a RET structural check.
- Never execute a cache entry that fails validation.
- Cache failures must fall back to compilation, not crash.
- When changing generated code, invalidate older caches by bumping the version.

## 7. Hardware rules

- Bus accesses must mask to the 24-bit 68000 address space.
- ROM is read-only; writes are ignored.
- Work RAM is 64 KB at `0xFF0000`, mirrored through `0xE00000-0xFFFFFF`.
- Z80 RAM is 8 KB at `0x0000-0x1FFF` in Z80 space.
- The Z80 must be reset when the 68k asserts the reset line, and must start at
  `$0000` when reset is released.
- VDP DMA source region selection uses register 23. RAM-region DMA uses the low
  16 bits with the appropriate RAM base.
- Interrupts: vector 28 = HInt (level 4), vector 30 = VInt (level 6), priority
  follows the 68000 interrupt mask.
- Timing may be approximate only where documented. Do not change timing without
  updating the performance/compatibility docs.

## 8. Documentation rules

- All documentation, comments, commit messages, and reports must be in English.
- Update `docs/COMPATIBILITY.md` whenever an instruction, hardware feature, or
  known limitation changes.
- Do not claim support without implementation and evidence (test, trace, or
  measured output).
- Keep `README.md`, `AGENTS.md`, and `docs/` synchronized with code.

## 9. Performance rules

- Target 59.92 Hz presentation; do not speed up game logic to fake 60 FPS.
- Measure before optimizing. `mdtool boot` reports frames/second and
  `mdtool steps/diff` report JIT statistics.
- Do not allocate in the frame loop. Reuse buffers.
- Multithreading is allowed only with a clear benefit and correct synchronization
  (audio thread, launcher worker, game thread). The 68000 and VDP timeline must
  stay deterministic.
- VSync presentation is optional; frame pacing must be independent of the host
  refresh rate.

## 10. Current known blocker

Shinobi III boots, initializes the VDP and Z80, decompresses assets and uploads
partial CRAM, but has not yet reached a stable title screen. The observed reboot
occurs after the sprite/state routine at `$00FDDC`, at the register-context restore
`MOVEM.L $00FF0000,<mask>` (`$00FDF2`), followed by `RTS` from an unexpected
stack pointer. The `$00FF00F8` sound/sequence command counter reaches the `$71`
path here; the exact dependency on sound-driver acknowledgment is still under
investigation. Do not paper over this by skipping code, faking success, or
hard-coding game state. See `docs/COMPATIBILITY.md` for traces.
