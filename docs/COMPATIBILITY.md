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

The ROM file is copyrighted and is not distributed with the project. The initial
stack pointer in the vector table is zero; the boot stub sets up its own stack and
the game later installs `$FFFFxxxx` stack pointers.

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
16,000-frame run compiles about 2,000 distinct blocks (~400 KB of x64 code).

## Instruction support evidence

Implemented and exercised by decoding/analysis and by the running game:

- MOVE/MOVEA/MOVEQ/MOVEM/MOVEP, MOVE SR/CCR/USP
- ADD/SUB/CMP/AND/OR/EOR with all EA forms used by the ROM
- ADDA/SUBA/CMPA in word and long forms
- ADDI/SUBI/ANDI/ORI/EORI/CMPI, ADDQ/SUBQ, ADDX/SUBX
- NEG/NEGX/NOT/CLR/TST/EXT/SWAP, MULU/MULS/DIVU/DIVS
- ABCD/SBCD/NBCD/TAS, bit operations (static and register-indexed)
- all shift/rotate register/memory forms
- branches, DBcc, Scc, JSR/JMP/RTS/RTE/RTR, LINK/UNLK/PEA/LEA
- TRAP/STOP/CHK/EXG
- ORI/ANDI/EORI to CCR and SR (used by the asset decompressor)
- MOVE to CCR is used by the ROM at `$004000` and is implemented.

Unsupported on this core:

- CHK.L (68020)
- line-A and line-F traps
- 68020+ long branches, MOVEC, RTD
- 68020 full-format indexed extensions (accepted partially but not claimed)

No unsupported opcode was reported by static analysis of this ROM, and a runtime
scan of every executed instruction site found no undecodable instruction.

## Decoder defects found and fixed

The initial presentation problems were instruction-decoding bugs, not rendering.

1. **MOVEM extension-word order.** The 68000 places the register-list mask before
   the effective-address extension words (`4C F9 00 FF 00 00 FD 3A` is
   `MOVEM.L $0000FD3A,D0-D7`). The decoder read them in the opposite order, so
   `$00FDF2` loaded garbage into D0-D7/A2-A7, destroyed A7 and made `RTS` restart
   the machine. Capstone 5.0 was used as an independent reference.
2. **Dynamic bit operations.** `BTST/BCHG/BCLR/BSET Dn,<ea>` only matched when the
   bit index register was D0; every other index register was undecodable and
   raised a spurious vector 4 (`BTST D3,D6` at `$0096BA`).
3. **ADDX/SUBX/CMPM overlapped with ADDA/SUBA/CMPA.L.** The opcode masks ignored
   the `opmode` field, so `ADDA.L A6,A0` (`$D1CE`) executed as `ADDX.L -(A6),-(A0)`,
   which wrote through a predecremented address and corrupted RAM. The same
   collision existed for `SUBA.L` and `CMPA.L`. The VDP DMA queue routine at
   `$002B9A` uses these, so the corruption surfaced as a bogus `RTS` to `$00045A`
   followed by a full RAM clear.
4. **ORI/ANDI/EORI to SR/CCR** decoded but were not lowered to IR, so the
   decompressor at `$001D44` aborted with an illegal-instruction exception.
5. **Code in work RAM.** The game writes a `JMP $0005B4` trampoline to `$FF0004`
   and executes it. The JIT could only compile from ROM. It now decodes code from
   the 64 KB work-RAM window (using a memory base so absolute targets stay
   correct) and retranslates a RAM block when its bytes change.

`kRecompilerCacheVersion` was bumped for each semantic change.

## Hardware defects found and fixed

1. **VDP DMA source address.** The DMA source registers hold `A1-A23` (a word
   address); the byte address is the register value shifted left by one. The
   emulator used the register value directly, so palette uploads read from the
   wrong RAM offset and CRAM stayed black. Palette DMAs are now correct and a full
   64-entry palette is loaded.
2. **VSRAM size.** The VDP has 64 vertical-scroll words; the model only had 40, so
   entries 40-63 read as zero.
3. **Horizontal scroll mode.** Register `$0B` bits 1-0 select full-screen,
   eight-line, per-tile or per-line scrolling. The renderer tested bit 3 (the
   external-interrupt enable) and always used the eight-line table.
4. **DMA fill pattern.** Fill DMA replicates the last data-port byte into both
   halves of every word.

## Optimizer defect found and fixed (root cause of the garbled artwork)

The VDP, CPU and DMA were all faithful; the corrupted pictures came from the IR
optimizer. Its constant tracker did not treat shifts/rotates as writing their
destination register, so after `MOVEQ #1,D2` it still believed `D2 == 1` across
`LSL.W D1,D2`. The following `SUBQ.W #1,D2` was therefore folded into `MOVE #0,D2`,
destroying the LZ mask used by the tile decompressor at `$003F8A`. Every tile
decompressed past that point used a zero mask and produced noise.

The fix invalidates the tracker for shifts/rotates, bit-modify operations, `Scc`,
`MOVE from SR/CCR`, `EXG`, and register-loading `MOVEM`/`MOVEP`. The optimizer now
emits `SUBQ #1,D2` correctly and the decompressor output matches an independent
Python simulation. `kRecompilerCacheVersion` is 11.

A regression test (`ir_constant_fold_must_not_cross_shifts`) executes
`MOVEQ #1,D2 ; LSL.W D1,D2 ; SUBQ.W #1,D2` and requires `D2 == (1<<D1)-1`.

## Runtime observations

Using `mdtool boot` (headless, no D3D/WASAPI), at 40,000 frames (about 11 minutes
of emulated time) the machine no longer resets:

- Work RAM holds a live game state; `$FF0022` (the main-loop tick) reaches `$9BDD`
  and keeps counting.
- CRAM holds a full palette (49+ non-zero entries).
- The intro story screens render with legible text over the night-forest/moon
  artwork. This dump is the Brazilian release, so the text is Portuguese.
- The title screen renders correctly: gold `SHINOBI` logo, `Return of the Ninja
  Master`, `PRESSIONE START`, the ninja portrait and `1993 SEGA`.
- The attract-mode gameplay renders correctly, including the window-plane HUD
  (`LIFE` bar, item counters, `pts`) and the water/sky scene.
- The Z80 driver starts at `$0000`, runs from Z80 RAM, and receives interrupts.
- VRAM, CRAM and VSRAM are written by both CPU and DMA.

Video output was compared against Kega Fusion 3.64 running the same ROM with the
country set to USA: the title screen, intro story screen and attract gameplay
match the reference renderer.

### Region/version register

The 68000 reads `$A10001` and stores bits in `$FF0021`. The header's region string
is `B` (Brazil). The model maps `J` to Japan (`$00`), `E` to Europe (`$40`) and
everything else to export (`$80`), which is the path that boots correctly for this
image. `MD_VERSION` overrides it for experiments.

## Remaining compatibility issues

- Controller input and title-menu interaction are implemented but not yet
  validated interactively.
- Shadow/highlight, interlace, per-line sprite limits, VDP FIFO stalls and exact
  Z80/YM timing are not implemented.
- Audio output is generated but has not been compared with a reference recording.

## Graphics

- VDP plane and sprite rendering is implemented and unit-tested in isolation.
- The launcher's D3D11 path displays the 320×224 framebuffer at a paced 59.92 Hz.
- The per-line renderer parses the sprite list once per scanline and composites
  through per-line buffers. Sprite tiles are consecutive (`+1` per tile).
- Plane A, plane B, window, all four hscroll modes and VSRAM are implemented.
- Title screen, intro story screens and attract-mode gameplay render correctly and
  match Kega Fusion 3.64 (USA country) frame-for-frame in structure.
- Shadow/highlight, interlace and exact FIFO timing are not implemented.

## Audio

- The Z80 driver is uploaded and executed.
- YM2612 and PSG produce samples, and WASAPI output is initialized.
- No reference recording comparison has been performed, so soundtrack accuracy is
  **not claimed**.
- YM timers/envelopes are simplified.

## Performance

- CPU-only headless runs reach ~1,700 frames/s (`MD_NO_RENDER=1`).
- Headless runs with full per-line VDP rendering reach ~240-500 frames/s depending
  on the scene.
- Presentation is paced to 59.92 Hz and measured at 59.8-60.0 FPS in the title bar.
- The current limitation is compatibility coverage, not host throughput.

## Compatibility matrix

| Feature | Status |
|---|---|
| ROM header / reset | Verified |
| 68000 decoder on executed code | Verified against Capstone 5.0 (0 mnemonic/length differences) |
| Native x64 execution | Verified (JIT vs. interpreter, no divergence) |
| Code execution from work RAM | Implemented and exercised (`$FF0004` trampoline) |
| Recompilation cache | Verified; RAM blocks are not persisted |
| VDP register/VRAM/CRAM/VSRAM access | Implemented and exercised |
| VDP DMA (68k→VRAM/CRAM/VSRAM, fill, copy) | Implemented and exercised |
| VDP plane/sprite/window rendering | Implemented; matches Fusion reference |
| Compressed artwork and tilemaps | **Fixed** (optimizer constant-fold bug) |
| Z80 sound driver startup | Verified (PC/SP/cycles observed) |
| YM2612/PSG | Functional simplified, not validated |
| Controller input | Implemented (3/6-button; XInput and keyboard) |
| Intro/title screens | Reached, stable and rendered correctly |
| Attract-mode gameplay | Renders correctly (HUD + stage) |
| Interactive play / menus | Implemented, not yet scripted/tested |
| 60 FPS presentation | Pacing implemented and measured |

## Next steps

1. Drive the title menu with scripted controller input (Start, directions) to reach
   interactive gameplay and verify input handling.
2. Validate sprite rendering corner cases (multi-tile, flips, link chain, per-line
   limit) on scenes with known artwork.
3. Validate audio against a reference recording once timing is closer.
4. Implement shadow/highlight and interlace for full visual accuracy.
