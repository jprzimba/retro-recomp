# SNES CPU: 65C816

**Status: decoder, disassembler, static analysis, reference interpreter and a
baseline native x64 JIT are implemented; the platform is still experimental.**
The SNES console's CPU is the WDC 65C816 (a 16-bit extension of the
65C802/65C02). Super Mario World boots through the native JIT in the standalone
host; full SNES support still requires audio, PPU accuracy and validation
evidence (`docs/SNES.md`, `docs/SNES_GAMES.md`).

## Implemented (`src/snes/cpu/`, `src/snes/recompiler/`)

| File | Role |
|---|---|
| `snes/cpu/decoder.h/.cpp` | Full 256-opcode 65C816 decoder: mnemonic, addressing mode, operand bytes, M/X-dependent immediate lengths, relative displacements, approximate base cycles. Single source of truth for encodings. |
| `snes/cpu/disasm.h/.cpp` | Operand formatter used by `snesretrotool disasm` and reports. |
| `snes/cpu/state.h` | `SnesCpuState` (ABI field order with static asserts) and flag helpers (`C Z I D X M V N`, emulation mode forcing M/X, status push rules, `execHelper` pointer for the JIT). |
| `snes/cpu/interp.h/.cpp` | Reference interpreter: `snesCpuReset`, `snesCpuStep`, `snesExecuteInsn`, `snesCpuRun`, `snesCpuNmi`/`snesCpuIrq` (native and emulation vectors, RTI/RTL/RTS, BRK/COP, WAI/STP). |
| `snes/cpu/analysis.h/.cpp` | Recursive-descent static analysis from reset and interrupt/exception vectors with M/X width tracking (`REP`/`SEP`), block entries, indirect sites and issues. |
| `snes/recompiler/ir.h/.cpp` | SNES block IR: decodes a block with fixed E/M/X width state, ends at control flow / width changes. |
| `snes/recompiler/jit.h/.cpp` | Native x64 block compiler + persistent `.snc` cache. Blocks are `void block(SnesCpuState*)` (RCX=state in R15); PC updates and branch conditions are native machine code, other operations call a semantic helper via `SnesCpuState::execHelper` so cached code stays relocatable. |
| `snes/recompiler/recompiler.h/.cpp` | `snesRecompileRom`: validate → analyze → compile entry blocks → save cache (used by the launcher). |

## Architectural state

| Register | Width | Role |
|---|---|---|
| A | 8/16-bit | Accumulator; width selected by the `M` flag in `P`; high byte = B |
| X, Y | 8/16-bit | Index registers; width selected by the `X` flag in `P` |
| S | 16-bit | Stack pointer in bank 0 (emulation mode fixes the high byte to `$01`) |
| D | 16-bit | Direct-page base (ignored while `E=1`, direct page is `$0000`) |
| DBR | 8-bit | Data bank register (bits 16-23 of absolute addresses) |
| PBR | 8-bit | Program bank register (bits 16-23 of the PC) |
| PC | 16-bit | Program counter within the current bank |
| P | 8-bit | Flags: `N V M X D I Z C` (bit 4 is B in the pushed copy in emulation mode) |
| E | 1 | Emulation-mode flag (1 at reset; forces 8-bit A/X/Y and S/D rules) |

Reset enters **emulation mode** (`E=1`, `PBR=$00`, `DBR=$00`, `D=$0000`,
`S=$01FF`, `P=$34`, `PC` from `$00FFFC`). `XCE` exchanges carry and `E`.
`REP`/`SEP` cannot clear M/X while `E=1`.

## Addressing and semantics covered

- Implied, accumulator, immediate (byte / M / X width), direct (`D`-relative,
  16-bit wrap), direct indexed X/Y, `(dp)`, `(dp,X)`, `(dp),Y`, `[dp]`,
  `[dp],Y`, absolute, absolute indexed X/Y, absolute long, absolute long X,
  stack relative, `(d,S),Y`, relative 8/16-bit, `MVN`/`MVP` (encoded operands
  destination bank then source bank; disassembler prints `MVN src,dst`).
  Multi-byte accesses wrap within the bank.
- Interrupts: native vectors `$00FFE4` COP, `$00FFE6` BRK, `$00FFE8` ABORT,
  `$00FFEA` NMI, `$00FFEE` IRQ; emulation `$00FFF4` COP, `$00FFF8` ABORT,
  `$00FFFA` NMI, `$00FFFC` RESET, `$00FFFE` IRQ/BRK. Interrupts clear `D`, set
  `I`, set `PBR=0`; native pushes `PBR, PC, P`, emulation pushes `PC, P` with
  B set for BRK/COP and clear for hardware IRQ/NMI. `RTI` restores the frame.
- Binary and decimal (BCD) `ADC`/`SBC` 8/16-bit, compares, `BIT` (immediate
  does not touch N/V), `TSB`/`TRB`, shifts/rotates, `XBA`, `XCE`, transfers,
  stack operations (`PHA..PLY`, `PEA`, `PEI`, `PER`, `PHB/PLB`, `PHK`,
  `PHD/PLD`, `PHP/PLP`), `WAI`, `STP`, `WDM` (2-byte NOP).

### Known approximations (documented, not hidden)

- Cycle counts are approximate base cycles (no page-cross/direct-page-low
  penalties). Native blocks check the cycle budget per block, the reference
  interpreter per instruction, so the exact frame-boundary PC can differ by
  instructions inside an idle loop while architectural results match.
- Decimal `V` is derived from the binary intermediate (undefined on hardware).
- `WDM` (reserved) is treated as a 2-byte NOP.
- Static analysis assumes 8-bit A/X/Y at vector entries and keeps tracked
  width across `PLP`/`RTI`; runtime JIT discovery fills gaps.
- The JIT is a baseline: control flow/PC are native, instruction semantics are
  executed by a helper call per instruction (no fetch/decode loop at runtime);
  inlining hot operations natively is planned. Blocks in RAM are checked
  against their current WRAM bytes before reuse and recompiled when
  self-modifying code overwrites them (e.g. Chrono Trigger's NMI trampoline at
  `$0500`); RAM blocks are not persisted in `.snc` caches.

## Evidence (`snestests`, 56 tests)

- `tests/test_snes_ppu.cpp` (4 tests): window layer masking/colour-math
  gating, hidden scanline-0 sampling, OBJ tile high-bit second pattern table
  addressing and OBJ palette 0-3 colour-math bypass.
- `tests/test_snes_cpu.cpp` (26 tests): decoder known opcodes/all 256 across
  M/X widths, disassembler formatting, reset, 8/16-bit load/store, direct/
  indirect/long addressing, binary and BCD `ADC`/`SBC`, compares/BIT,
  branches/loops, `JSR/RTS`, `JSL/RTL`, `XCE`/`REP`/`SEP`, `MVN`/`MVP`,
  NMI/IRQ/BRK/COP frames + `RTI`, `WAI`/`STP`, synthetic analysis, and a real
  Super Mario World boot slice + analysis. Real dump analysis via
  `snesretrotool analyze`: **1369 instructions, 172 block entries, 1 indirect
  site (`$00:86F7`), 0 issues (COMPLETE)**.
- `tests/test_snes_platform.cpp`: SNES embed/release/cache identity, separate
  SNES game id (`snes/game_id.*`), SNES settings/bindings round-trip and the
  platform-aware in-game controller profile (SNES action labels, both Xbox and
  PlayStation always shown, no Mega Drive-only six-button/C/Mode entries).
- `tests/test_snes_jit.cpp`: synthetic JIT/interpreter state + WRAM equality,
  self-modifying WRAM block recompilation (a trampoline is installed, called,
  overwritten and called again; stale native code would give count 2 instead
  of 3), block structural check (ends in RET), `.snc` cache round-trip and
  rejection of wrong-hash/corrupted caches, and a 400-frame Super Mario World
  differential run: JIT and reference interpreter produce **pixel-identical
  framebuffers**, identical WRAM and active SPC700/S-DSP audio (53,641
  non-black pixels, 1821 JIT blocks / 259,581 native bytes, 11,974 IPL bytes,
  audio peak 3,981 / RMS 429.52, 0 compile failures).
- `tests/test_snes_audio.cpp`: synthetic S-DSP BRR voice with independent
  music/effects bus gains, and an SPC700 program uploaded through the IPL port
  handshake and executed with port output verification.
- `snesretrotool frames "roms\Super Mario World (U) [!].smc" 360` runs the
  native JIT to the title screen (~1817 blocks, ~259 KB native code).
