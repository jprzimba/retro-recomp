# SNES CPU: 65C816

**Status: frontend implemented (decoder, disassembler, static analysis,
reference interpreter); native JIT planned — still not supported.** The SNES
console's CPU is the WDC 65C816 (a 16-bit extension of the 65C802/65C02). This
document records the architectural facts and what the SNES core implements
today. No SNES game is recompiled or playable yet: the SNES execution pipeline
(IR lowering → x64 JIT → differential tests → PPU/APU/DMA hardware model) is
the next Phase 9 step (`docs/SNES_ARCHITECTURE.md`, `docs/ROADMAP.md`).

## Implemented (`src/snes/cpu/`, `src/snes/bus.*`)

| File | Role |
|---|---|
| `snes/cpu/decoder.h/.cpp` | Full 256-opcode 65C816 decoder: mnemonic, addressing mode, operand bytes, M/X-dependent immediate lengths, relative displacements, approximate base cycles. Single source of truth for encodings. |
| `snes/cpu/disasm.h/.cpp` | Operand formatter used by `snesretrotool disasm` and reports. |
| `snes/cpu/state.h` | `SnesCpuState` (ABI field order with static asserts) and flag helpers (`C Z I D X M V N`, emulation mode forcing M/X, status-byte push rules). |
| `snes/cpu/interp.h/.cpp` | Reference interpreter: `snesCpuReset`, `snesCpuStep`, `snesCpuRun`, `snesCpuNmi`/`snesCpuIrq` (native and emulation vector tables, RTI/RTL/RTS, BRK/COP, WAI/STP). |
| `snes/cpu/analysis.h/.cpp` | Recursive-descent static analysis from the reset and interrupt/exception vectors with M/X width tracking (`REP`/`SEP`), block entries, indirect sites and issues. |
| `snes/bus.h/.cpp` | LoROM/HiROM memory map: ROM mirroring, 128 KiB WRAM (banks `$7E/$7F` and the `$0000-$1FFF` mirror), cartridge SRAM. PPU/APU/CPU/DMA register ranges (`$2000-$5FFF`) are placeholders (reads return 0, writes ignored) until the hardware model lands. |

Conventions follow the rest of the project: 65C816 code is decoded only through
`snes/cpu/decoder.*`; nothing is encoded into the Mega Drive `m68k` modules.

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
| P | 8-bit | Flags: `N V M X D I Z C` (bit 4 is the B bit in the pushed copy in emulation mode) |
| E | 1 | Emulation-mode flag (1 at reset; forces 8-bit A/X/Y and `S`/`D` rules) |

Reset enters **emulation mode** with `E=1`, `PBR=$00`, `DBR=$00`, `D=$0000`,
`S=$01FF`, `P=$34` (`I|M|X` set), `PC` = emulation reset vector (`$00FFFC`).
`XCE` exchanges carry and `E`: clearing `E` enters native mode (M/X remain
8-bit until `REP #$30`); setting `E` forces `M=X=1`, `S=$01xx` and `D` ignored.
`REP`/`SEP` cannot clear M/X while `E=1`.

## Addressing and semantics covered

- Implied, accumulator, immediate (byte / M-width / X-width), direct
  (`D`-relative, 16-bit wrap in bank 0), direct indexed X/Y, direct indirect
  `(dp)`/`(dp,X)`/`(dp),Y`, direct indirect long `[dp]`/`[dp],Y`, absolute,
  absolute indexed X/Y, absolute long, absolute long X, stack relative and
  `(d,S),Y`, relative 8/16-bit, block moves `MVN`/`MVP`.
  Multi-byte accesses wrap within the bank, as on hardware.
- Interrupts: native vectors at `$00FFE4` (COP), `$00FFE6` (BRK), `$00FFE8`
  (ABORT, reserved), `$00FFEA` (NMI), `$00FFEE` (IRQ); emulation vectors at
  `$00FFF4` (COP), `$00FFF8` (ABORT), `$00FFFA` (NMI), `$00FFFC` (RESET),
  `$00FFFE` (IRQ/BRK). Interrupts clear `D`, set `I`, set `PBR=0`; native
  pushes `PBR, PC, P`, emulation pushes `PC, P` with B set for BRK/COP and
  clear for hardware IRQ/NMI. `RTI` restores the matching frame.
- Binary and decimal (BCD) `ADC`/`SBC` in 8/16-bit, compares, `BIT` (immediate
  does not touch N/V), `TSB`/`TRB`, shifts/rotates, `XBA`, `XCE`, transfers,
  all stack operations (`PHA..PLY`, `PEA`, `PEI`, `PER`, `PHB/PLB`, `PHK`,
  `PHD/PLD`, `PHP/PLP`), `WAI`, `STP`, `WDM` (treated as a 2-byte NOP).
- Block move operand order: encoded bytes are destination bank then source
  bank; the disassembler prints the assembler form `MVN src,dst` (verified on
  Super Mario World's `54 7E 00` = `MVN $00,$7E` at $04:DC60).

### Known approximations (documented, not hidden)

- Cycle counts are approximate base cycles from the opcode map (no page-cross
  or direct-page-low penalties yet).
- Decimal `V` is undefined on hardware; the interpreter derives it from the
  binary intermediate so behaviour is deterministic. `N`/`Z` come from the
  decimal result, matching 65816 behaviour.
- `WDM` (reserved) is treated as a 2-byte NOP rather than raising an
  exception.
- Static analysis assumes 8-bit A/X/Y at vector entries and keeps the tracked
  width across `PLP`/`RTI`; runtime JIT discovery (planned) fills any gaps.
- Bus register area (`$2000-$5FFF`) is not modelled yet.

## Evidence today (`snestests`, 35 tests)

`tests/test_snes_cpu.cpp` covers the decoder (known opcodes, all 256 opcodes
decoded across all four M/X width combinations, disassembler formatting),
reset/emulation state, 8/16-bit loads/stores, direct-page/indirect/long
addressing, binary and BCD `ADC`/`SBC` flags, compares/BIT, branches and
loops, `JSR/RTS`, `JSL/RTL`, `XCE`/`REP`/`SEP`, `MVN`/`MVP`, NMI/IRQ/BRK/COP
stack frames and `RTI`, `WAI`/`STP`, synthetic static analysis, and a bounded
Super Mario World boot-slice smoke test plus static analysis of the real dump:

```
SMW analysis: 1368 instructions, 171 block entries, 1 indirect site, 0 issues (COMPLETE)
```

(`snesretrotool analyze "roms\Super Mario World (U) [!].smc"` reports the same;
the indirect site is at `$00:86F7`.) This is CPU-frontend evidence only — not
recompilation and not gameplay; the game list stays "Planned"
(`docs/SNES_GAMES.md`).

## Planned deliverables

1. IR lowering (`src/snes/recompiler/`): 65C816 → IR, sharing or mirroring the
   architecture-independent IR design, with the optimizer kept local and
   tested.
2. x64 native backend with `SnesCpuState` ABI, SNES `.snc` cache
   (`snesCacheKey` already carries platform + guest state + backend + version)
   and dynamic block discovery.
3. Differential JIT-versus-interpreter tests on real SNES frames — the gate
   for any SNES support claim.
4. Hardware model (PPU/APU/DMA/input/timing) and the `snesgame` host.
