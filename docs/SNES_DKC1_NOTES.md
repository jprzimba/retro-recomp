# Donkey Kong Country (U) (V1.2) — SNES validation notes

**Status: experimental / Planned (not supported).** This document records the
conversion, reference comparisons, controls, audio and fixes for the North
American Donkey Kong Country V1.2 dump. It does not claim SNES platform
support; the title remains planned until the full compatibility evidence
standard in `AGENTS.md` §8 is met.

## ROM and pipeline

- File: user-supplied `Donkey Kong Country (U) (V1.2) [!].smc` (never
  modified or committed).
- Size: 4,194,304 bytes (4 MiB), raw HiROM (FastROM) image, header offset
  `$00FFC0`.
- SHA-256:
  `6ca36d9b6ce9a4302b1b7a531323c3578a664aaba1307b2157ab9838f0920522`.
- Header: title `DONKEY KONG COUNTRY`, map mode HiROM/FastROM, cartridge type
  `$02` (ROM+RAM+battery), ROM size code `$0C` (4 MiB), SRAM code `$01`
  (2 KiB), region `$01` (USA), developer `$33`, version `$02`, native reset
  `$4F44`, emulation reset `$8000`. Checksum stored `2BCC` (complement
  `D433`, pair OK), computed `2BCB` (mismatch warning; container validation
  is still VALID).
- Static 65C816 analysis: **COMPLETE**, 799 instructions, 109 block entries,
  1 indirect site (`$80:A98B`), 0 issues.
- Recompile (65C816 frontend, native x64 JIT, `.snc` cache version 3):
  218 blocks precompiled, 24,338 native bytes, 0 failures; conversion with an
  existing cache reports 218 cache hits. The packaged build is
  `ReleaseSNES/Donkey Kong Country (U) (V1.2) [!].exe` (4,863,568 bytes,
  embedded `SNESROM1` ROM + `.snc` cache). Packaged `--headless 3100` exits 0
  (`nonblack=10277`, `jit_failures=0`, `audio_frames=2,285,094`).

## Reference

Snes9x 1.63 is the reference: the official libretro core (`1.63 af870e0`)
driven headlessly through `build/val_snes/s9x_headless.py`, with no GUI window
or desktop input, RGB565 output and 32,040 Hz stereo WAV capture.
Because the two emulators reach input-driven scenes with a small frame-phase
offset (our 5,900-frame scene aligns to Snes9x frame 5,907; our 6,800-frame
scene aligns to Snes9x 6,805/6,807), aligned frames are compared at the best
matching Snes9x frame. Static title/map frames align directly.

## Input script and first playable scene

Exact script:

```
2450:5:0x1000,2950:5:0x0080,3600:5:0x0080,4700:5:0x0080,5250:5:0x0080
```

- `0x1000` is Start, held 5 frames: advances from the title/attract sequence
  to the Nintendo copyright screen and the "Select a Game" file menu.
- `0x0080` is A, held 5 frames: selects file slot 1, then "One player",
  enters the Kongo Jungle overworld map, selects "Jungle Hijinxs" (level
  preview map) and finally enters the level's first playable scene.
- Reached scenes verified by captures: Nintendo/Rare/Cranky intro sequence,
  the DKC title screen, the three-slot file select, One player menu, Kongo
  Jungle world map, and Jungle Hijinxs gameplay (DK, Diddy, bananas, HUD and
  parallax background all rendered).

## Snes9x 1.63 comparisons

- Title screen at frame 2400: **0 pixels > 16**, **0 pixels > 4**, max delta
  2, mean absolute delta 0.689 (RGB565 rounding only).
- Kongo Jungle map at frame 4900: **0 pixels > 16**, **0 pixels > 4**, max
  delta 2, mean absolute delta 1.097.
- Jungle Hijinxs level at frame 5900 (aligned Snes9x frame 5907):
  **0 pixels > 16**, **0 pixels > 4**, max delta 4, mean absolute delta
  1.014.
- Stable Jungle Hijinxs scene at frame 6800 (aligned Snes9x frame
  6805/6807): **0 pixels > 16**, **0 pixels > 4**, max delta 4, mean
  absolute delta 1.012. The delta-4 pixels are green-channel values under
  DKC's BG2 subtract-half colour math: Snes9x performs the math on expanded
  8-bit channels while this core performs 5-bit hardware math, a half-step
  rounding difference (0 pixels differ by more than 4).
- VRAM at the aligned stable scene (ours frame 6800 vs Snes9x frame 6805):
  **0 differing bytes** of 65,536.
- WRAM at the same aligned point: 45 differing bytes of 131,072, confined to
  small timing/animation variables (frame-phase offset), with the BG2 map
  buffer and VRAM identical.

## Controls

Tested in Jungle Hijinxs after the script above (same-frame baseline vs
held-input diffs in our emulator):

- Hold Right (`0x0100`) from frame 6900 for 120 frames, compared at frame
  7000: **45,980 pixels > 16** versus the no-input baseline (full-screen
  camera scroll; DK runs right and collects 3 bananas, HUD updates). At the
  aligned Snes9x frame 6998 the same script differs by only 95 pixels > 16
  (mean delta 1.655), confined to moving-sprite/animation phase.
- Press B (`0x8000`, jump) for 5 frames at frame 6900, compared at frame
  6925: **1,813 pixels > 16** (bbox x54..89, y34..161), showing DK airborne
  above the starting position; the baseline remains standing on the ground.
- Menu navigation with Start and A works through all screens listed above.

## Audio

7,600-frame run with the same input script (126.5 s):

- Ours (JIT): 44.1 kHz stereo (resampled from 32 kHz S-DSP), peak 17,950,
  RMS 2,119.87, non-zero samples 92.21%, dropped 0; SPC700 uploaded 40
  bytes at entry `$04B8` and the sound driver runs through intro, title,
  menus and gameplay.
- Snes9x 1.63: 32.04 kHz stereo, 126.49 s, peak 17,853, RMS 2,121.18,
  non-zero samples 92.0%.
- RMS ratio (ours / Snes9x) = **0.999**; no silence/dropout or hard clipping.
  Host resampler/pipeline timing (our 44.1 kHz capture is ~0.4% longer for
  the same 7,600 frames) and waveform-level accuracy remain open, as
  documented in `docs/SNES_AUDIO.md`.

## Defects found and fixed

### 1. OAM byte-address model and VBlank OAMADDR reload

DKC writes OAMADDL/H (reload value 0) once at boot and issues a 544-byte OAM
DMA every VBlank without rewriting the address register. Hardware models OAM
as a 10-bit byte address whose even/odd writes latch/commit words below
`$200`, write the mirrored high-table bytes directly at `$200-$21F`, and
reload the internal address from the 9-bit OAMADDL/H reload value at the
start of VBlank (and when leaving forced blank during that first VBlank
line). The old word-index model never reloaded, so after the first frame
every OAM DMA stuck in the high-table alias, leaving the main 512-byte table
stale: DK, Diddy and bananas were missing and stale sprites rendered.
Fix: `src/core/snes/ppu.{h,cpp}` (`reloadOamAddress`, `writeOam`, `readOam`,
`setVBlank`, INIDISP forced-blank release). Regression test:
`snes_ppu_oam_byte_address_and_vblank_reload` in `tests/test_snes_ppu.cpp`.

### 2. Subtract-half colour math wrapped negative channels

DKC enables subtract-half colour math on BG2 with fixed colour `4/4/4`.
Channels whose 5-bit value is below 4 produced negative intermediates; the
old code right-shifted the negative int and packed it into the 15-bit BGR
word, turning dark BG2 tree foliage into white/blue pixels. The fix clamps
each channel to 0 before the half divide (`std::max(0, rr) >> 1`) in
`src/core/snes/ppu.cpp`. Regression test:
`snes_ppu_subtract_half_clamps_negative_channels`.

### 3. Missing VRAM read-prefetch semantics (`$2139`/`$213A`)

DKC copies the BG2 tilemap with a dummy 16-bit `LDA $2139` followed by a
16-bit read/store loop (routine at `$B9:9444`: `LDA $2139` /
`STA $7E2000,X`). Hardware returns the prefetch register, prefetches the word
at the current address before incrementing on the high-byte read, and
re-prefetches on `$2116/$2117` writes. The old direct-indexed read advanced
the address on the dummy read without re-prefetching, so the entire copied
tilemap was shifted by one word (8 pixels), visibly shifting the BG2
background trees. The fix adds the 16-bit prefetch buffer, updates it on
`$2116/$2117` writes and before each address increment in `readVram`, and
returns its bytes from `$2139/$213A` (`src/core/snes/ppu.{h,cpp}`). Regression
test: `snes_ppu_vram_read_prefetch_matches_hardware_sequence`.

## Verification after fixes

- `snestests`: **81 tests passed** at this title's validation (84 on the
  combined batch branch; includes the three new PPU regressions added here).
- `retrotests`: all tests passed.
- `ctest -C Release --output-on-failure`: 2/2 passed.
- `snesretrotool analyze`: COMPLETE (799 instructions, 109 block entries,
  1 indirect, 0 issues).
- `snesretrotool convert`: OK (218 blocks, 0 failed; reconversion 218 cache
  hits), `ReleaseSNES/Donkey Kong Country (U) (V1.2) [!].exe` ready.
- Packaged `--headless 3100`: exit 0, `jit_failures=0`.
- JIT vs reference interpreter at frame 6800 (baseline script): framebuffer
  pixel-identical (0 differing pixels, max delta 0).
- Aligned Snes9x comparisons above; VRAM identical at the stable scene.

## Known open points

- Donkey Kong Country remains **Planned / experimental**; the SNES platform
  is not supported. Only the first playable scene/level, menus, controls and
  audio probe are documented here, not a full playthrough or boss/level
  completion.
- Input-driven scenes show a small frame-phase offset (~5-7 frames) versus
  Snes9x; static/aligned captures match, and dynamic sprite animation frames
  can differ by that phase.
- Green-channel subtract-half math differs by at most 4 from Snes9x's
  RGB565/8-bit math rounding (0 pixels > 4); modes 2-6 completeness, mosaic,
  dot-level mid-frame timing, audio resampler/waveform validation and the
  Super Metroid top-strip defect remain outside this title's validated path.
- The dump's stored header checksum (`2BCC`) differs by 1 from the computed
  sum (`2BCB`); validation accepts it as a warning (`VALID`). `snesgame`
  reports the title under the generic `Unknown` SNES game id (no DKC game-id
  registration was added).
