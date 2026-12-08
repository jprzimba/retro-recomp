# Compatibility Report

This report records measured evidence, not aspirations.

## ROM

| Field | Value |
|---|---|
| File | `Shinobi III.bin` |
| Size | 1,048,576 bytes |
| SHA-256 | `e0c50ed80fa1b75325344c2260a26841936d077e2ae1689c2522e3cc484739e3` |
| System | SEGA GENESIS |
| Domestic title | THE SUPER SHINOBI 2 |
| International title | SHINOBI 3 RETURN OF THE NINJA MASTER |
| Serial | MK-1136 |
| Region | U |
| Header checksum | `0C42` |
| Computed checksum | `0C42` |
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
3. **Horizontal scroll mode.** Register `$0B` bits 1-0 select full-screen
   (`00`), eight-line (`01`), per-8-line cell-row (`10`) or per-scanline (`11`)
   scrolling. The renderer decoded mode `10` as a per-tile-column table, which
   shifted individual name-table columns and produced sheared logos and dropped
   glyphs. It now indexes the scroll table by line (or by 8-line band) for the
   documented modes, and per-column VSRAM is applied when register `$0B` bit 2
   selects column vertical scrolling.
4. **DMA fill pattern.** Fill DMA replicates the last data-port byte into both
   halves of every word.
5. **Sprite attribute layout.** The sprite entry stores the tile index, palette,
   priority and H/V flip flags in the `+4` word; the `+6` word only holds the X
   coordinate. The renderer read the palette, priority and flips from `+6`, so
   multi-palette sprites (the title-screen kanji) rendered black and flipped
   sprites used the wrong tile. The flag word is now parsed correctly and sprite
   tiles are addressed column-major (vertical first).
6. **VDP priority ladder.** The compositor treated low-priority sprites as being
   in front of high-priority planes. The hardware order is backdrop, plane B low,
   plane A low, sprite low, plane B high, plane A high, sprite high; the renderer
   now encodes exactly that order.
7. **HV counter.** `readHV()` returned a constant horizontal value, so code that
   polls an H-counter bit to synchronise with the raster (the `OPTIONS` screen
   entry) spun forever. The H counter is now derived from the 68000 cycle position
   inside the scanline and the V counter follows the documented `EAh→E5h` wrap.
8. **VSRAM plane interleaving.** VSRAM words are interleaved per plane (`word 0 =
   plane A, word 1 = plane B`, or `column * 2 + plane` in 2-cell mode). The
   renderer used word 0 for both planes, so the plane B midground was scrolled
   off-screen and the forest trunks were missing. Both planes now read their own
   scroll words.
9. **YM2612 register map.** Frequency/algorithm/pan registers are banked per
   channel, and per-operator registers are stored in `S1, S3, S2, S4` order. The
   synth read them from bank 0 and in operator order, so channels were detuned,
   muted or modulated by the wrong operator. The register file is now banked and
   the operator offsets match the hardware.
10. **Z80 bank window.** The Z80 `$8000-$FFFF` window is controlled by the 9-bit
    shift register at `$A06000`/`$6000` and maps a 32 KB page of the 68k address
    space (`base + offset`, `base & 0xFF8000`). The emulator used an unrelated
    register at `$A13000` and shifted by 19, so sound-effect/sample data read
    through the window was wrong. The shift register and both programming paths
    are implemented, and the 68k Z80-RAM write mirror `$A02000-$A03FFF` is now
    writable.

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
  artwork.
- The title screen renders correctly: gold `SHINOBI` logo, `Return of the Ninja
  Master`, `PRESS START BUTTON`, the ninja portrait and `© 1993 SEGA`.
- The title menu (`GAME` / `OPTIONS`) and the `OPTIONS` page render correctly when
  driven with scripted controller input.
- The attract-mode gameplay renders correctly, including the window-plane HUD
  (`LIFE` bar, item counters, `pts`), the player, enemies and the water/sky scene.
- The Z80 driver starts at `$0000`, runs from Z80 RAM, and receives interrupts.
- VRAM, CRAM and VSRAM are written by both CPU and DMA.

Video output was compared against Kega Fusion 3.64 running the same ROM with the
country set to USA: the title screen, intro story screen and attract gameplay
match the reference renderer.

### Region/version register

The 68000 reads `$A10001` and stores bits in `$FF0021`. The header's region string
is `U` (USA/export). The model maps `J` to Japan (`$00`), `E` to Europe (`$40`) and
everything else to export (`$80`), which is the path that boots correctly for this
image. `MD_VERSION` overrides it for experiments.

## Remaining compatibility issues

- Interlace, VDP FIFO stalls and exact Z80/YM timing are not implemented.
- Audio output is generated but has not been compared with a reference recording.

## Graphics

- VDP plane and sprite rendering is implemented and unit-tested in isolation.
- The launcher's D3D11 path displays the 320×224 framebuffer at a paced 59.92 Hz.
- The viewport is derived from the actual swap-chain size every frame, so resizing
  and maximizing scale the picture. Presentation options: integer scaling, Wide
  screen (16:9), Fill window (stretch, no bars), anti-aliasing (Off, FXAA or
  FXAA with a linear pre-filter), bloom, CRT/LCD and CAS sharpening.
- FXAA is a post-process pass over an off-screen copy of the scaled scene at
  back-buffer resolution; the filter is skipped on flat areas so pixel art and
  text keep their shape.
- Bloom uses a half-resolution bright pass and a two-pass gaussian blur; CAS
  sharpening is contrast-adaptive and runs in the final composite. The CRT/LCD
  filter adds subtle scanlines, an RGB phosphor mask, barrel curvature and
  vignette.
- The per-line renderer parses the sprite list once per scanline and composites
  through per-line buffers. Sprite tiles are stored column-major (vertical first),
  the palette/priority/flip flags come from the tile-ID word, and the per-line
  limits (20/16 sprites, 320/256 pixels) are enforced.
- Recompilation packages `<projectRoot>/Release` with the standalone game host
  (ROM embedded in an `MDROM1` trailer), `settings.ini`, the native cache and
  `d3dcompiler_47.dll` when available. No `game.ini` is generated, and the
  generated executable runs without the external ROM or any metadata file.
  **Start Game** launches that executable, and a matching embedded hash/cache
  re-enables Play after restarting the launcher without recompiling.
- Plane A, plane B, window, all four hscroll modes, per-column vertical scroll and
  the A/B-interleaved VSRAM are implemented; the forest stage now renders the
  midground trunks that were previously scrolled off-screen.
- Shadow/highlight mode is implemented, including sprite colour `3Eh`/`3Fh`
  operator pixels (`3Eh` highlights, `3Fh` shadows, and shadow over shadow does
  not darken twice) and low-priority tile/backdrop dimming; the `OPTIONS` screen
  now matches the Fusion layout instead of showing bright operator-pixel blocks.
- Title screen, intro story screens and attract-mode gameplay render correctly and
  match Kega Fusion 3.64 (USA country) frame-for-frame in structure.
- Interlace and exact FIFO timing are not implemented.

## Audio

- The Z80 driver is uploaded and executed.
- YM2612 has the real banked operator register layout (bank 0 for channels 1-3,
  bank 1 for channels 4-6), correct key-on channel mapping, the eight FM
  algorithm connections with operator feedback, per-operator total-level/envelope
  synthesis, pan and DAC channel 6.
- YM pitch is generated directly at 44.1 kHz; a 440 Hz test tone is checked by
  `test_audio.cpp`.
- A soft-knee limiter keeps loud passages below full scale instead
  of hard clipping; note retriggers keep the operator phase/envelope so they do
  not click, and DAC writes are captured per line instead of collapsing to the
  last value.
- PSG uses the SN76489 latch format and correct per-sample pitch timing.
- The launcher exposes master, music and effects volume. Music scales FM channels
  1-4; effects scales FM channels 5-6, the DAC and the PSG (the Shinobi III driver
  adds its effect key-ons on the last two FM channels).
- WASAPI shared-mode output starts at 44.1 kHz and the mixer is drained without
  underruns (`audio_dropped=0`).
- `MD_AUDIO_PROBE=1` reports non-zero peak/RMS on the story, title and attract
  scenes.
- No reference recording comparison has been performed, so soundtrack accuracy is
  **not claimed**; envelopes, LFO and the internal DAC/filter response are
  simplified.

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
| Interactive play / menus | Validated with scripted Start/D-pad input (`GAME`/`OPTIONS`) |
| 60 FPS presentation | Pacing implemented and measured |

## Next steps

1. Drive a full in-game stage with scripted controller input and verify collision,
   scrolling and the game-over/continue flow.
2. Validate audio against a reference recording once timing is closer.
3. Implement interlace for full visual accuracy.
