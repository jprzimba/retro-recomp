# Street Fighter II: The World Warrior (U) [!] — SNES validation notes

**Status: experimental / Planned (not supported).** This document records the
conversion, headless comparison and fix for the USA dump of Street Fighter II:
The World Warrior (`roms/Street Fighter II - The World Warrior (U) [!].smc`).
It does not claim SNES platform support; the platform and this title remain
planned/experimental under `AGENTS.md` §8 and `docs/SNES.md`.

## ROM and pipeline

- File: `roms/Street Fighter II - The World Warrior (U) [!].smc` (user-supplied
  ROM data, never modified or committed).
- Size: 2,097,152 bytes (2 MiB), raw LoROM image, header offset `$007FC0`.
- SHA-256:
  `2b34161e96ef3f0f48cecd67e531a9bb94310652d8686f301bac426e4ab97e77`.
- Header: title `Street Fighter 2`, cartridge type `$00` (ROM only), ROM size
  code `$0B` (2 MiB), SRAM size code `$00` (none), region `$01` (USA),
  developer `$08`, version `$00`, checksum stored `3A88` (complement `C577`,
  pair OK), computed `3A88` match, native reset `$694E`, emulation reset
  `$8000`. Validation: VALID.
- Static 65C816 analysis: **COMPLETE**, 268 instructions, 33 block entries,
  550 code bytes, 3 indirect sites (`$00:8516`, `$00:8414`, `$00:8133`),
  0 issues.
- Recompile: 66 blocks precompiled, 8,150 native bytes, 0 failures; the final
  reconversion reports 66 cache hits, 0 failed. Cache entry:
  `snes_cache/snes-cpu65c816-v1-x64-v3-2b34161e96ef3f0f48cecd67e531a9bb94310652d8686f301bac426e4ab97e77.snc`.
- Packaged build: `ReleaseSNES/Street Fighter II - The World Warrior (U) [!].exe`
  (2,782,800 bytes, embedded `SNESROM1` ROM + `.snc` cache). Packaged
  `--headless 4500` exits 0; `ReleaseSNES/game.log` records `Native cache
  loaded: 66 blocks` and `Headless run: frames=4500 nonblack=14162
  jit_failures=0 audio_frames=3312535`. The host logs `SNES game id: Unknown`
  because `snes/game_id.cpp` currently registers only Super Mario World; this
  does not affect conversion or execution.

## Reference

The reference is Snes9x 1.63 using the official libretro core
(`1.63 af870e0`) driven headlessly through
`build/val_snes/s9x_headless.py` and
`build/val_snes/headless_s9x/snes9x_libretro.dll` (no GUI/desktop input),
using RGB565 output (unchanged scenes can differ by 1-2 from RGB565
expansion; budget: 0 px >16, max delta <=2 at aligned static frames).

## Input script and first fight

The exact script that reaches a controllable 1P fight is:

```
1200:5:0x1000,1300:5:0x1000,1700:5:0x0080
```

- `1200:5:0x1000` Start: title → main menu (`GAME START`, `VS. BATTLE`,
  `OPTION MODE`, cursor on `GAME START`). Pressing A/B/Y/X on this menu does
  not select an option; Start confirms it.
- `1300:5:0x1000` Start: selects `GAME START` → `PLAYER SELECT` world map and
  portrait grid with Ryu selected in Japan.
- `1700:5:0x0080` A: confirms Ryu → fade to black → `RYU VS BLANKA` screen →
  first fight (Ryu vs CPU Blanka on Blanka's stage). The fight scene appears
  around frame 2295-2300; control is active by frame ~2490 in our build.
- Without the second Start, the same title Start press falls into the
  attract-mode CPU demo (Ryu vs Zangief by frame ~2280), which ignores P1
  controls; the script above is required for the real 1P fight.

Special-move input (Hadouken, quarter-circle forward + Y):
`...,2480:6:0x0400,2486:6:0x0500,2492:10:0x4100` (Down, Down+Right,
Right+Y); the fireball and hit flash are visible at frames 2508/2520.
Snes9x accepts the same motion ~20 frames later (`2500/2506/2512`) and shows
the Hadouken at frame 2530, confirming both the input mapping and the
approximate phase offset.

## Defect found and fixed

### Mid-frame HDMA enable ignored (missing stage parallax and COLDATA gradient)

Street Fighter II enables HDMA channels 1-4 (`$420C = $1E`) during the visible
period of every frame around scanline 21 (after writing the live `A2Ax`/`NTRL`
table pointer registers during the previous VBlank) and disables them around
scanline 215 before forcing blank. `SnesMachine::prepareHdmaLineStates()` only
initialized channels whose `$420C` bits were already set in
`frameBaseHdmaen_` at frame start, so those mid-frame-enabled channels stayed
`active = false` and their per-line scroll (`BG1HOFS`/`BG2HOFS`/`BG3HOFS`/
`BG3VOFS`) and `COLDATA` writes never ran. The stage rendered with the wrong
layer offsets and without the sunset gradient: at frame 2320 vs aligned
Snes9x frame 2326 the frame differed by 34,928 pixels >16 (max delta 247).

Fix (`src/core/snes/machine.cpp`, `prepareHdmaLineStates`):

- Channels newly enabled by a replayed mid-frame `$420C` write are now
  initialized from the live DMA channel registers at that scanline, using the
  preloaded `A2Ax` table current-address registers (43x8/43x9) rather than only
  the frame-start `A1Tx` reload value.
- A mid-frame enable starts transferring on the following scanline
  (`startDelay = 1`); this aligns the gradient transition rows with Snes9x
  1.63 (the transitions previously landed one row early). Enables written
  during the hidden scanline-0 setup slice keep `A1Tx` and start on visible
  row 0, preserving the existing HDMA setup behavior used by other titles.
- Frame-start HDMA channels and all other per-line replay behavior are
  unchanged. Generated code and cache format are unchanged
  (`kSnesCacheVersion` stays 3).

After the fix, aligned frame 2320 vs Snes9x 2326 matches with **0 pixels >4,
max delta 2** (mean 0.290). Regression test added in
`tests/test_snes_ppu.cpp`:
`snes_machine_midframe_hdma_enable_uses_a2ax_and_starts_next_scanline`
(a synthetic V-IRQ enables channel 0 at V=10 with a decoy A1T table and a real
A2A1 table; rows 0-10 stay on backdrop, row 11-138 enable BG1, row 139 goes
back).

## Comparison against Snes9x 1.63 (headless)

Static screens at aligned frames (RGB888 comparison; RGB565 reference):

| Scene | Ours vs Snes9x | px >4 | max delta |
|---|---|---|---|
| Title screen | frame 1200 vs 1200 | 0 | 2 |
| Main menu | frames 1400/1600 vs same | 0 | 2 |
| Player select | frame 1700 vs 1700 | 0 | 2 |
| Player select (cursor blink) | frame 1800 vs 1800 | 58 (bbox x81..102, y141..174) | 132 |
| Selection fade | frame 1900 vs best 1896/1897 | 14,395 (phase/brightness ramp) | 11 |
| VS screen | frames 2000/2100 vs same | 0 | 2 |
| VS fade to black | frame 2200 vs 2200 | 0 | 0 |
| ROUND 1 intro | frame 2300 vs 2302-2305 | 0 | 2 |
| ROUND 1 intro | frame 2400 vs 2404 | 0 | 2 |

At the aligned ROUND-1 frame (ours 2400 / Snes9x 2404) VRAM is byte-identical
(65,536/65,536 bytes) and WRAM differs in only 117 meaningful bytes out of
131,072 (excluding 21,779 bytes where ours is reset-zero and Snes9x still has
its `0x55` power-on fill).

Fight frames were captured across the first fight including ROUND 1, idle
fighting, movement, jumps, attacks, crouching, hit sparks and a Hadouken
projectile (frames 2300-3000 plus control captures). No missing/corrupted
tiles, sprites, layers, effects, HUD elements or flipped tiles were found in
the inspected frames after the HDMA fix.

Dynamic fight frames from frame ~2420 onward drift from Snes9x (best aligned
differences at frames 2500/2600/2800/3000 are 6,445-7,062 px >4, mean
8.46-9.34; same-frame differences are larger because the camera pans with the
fighters). This is the known core-level approximate-CPU/frame-timing and
AI/RNG drift (our frame budget is 59,736 cycles at 59.92 Hz versus Snes9x's
60.0988 fps), not a tile/layer rendering defect.

## Controls (ours, same-frame baseline vs input)

Fight script above; attacks pressed at frame 2490 for 5 frames and sampled at
2505 against the frame-2505 baseline; holds pressed from 2490 for 60 frames
and sampled at 2540 against the frame-2540 baseline:

| Input | px >4 | bbox | Effect |
|---|---|---|---|
| A `0x0080` | 3,276 | (40,105)-(213,194) | kick/attack |
| B `0x8000` | 3,137 | (40,110)-(213,194) | kick |
| X `0x0040` | 7,086 | (56,23)-(223,197) | punch/attack |
| Y `0x4000` | 5,297 | (58,23)-(223,197) | punch/attack |
| L `0x0020` | 7,067 | (56,23)-(223,197) | attack |
| R `0x0010` | 6,993 | (56,23)-(223,197) | attack |
| Up `0x0800` | 32,114 | whole screen | jump + vertical camera follow |
| Down `0x0400` (5 frames) | 0 | — | released before sample (returned to idle) |
| Hold Right `0x0100` | 7,589 | (0,22)-(255,199) | walk + horizontal camera pan |
| Hold Left `0x0200` | 29,273 | whole screen | walk left + camera |
| Hold Up `0x0800` | 31,325 | whole screen | jump + camera |
| Hold Down `0x0400` | 5,605 | (44,113)-(213,199) | crouch |
| QCF+Y (`Down`,`Down+Right`,`Right+Y`) | 6,495 at 2508 / 7,609 at 2520 | (59,23)-(231,196) | Hadouken fireball + hit flash |

Snes9x confirms the same button response with its ~4-frame later fight-control
phase (A/B/X/Y/Up at `2512:5` sampled at 2527 differ by 5,451 / 28,119 / 4,102 /
28,146 / 32,204 px >4; Right/Left/Up/Down holds from 2490 differ by 7,586 /
36,077 / 34,248 / 5,959 px >4).

## Audio

4,500-frame headless WAV capture with the canonical fight script:

- Ours: 44.1 kHz stereo (resampled from 32 kHz DSP), 3,313,535 frames
  (75.137 s), peak 23,259, RMS 2,623.72, non-zero frames 87.75%, clipped 0,
  dropped 0; DSP samples 2,404,380; APU IPL complete (`entry=$02C0`,
  2,643 bytes uploaded); JIT 3,126 blocks, 388,978 native bytes, 0 failures.
- Snes9x 1.63: 32,040 Hz stereo, 2,398,973 frames (74.874 s), peak 24,576,
  RMS 2,684.80, non-zero frames 87.17%, clipped 0.
- RMS ratio ours/Snes9x = 0.977, peak ratio = 0.946; 5-second RMS segments
  track closely (boot/menu ~730-2,000, fight ~3,500-4,200). Audio is active
  through boot, menus and the fight with no silence, dropout or hard clipping;
  waveform/resampler accuracy is not claimed (`docs/SNES_AUDIO.md`).

## JIT vs reference interpreter

- Frames 1600 (player select), 2000 (VS screen) and 2300 (ROUND 1 intro) are
  pixel-identical between JIT and interpreter (0 differing pixels).
- Frame 2400, after dynamic AI has started, differs by 2,128 pixels >4
  (bbox x95..255, y65..197) in Blanka's idle/AI pose; audio sample counts
  differ by <0.02%. This is the known dynamic fight phase drift between the
  JIT and per-instruction interpreter paths.

## Tests and build

- `cmake -S . -B build -A x64` and `cmake --build build --config Release`:
  clean, no `/W4` warnings.
- `build\Release\snestests.exe`: **87 tests passed** (includes the new
  mid-frame HDMA regression).
- `build\Release\retrotests.exe`: all tests passed (157 OK lines; Mega Drive
  regression unchanged).
- `ctest --test-dir build -C Release --output-on-failure`: 2/2 passed
  (`retrotests`, `snestests`).
- `snesretrotool.exe convert "<ROM>"`: COMPLETE analysis, 66 cache hits,
  0 failed; `ReleaseSNES\Street Fighter II - The World Warrior (U) [!].exe`
  ready (2,782,800 bytes).
- Packaged `Street Fighter II - The World Warrior (U) [!].exe --headless 4500`:
  exit code 0, `Native cache loaded: 66 blocks`, `jit_failures=0`.

## Known open issues / scope limits

- Street Fighter II: The World Warrior and the SNES platform remain
  **experimental / Planned**, not supported. Validation covers boot, title,
  main menu, player select, VS screen, ROUND 1 intro, the first fight with
  movement/attacks/jump/crouch/Hadouken and headless audio; full match
  completion, later rounds/stages and character-specific CPU behaviour were not
  validated here.
- Approximate CPU/frame timing (59.92 Hz / 59,736 cycles per frame vs Snes9x's
  60.0988 fps) produces a small animation-phase lead (aligned +2 to +4 frames
  at the fight intro), fade/brightness ramp phase differences at transitions
  (frame 1900) and dynamic AI/RNG/camera drift after gameplay starts.
- The player-select portrait/selection blink differs on 58 pixels at frame
  1800; dynamic fight frames from ~2420 onward cannot be compared
  pixel-for-pixel against a fixed Snes9x frame.
- JIT and interpreter stay pixel-identical through the ROUND 1 intro, then
  diverge in dynamic Blanka/AI pose phase (2,128 px at frame 2400).
- Audio is level/activity-matched, not waveform- or resampler-identical.
- PPU modes 2-6 completeness, mosaic, dot-level mid-frame timing and Super
  Metroid's top-strip defect remain outside this title's validated path
  (`docs/SNES.md`, `docs/SNES_PPU.md`).

## Combined-branch integration (final)

The final Street Fighter branch uses the full per-channel HDMA state machine
added for Fight Again (`A2A/NTRL` preloads, mid-frame enables,
repeat/pause/termination, direct/indirect cursors and mode-2 double writes),
superseding the narrower lazy-initialization patch described above. The
regression was updated to preload `A2A`/`NTRL` like the game. Rechecked on the
combined branch: aligned World Warrior frame 2320 matches Snes9x 1.63 frame
2323-2325 with 0 px >4 and max delta 2; `snestests` has 101 tests passing.
