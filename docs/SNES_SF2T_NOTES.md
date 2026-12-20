# Street Fighter II Turbo - Hyper Fighting (U) — SNES validation notes

**Status: experimental / Planned (not supported).** This document records the
conversion, headless comparison and fixes for the USA dump
`Street Fighter II Turbo - Hyper Fighting (U) [!].smc`. It does not claim SNES
platform support; every SNES title remains planned/experimental under
`AGENTS.md` §8 and `docs/SNES.md`.

## ROM and pipeline

- File: `roms/Street Fighter II Turbo - Hyper Fighting (U) [!].smc`
  (user-supplied ROM data, never modified or committed).
- Size: 2,621,440 bytes (2.5 MiB, no copier header), HiROM (FastROM), header at
  `$00FFC0`.
- SHA-256:
  `3e487f8ba48c0b5e31744e3281d6bce375089db6075c8eb3d9a929376b817381`.
- Header: title `Street Fighter2 Turbo`, cartridge type `$00` (ROM only),
  ROM size code `$0C` (declared 4 MiB, image is the 2.5 MiB dump), SRAM code
  `$00` (0 bytes), region `$01` (USA), developer `$08`, version `$00`,
  checksum stored `119A` (complement `EE65`, pair OK) vs computed `B9D1`
  (mismatch warning because the header declares a larger power-of-two size
  than the image), native reset `$EE5C`, emulation reset `$FFA0`.
  Validation: **VALID**.
- Static 65C816 analysis: **COMPLETE**, 444 instructions, 52 block entries,
  910 code bytes, 2 indirect sites (`$C0:0507`, `$C0:03FA`), 0 issues.
- Recompile (`.snc` cache version 3): 104 blocks precompiled, 14,052 native
  bytes, 0 failures; reconversion reports 104 cache hits, 0 failed. Cache:
  `snes_cache/snes-cpu65c816-v1-x64-v3-3e487f8ba48c0b5e31744e3281d6bce375089db6075c8eb3d9a929376b817381.snc`.
- Packaged build: `ReleaseSNES/Street Fighter II Turbo - Hyper Fighting (U) [!].exe`
  (3,306,576 bytes, embedded `SNESROM1` ROM + `.snc` cache). Packaged
  `--headless 4500` exits 0; `game.log` records `Native cache loaded: 104
  blocks` and `Headless run: frames=4500 nonblack=27511 jit_failures=0
  audio_frames=3312608`.

## Input script and first fight

```
1500:5:0x1000,1800:5:0x1000,2100:5:0x1000,2500:5:0x0080
```

- `1500:5:0x1000` Start: title → mode menu (`TURBO ***` default selected).
- `1800:5:0x1000` Start: confirms TURBO → `GAME START / V.S. BATTLE`.
- `2100:5:0x1000` Start: GAME START → `PLAYER SELECT` (Ryu default).
- `2500:5:0x0080` A: confirms Ryu; the CPU opponent is drawn and the VS
  screen appears at frame 2800; the stage fades in around 3050 and the fight
  with `FIGHT` / `BATTLE 01` and timer 99 is playable from frame 3200.

The reference is the official Snes9x 1.63 libretro core (`1.63 af870e0`)
driven headlessly (`build/val_snes/s9x_headless.py` / local wrapper), using
RGB565 output. Snes9x fills WRAM with `0x55` at load while our core zeroes
WRAM; Street Fighter II Turbo derives its 1P opponent draw from uninitialized
RAM, so stock Snes9x selects Zangief on this script while ours selects
Dhalsim. Zeroing Snes9x's WRAM after load (matching our zero-initialized
convention) makes Snes9x select the same Dhalsim fight and produces the
aligned comparisons below. This is an emulator RAM-initialisation convention
difference, not game-state hard-coding.

## Defects found and fixed

### 1. HDMA channels enabled mid-frame by an H/V-IRQ handler stayed inactive

`SnesMachine::prepareHdmaLineStates` snapshotted `frameBaseHdmaen_` and
initialized each `Channel` only when its bit was already set at frame start.
Street Fighter II Turbo's raster IRQ handler sets up DMA channels 1–5 and
writes `$420C` during the visible frame (after the V=21 split; the game
programs VTIME/H and uses `$4200=$B1`) to scroll the stage backdrop for the
playfield, and disables HDMA again at the bottom letterbox split. Because
HDMAEN was 0 at frame start, all channels had `active=false` and the per-row
`$420C` enable write only updated the local mask: no transfers ever ran, so
the palace panorama stayed at scroll 0 (left wall/elephant crop) instead of
the centered stage, and the per-line scroll effect was missing entirely.

Fix (`src/core/snes/machine.cpp`, `prepareHdmaLineStates`): lazily initialize or
restart a channel from the current `$43xx` register image whenever `$420C`
turns its bit on during the per-row replay, and mark it inactive when turned
off (HDMAEN is 0 at frame start for this title). DMA register writes made by
the IRQ handler are already replayed by cycle before each row's channel
transfers.

Regression test (`tests/test_snes_ppu.cpp`):
`snes_machine_hdma_enabled_mid_frame_by_irq_activates_channel` — synthetic
V-IRQ handler enables HDMA ch0 during line 112; rows before the split must
stay red (TM=0) and rows after must show BG1 blue (TM=1).

### 2. Mid-frame CPU PPU writes replayed one scanline late

`prepareHdmaLineStates`' `rowEndCycle(y)` used the end of PPU line
`V=y` (`(y+1)*lineCycles`). Output row `y` samples PPU line `V=y+1`, and a
scanline is effectively sampled before its HBlank: a PPU register write
before HBlank updates the current scanline while a write during HBlank
(dots ~274–340) takes effect on the next scanline. Street Fighter II Turbo
toggles INIDISP (`$2100`) every frame to letterbox the playfield: display
enable at V=23 dot ~3 and disable at V=215 dot ~283. With the old cutoff the
enable landed on output row 23 instead of row 22 and the disable land on row
214 instead of 215, producing a one-row black-border mismatch against Snes9x
on the character-select and battle screens.

Fix (`src/core/snes/machine.cpp`, `rowEndCycle`): cut each row at its HBlank start
(dot 274 of V=y+1). Both top and bottom letterbox boundaries now match
Snes9x.

Regression coverage (`tests/test_snes_ppu.cpp`): the existing
`snes_machine_cpu_register_write_replays_on_scanline` test now checks the
exact boundary (V=112 IRQ handler write must land on row 111, with row 110
still old state).

The generated 65C816 code ABI and `.snc` cache format are unchanged
(`kSnesCacheVersion` stays 3); only machine PPU/HDMA replay state changed.

## Comparison against Snes9x 1.63 (headless, zero-WRAM aligned)

Using the canonical script above and Snes9x with WRAM zeroed after load:

- **Static/menu screens:**
  - frame 1800 (difficulty menu): **0 px >4**, max channel delta **2**,
    mean 0.669 (RGB565 rounding);
  - frame 2500 (`PLAYER SELECT`): **0 px >4**, max delta **2**, mean 0.399;
  - frame 2700 (character confirmed): **0 px >4**, max delta **2**, mean 0.402;
  - frame 3050 (VS/transition): **0 px >4**, max delta **0**, pixel-identical;
  - frame 2600: 381 px >4 in the top-right `PRESS START` blink region
    (x=116..231, y=23..84) — prompt blink animation phase;
  - frames 2800/3000/3100: 12,243 / 48,652 / 37,462 px >4 with low max deltas
    (17/25/99) — palette fade-in animation phase, no tile/sprite corruption.
- **First fight frame 3200:** full-frame 5,033 px >4 are **all** inside the
  side animated background elephant sprite regions (rows 64..191,
  x<96 or x>=160). Outside those regions (HUD, timer, life bars, `FIGHT` /
  `BATTLE 01` text, palace panorama, carpet, floor, curtains and both
  fighters) there are **0 px >4**, max channel delta **2** (RGB565 rounding),
  mean 8.713 full-frame / 0.0 outside. The HDMA fix restored the centered
  panorama and scroll; the residual is the elephants' OBJ animation phase
  (our frame-3200 elephant pose matches Snes9x around frame 3163–3164;
  OAM entries 11–58 and their dynamic OBJ tiles differ).
- **VRAM/WRAM at frame 3200:** VRAM differs by 1,334 bytes: 1 byte at
  `$2EDD`, 192 bytes in the BG2 tilemap (`$8000` and `$8800` halves,
  animated background updates) and 1,141 bytes in dynamic OBJ tile data
  `$E000-$E9FF` (elephant animation tiles). Static palace/character CHR and
  `$7000` foreground tilemap are identical. OAM (544 bytes) differs in 125
  bytes, all in elephant sprite entries 11–58; our OAM matches our WRAM
  shadow at `$1320`. WRAM differs in 297 bytes (game animation/OAM-shadow
  state and counters).
- **After 3250:** dynamic player/opponent poses, AI, camera/scroll (0–1 px
  background shift following player midpoint) and elephant animation phase
  drift from Snes9x because of the known approximate CPU/RNG timing; whole
  frame pixel diffs grow, but visual inspection shows clean tiles, layers,
  sprites, HUD, palette fades and no missing/corrupted graphics across fight
  frames 3250–4000.
- **JIT vs reference interpreter (frame 3400, canonical script):** 56,832 of
  57,344 pixels identical; the only 512 differing pixels are the full rows
  21 and 214 (top/bottom letterbox boundary) from a one-scanline interpreter
  vs JIT cycle-phase difference at the HBlank cutoff (JIT matches Snes9x on
  those rows); WRAM differs in 21 bytes. JIT reports 2,623 blocks, 0 compile
  failures.

## Controls

Canonical script plus a 10-frame tap at frame 3300 (`...,3300:10:<mask>`),
sampled at frame 3320; baseline vs input diffs:

| Input | Pad mask | Ours px >4 (player box x20..110,y100..205) | Snes9x px >4 |
|---|---|---|---|
| Right | `0x0100` | 30,974 (5,446) — moves forward, camera/AI follow | 32,781 |
| Left | `0x0200` | 31,703 (5,418) — moves back | 32,380 |
| Up | `0x0800` | 33,072 (7,733) — jumps | 33,162 |
| Down | `0x0400` | 1,109 (1,109) — crouches, bbox x32..68 y115..178 | 1,251 |
| A | `0x0080` | 3,644 (2,602) — high kick | 1,972 |
| B | `0x8000` | 1,408 (1,408) — kick, bbox x34..71 y116..194 | 1,408 |
| X | `0x0040` | 1,251 (1,251) — attack, bbox x33..66 y116..194 | 1,251 |
| Y | `0x4000` | 0 — unused at this sample in both engines | 0 |

Movement/jump change the whole screen because the opponent AI, camera and
animated background react; the localized player-box diffs confirm the sprite
pose/position response. Snes9x shows the same response classes for every
mask.

## Audio

4,500-frame headless WAV with the canonical script (Snes9x zero-WRAM aligned):

- Ours: 44.1 kHz stereo, 3,313,081 frames (75.127 s), peak 9,988, RMS
  1,145.82, non-zero sample frames 91.10%, clipped 0, dropped 0; tool DSP
  log `dspSamples=2404050 peak=9988 rms=1145.82 nonzero=3018272 dropped=0`.
- Snes9x 1.63: 32,040 Hz stereo, 2,398,973 frames (74.874 s), peak 11,805,
  RMS 1,124.33, non-zero frames 88.29%, clipped 0.
- RMS ratio ours/Snes9x = **1.0191**, peak ratio 0.8461. Audio is active
  through boot/menus/fight with no silence, dropouts or clipping; waveform
  phase/resampler (44.1 kHz vs 32.04 kHz) and exact pipeline timing remain
  open as documented in `docs/SNES_AUDIO.md`.

## Tests and build

- `cmake -S . -B build -A x64` and `cmake --build build --config Release`:
  clean, no `/W4` warnings.
- `build\Release\snestests.exe`: **87 tests passed** (includes the 2 new/
  extended regressions described above).
- `build\Release\retrotests.exe`: **157 tests passed** (Mega Drive
  regression).
- `ctest --test-dir build -C Release --output-on-failure`: 2/2 passed
  (`retrotests`, `snestests`).
- `snesretrotool.exe convert "<ROM>"`: COMPLETE analysis, 104 cache hits,
  0 failed, `ReleaseSNES\Street Fighter II Turbo - Hyper Fighting (U) [!].exe`
  ready.
- Packaged `ReleaseSNES\Street Fighter II Turbo - Hyper Fighting (U) [!].exe --headless 4500`:
  exit 0, `jit_failures=0`, `Native cache loaded: 104 blocks`.

## Known open points

- Street Fighter II Turbo and the SNES platform remain **experimental /
  Planned**, not supported. Validation covers boot/title/menu, character
  select, VS screen, the first fight (Ryu vs CPU on Dhalsim's stage), controls
  and an audio level check; later rounds, continues/rematches, two-player
  modes and other characters/stages were not exhaustively validated.
- Dynamic AI/RNG, camera pan and animated background sprite phase drift from
  Snes9x after the first fight frame (including the 0–1 px camera shift and
  elephant OBJ/tile animation phase). JIT vs interpreter differs by the two
  letterbox boundary rows at the HBlank cutoff due to per-instruction cycle
  accounting.
- Snes9x's `0x55` WRAM power-on fill differs from our zero-filled WRAM;
  this changes the 1P opponent draw in this title unless the reference WRAM
  init convention is aligned.
- Host audio output uses a 44.1 kHz resampler versus Snes9x's 32,040 Hz
  output; waveform-level/pipeline equivalence is not claimed.
- PPU modes 2–6 completeness, mosaic, exact dot-level mid-frame timing and
  Super Metroid's top-strip defect remain outside this title's validated path
  (`docs/SNES.md`, `docs/SNES_PPU.md`, `docs/SNES_GAMES.md`).

## Combined-branch integration (final)

The combined branch keeps the full per-channel HDMA state machine from Fight
Again (including mid-frame enable from preloaded `A2A`/`NTRL`) and the shared
HBlank-bounded CPU PPU-write replay (`dot 274`). Rechecked on the combined
branch: Street Fighter II Turbo static screen frame 3050 is pixel-identical to
Snes9x 1.63 (0 px >4, max delta 0); `snestests` has 101 tests passing.
