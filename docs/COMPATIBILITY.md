# Compatibility Report

This report records measured evidence, not aspirations.

## ROM

| Field | Value |
|---|---|
| File | `Shinobi III.bin` |
| Size | 1,048,576 bytes |
| SHA-256 | `b3673762af371c1e2a1c542fac9eaaa185df05cbe1af3934ec781c2627931c30` |
| System | SEGA GENESIS |
| Domestic title | THE SUPER SHINOBI 2 |
| International title | SHINOBI 3 RETURN OF THE NINJA MASTER |
| Serial | MK-1136 |
| Region | B |
| Header checksum | `DC04` |
| Computed checksum | `DC04` |
| Reset entry | `$000320` |
| Initial SP | `$00000000` |

The ROM file is copyrighted and is not distributed with the project.

## Static analysis

`mdtool analyze` on this image:

- 1,664 instructions
- 298 basic blocks
- 5,802 code bytes marked (0.55% of the image)
- 1 indirect jump site
- 0 unsupported instructions
- 0 truncated instructions
- Analysis status: **COMPLETE** (for the statically discoverable subset)

Top mnemonics: MOVE, Bcc, JSR, MOVEQ, LEA, RTS, TST, DBcc, BRA, NOP, BTST,
MOVEA, CMPI, ADD, SUBQ.

The low static coverage is expected: the reset stub and init code use computed
jumps (`JSR (A6)` at `$000508`, target loaded from work RAM) and many routines are
only reachable through runtime dispatch. The JIT discovers these at runtime; a
600-frame run compiles 695 distinct blocks (~139 KB of x64 code).

## Instruction support evidence

Implemented and exercised by decoding/analysis:

- MOVE/MOVEA/MOVEQ/MOVEM/MOVEP, MOVE SR/CCR/USP
- ADD/SUB/CMP/AND/OR/EOR with all EA forms used by the ROM
- ADDI/SUBI/ANDI/ORI/EORI/CMPI, ADDQ/SUBQ, ADDX/SUBX
- NEG/NEGX/NOT/CLR/TST/EXT/SWAP, MULU/MULS/DIVU/DIVS
- ABCD/SBCD/NBCD/TAS, bit operations
- all shift/rotate register/memory forms
- branches, DBcc, Scc, JSR/JMP/RTS/RTE/RTR, LINK/UNLK/PEA/LEA
- TRAP/STOP/CHK/EXG
- MOVE to CCR is used by the ROM at `$004000` and is implemented.

Unsupported on this core:

- CHK.L (68020)
- line-A and line-F traps
- 68020+ long branches, MOVEC, RTD
- 68020 full-format indexed extensions (accepted partially but not claimed)

No unsupported opcode was reported by static analysis of this ROM.

## Runtime observations

Using `mdtool boot` (headless, no D3D/WASAPI):

- The Z80 starts at `$0000` after reset release, executes the uploaded driver, and
  reaches normal driver code (SP `$1FF4`).
- VDP registers are programmed; display is enabled at times
  (`reg1` toggles `$54`/`$64`/`$24` during initialization).
- VRAM DMA, CRAM DMA and VSRAM commands are exercised.
- VRAM reaches tens of KB of uploaded data.
- CRAM receives palette entries (16 non-zero entries observed after the palette
  DMA path is reached).
- YM2612/PSG register writes occur from both the 68000 and Z80.

## Known compatibility blocker

After several frames the game executes the routine at `$00FDDC`:

```
FDE2  LEA $F534.W,A0
FDE6  MOVEQ #8,D7
FDE8  ORI.W #$8000,(A0)
FDEC  ADDQ.L #8,A0
FDEE  DBF D7,$FDE8
FDF2  MOVEM.L $00FF0000,#$FD3A
...
FE06  RTS
```

`MOVEM.L $00FF0000` loads registers (including A7) from RAM that is never written
by any code path found in the ROM; searches found only the two `MOVEM.L
$FF0000,...` loads and no matching save. The following `RTS` then pops PC
`$000000`, raising vector 4 and restarting the game at `$000320`. This is observed
repeatedly.

The ROM's HInt vector points to `$00FF0004`, where the boot code writes a
`JMP $0005B4` trampoline. That area therefore contains executable trampoline code,
not the register context this `MOVEM` consumes. The dispatcher at `$00FD9C`
increments `$00FF00F8` and takes the `$71` path in `$00FDDC`; this looks like a
sound/sequence command counter running past its valid range. The exact dependency
(probably on the sound driver acknowledging commands) is not yet resolved.

This has **not** been worked around. No code path is skipped and no success state is
hard-coded. Consequently the title screen has not been verified and the game
framebuffer remains black in normal runs.

## Graphics

- VDP plane and sprite rendering is implemented and unit-tested in isolation.
- The launcher's D3D11 path displays the 320×224 framebuffer at a paced 59.92 Hz.
- During Shinobi III runs, CRAM is initially zero, producing a black screen. This
  is consistent with the game rebooting before completing palette/scene setup.
- Shadow/highlight, interlace and exact FIFO timing are not implemented.

## Audio

- The Z80 driver is uploaded and executed.
- YM2612 and PSG produce samples, and WASAPI output is initialized.
- No reference recording comparison has been performed, so soundtrack accuracy is
  **not claimed**.
- YM timers/envelopes are simplified.

## Performance

- Headless emulation reaches roughly 450–900 frames/s on the test machine,
  depending on the phase and JIT warm-up.
- Presentation is paced to 59.92 Hz and measured at 59.8–60.0 FPS in the title bar.
- The current limitation is compatibility, not host throughput.

## Compatibility matrix

| Feature | Status |
|---|---|
| ROM header / reset | Verified |
| 68000 decoder on reachable code | Verified by analysis + tests |
| Native x64 execution | Verified (JIT vs. interpreter) |
| Recompilation cache | Verified |
| VDP register/VRAM/CRAM/VSRAM access | Implemented, partially observed in game |
| VDP DMA (68k→VRAM/CRAM/VSRAM, fill, copy) | Implemented, VRAM/CRAM/VSRAM exercised |
| VDP plane/sprite rendering | Implemented, isolated test passes |
| Z80 sound driver startup | Verified (PC/SP/cycles observed) |
| YM2612/PSG | Functional simplified, not validated |
| Controller input | Implemented (3/6-button; XInput and keyboard) |
| Title screen / gameplay | **Not reached** |
| 60 FPS presentation | Pacing implemented; content not yet valid |

## Next steps

1. Trace the exact call chain into `$00FDDC` and determine the intended meaning of
   the `$FF0000` context block.
2. Check the 68000 emulation against a trusted reference (e.g., a single-instruction
   differential harness against a documented implementation) for the instructions
   used by the loader (`MOVEM`, `ORI`, `ADDQ`, `DBF`, `CMPI`, `BHI`, `LEA`, `RTS`).
3. Compare the state of `$FF0000` at the first entry into `$00FDDC` with a reference
   emulator trace to see whether a missing write/read is responsible.
4. Once boot reaches the title screen, capture VRAM/CRAM/plane state and validate
   rendering, then move to input and audio validation.
