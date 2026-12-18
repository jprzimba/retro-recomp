# SNES CPU: 65C816 (planned)

**Status: planned — not implemented.** The SNES console's CPU is the WDC
65C816 (a 16-bit extension of the 65C802/65C02). This document records the
architectural facts the future decoder, state layout and interpreter must
follow; none of it is executed by Retro Recomp today. The decoder, reference
interpreter and JIT-versus-interpreter tests must exist before any SNES game
is described as supported (`AGENTS.md` §5).

## Architectural state (planned `SnesCpuState`)

| Register | Width | Role |
|---|---|---|
| A | 8/16-bit | Accumulator; width selected by the `M` flag in `P` |
| X, Y | 8/16-bit | Index registers; width selected by the `X` flag in `P` |
| S | 16-bit | Stack pointer (grows down; emulation mode fixes the high byte to `$01`) |
| D | 16-bit | Direct-page base for zero-page/direct addressing |
| DBR | 8-bit | Data bank register (bits 16-23 of absolute addresses) |
| PBR | 8-bit | Program bank register (bits 16-23 of the PC; `$00` in bank 0) |
| PC | 16-bit | Program counter within the current bank |
| P | 8-bit | Flags: `N V M X D I Z C` (plus `B` in emulation mode) |
| E | 1 | Emulation-mode flag (1 at reset; forces 8-bit A/X/Y and `S` high byte `$01`) |

Native vs emulation mode: reset starts in **emulation mode** with `E=1`,
`PBR=$00`, `PC` = the emulation-mode reset vector from the header (`$007FFC`),
`S=$01FF` (high byte forced), interrupts disabled (`I=1`). `XCE` switches
between modes; `M`/`X` in `P` select 8- vs 16-bit A/X/Y in native mode.

## Addressing modes (decoder scope)

The decoder must cover the full 65C816 set: implied, immediate, direct
(`D`-relative), direct indexed (X/Y), absolute, absolute indexed (X/Y),
absolute long, absolute long indexed, indirect (`[dp]`, `(dp,X)`, `(abs,X)`,
`(abs),Y`), indirect long (`[abs]`), stack relative, stack relative indirect
(`[S],Y`), relative (8/16-bit), block move (`MVN`/`MVP`), and the
implied-width forms that depend on `M`/`X`. Effective addresses must honour
bank wrapping (`DBR`/`PBR`) and page-crossing rules exactly; `AGENTS.md` §5's
"decoder is the single source of truth" applies unchanged.

## Interrupts and vectors

The 65C816 has two vector tables: native-mode vectors at `$00FFE0-$00FFEF`
(BRK, COP, ABORT, NMI, RESET, IRQ) and emulation-mode vectors at
`$00FFF4-$00FFFF` (COP, ABORT, NMI, RESET, IRQ), all little-endian and only
reachable through the SNES memory map (LoROM/HiROM bank 0). The container
parses the emulation reset vector (`$007FFC`/`$00FFFC`) today; the remaining
vectors are decoder/analysis work.

## Planned deliverables

1. `src/snes/cpu/` — decoder, disassembler, `SnesCpuState`, reference
   interpreter, and IR lowering for the 65C816.
2. Decoder unit tests for every opcode/addressing-mode family, plus flag
   semantics tests for `M`/`X` width changes, decimal mode (`D`), and
   interrupt entry.
3. Differential JIT/interpreter tests on real SNES frames — the gate for any
   SNES support claim.

Nothing in this file is evidence of a working SNES CPU path; see
`docs/SNES_GAMES.md` for validation status.
