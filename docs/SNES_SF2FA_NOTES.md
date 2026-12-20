# Street Fighter II - Fight Again — SNES validation notes

**Status: experimental / Planned (not supported).** This document records the
conversion, headless comparison and fixes for the HiROM dump
`roms/Street Fighter II - Fight Again .smc` (internal title
`Super Street Fighter2`). It does not claim SNES platform support; the platform
and this title remain planned/experimental under `AGENTS.md` §8 and
`docs/SNES.md`.

## ROM and pipeline

- File: `roms/Street Fighter II - Fight Again .smc` (user-supplied ROM, never
  modified or committed). File size 4,194,816 bytes; the container strips the
  512-byte SMC copier header, leaving a 4,194,304-byte image.
- SHA-256 (container-reported, stripped image):
  `eb17e1449befabe8e14e41110ffcb7812dff8108ad27ef00a80275fb1e2c5d29`.
- Header: title `Super Street Fighter2`, map mode HiROM (FastROM), header at
  `$00FFC0`, cartridge type `$00`, ROM size code `$0C` (4 MiB), SRAM `$00`
  (0 bytes), region `$01` (USA), developer `$08`, version `$00`. Checksum
  stored `610A` (complement `9EF5`, pair OK), computed `BA6E` (MISMATCH —
  property of the hack dump; validation still VALID). Native reset `$D45C`,
  emulation reset `$FFA0`.
- Static 65C816 analysis: **COMPLETE**, 954 instructions, 128 block entries,
  1,997 code bytes, 3 indirect sites (`$C0:04EB`, `$C0:01FC`, `$C0:0202`),
  0 issues.
- Recompile/convert: 256 blocks precompiled on first conversion, 0 failed,
  31,000 native bytes; reconversion reports 256 cache hits, 0 failed. Cache:
  `snes_cache/snes-cpu65c816-v1-x64-v3-eb17e1449befabe8e14e41110ffcb7812dff8108ad27ef00a80275fb1e2c5d29.snc`.
- Packaged build: `ReleaseSNES/Street Fighter II - Fight Again.exe`
  (4,878,928 bytes, embedded `SNESROM1` ROM + `.snc` cache). Packaged
  `--headless 3600` exits 0; `ReleaseSNES/game.log` records
  `Native cache loaded: 256 blocks` and
  `Headless run: frames=3600 nonblack=49408 jit_failures=0 audio_frames=2650769`.
  The host reports `SNES game id: Unknown` because the bank/game table has no
  entry for this hack; conversion and execution are unaffected.

## Input script and first playable scene

Emulator script used for all worktree captures:

```
2200:5:0x1000,2300:5:0x1000,2400:5:0x1000,2800:5:0x0080,3000:5:0x0080,3200:5:0x0080
```

- `2200:5:0x1000` Start: title → `GAME START`.
- `2300:5:0x1000` Start: mode display cycles (`SUPER BATTLE`).
- `2400:5:0x1000` Start: transition to character select (visible about frame
  2520).
- `2800:5:0x0080` A: confirm Ryu; VS screen at frame ~3100.
- `3000:5:0x0080` A and `3200:5:0x0080` A: advance VS screen and start the
  round; round intro is visible at ~3400, first fight is active from ~3500
  (frame 3600 shows `ROUND 1`, timer 97, Ryu vs FeiLong on FeiLong's stage).

Character/stage selection is CPU-randomized from frame-timing state. The same
script in Snes9x 1.63 selects Ken; the reference script with the confirming A
14 frames earlier

```
2200:5:0x1000,2300:5:0x1000,2400:5:0x1000,2786:5:0x0080,3000:5:0x0080,3200:5:0x0080
```

selects FeiLong in Snes9x, matching the same scene. Frame-aligned comparisons
use that reference script; aligned frame offsets are around +2 to +4 frames
(e.g. ours 3450 ↔ Snes9x 3454, 3500 ↔ 3502, 3600 ↔ 3604).

## Reported glitch, root cause and fix

### 1. HDMA channels enabled mid-visible-frame were never replayed

SF2 Fight Again renders each frame with forced blank outside the active band:
during VBlank it writes display/HDMA setup including the HDMA channel table
cursor `A2A` (`$43x8/$43x9`) and line counter `NTRL` (`$43xA`) while
`HDMAEN` (`$420C`) is 0. Inside the visible frame it writes `$420C = 0x1E`
(channels 1-4) at about scanline 22, clears forced blank (`$2100 = 0x0F`) at
about scanline 23, sets forced blank again (`$2100 = 0x80`) and `$420C = 0` at
about scanline 215, and resets scroll registers while blanked. Channel notes
from tracing the frame:

- Channel 1: indirect direct-table mode 2 (two bytes to the same B-bus address),
  `BBAD = $0D` → `$210D` (BG1HOFS), table at `$7E:1680`, data `80 00` per unit
  (0x0080 constant).
- Channel 2: indirect mode 2, `BBAD = $0F` → `$210F` (BG2HOFS), table at
  `$7E:168A`, data `80 00` (0x0080 constant).
- Channel 3: direct mode 2, `BBAD = $0E` → `$210E` (BG1VOFS), table at
  `$7E:1697`, data units `F0 FF` → write-twice value `0xFFF0` (effective
  vertical scroll 240).
- Channel 4: direct mode 2, `BBAD = $10` → `$2110` (BG2VOFS), table at
  `$7E:16A1`, data units `F0 FF` → `0xFFF0` (effective vertical scroll 240).

Table cadence is 41 lines, then 64 lines, both writing scroll 240, then one
line writing `00 00` (scroll 0), then `00h` termination. Because `NTRL` is
preloaded with `01h`, the first HDMA line after `$420C` enables the channel
consumes that line counter and reads the first header; data transfers start on
the following line. This keeps the scenic mountain/waterfall BG2 painting
vertically offset by 240 during the upper active band and aligned to 0 below it.

The PPU/machine HDMA replay only initialized channels that were enabled in
`frameBaseHdmaen_` at frame start (or by first-scanline setup). A channel
disabled at frame start stayed inactive even after a later `$420C` write
enabled it, so BG1/BG2 vertical scroll remained 0 for the whole frame. The
stage painting was therefore drawn 16 pixels off its intended vertical crop
(the reported in-fight image glitch: background misaligned against the HUD,
railing and floor). Snes9x 1.63 output at aligned frame 3604 matches the BG2
tilemap only at vertical scroll 240 for the upper active rows, confirming the
missing mid-frame HDMA writes.

Fix (`src/core/snes/machine.cpp`, `prepareHdmaLineStates()`): per-channel HDMA state
now follows the hardware/Snes9x model — `doTransfer`, `lineCount`,
`repeatPause`, direct/indirect table and data cursors, and an `endedMask`. At
frame start, channels enabled at that point initialize from A1T (`$43x2/$43x3`)
and read the first table header; channels disabled at frame start keep the
CPU-written A2A (`$43x8/$43x9`) cursor and `NTRL` (`$43xA`) line-counter state.
`$420C` writes during the visible period update the enabled mask (excluding
channels already terminated this frame), and `$43xx` writes update the active
channel state. Each visible line transfers when `doTransfer` is set, applies
the repeat/pause cadence, decrements the line counter, reads the next header on
zero and terminates on `00h`. Direct mode 2 writes still go through the
write-twice PPU register path (`F0 FF` to `$210E/$2110` = `0xFFF0`). The
generated-code ABI and `.snc` format are unchanged (`kSnesCacheVersion` stays 3).

Regression tests (`tests/test_snes_ppu.cpp`, 2 new tests):

- `snes_machine_midframe_hdma_enable_resumes_preloaded_a2a_ntrl` — synthetic
  ROM preloads A2A/NTRL with HDMA disabled, enables `$420C` mid-frame, uses a
  decoy A1T table and checks the preloaded cursor, one-line NTRL delay,
  red/blue repeat cadence and `00h` termination; fails on the old code.
- `snes_machine_hdma_direct_mode2_writes_scroll_register_twice` — direct mode
  2 table unit `F0 FF` to `$210E` programs BG1VOFS `0xFFF0`, wrapping map row 0
  to output rows 15..22.

## Snes9x 1.63 comparison (headless)

Reference: official Snes9x 1.63 libretro core (`1.63 af870e0`) driven by
`build/val_snes/s9x_headless.py` / `capture_s9x_step.py`, no GUI/desktop
input. RGB565 output expands to RGB888; unchanged pixels therefore allow
1-2 channel deltas.

- Aligned first-fight frames (our script vs reference script above), full
  256x224 frame:
  - our 3450 vs Snes9x 3454: **0 px >4**, 0 px >16, max delta **2**, mean
    channel delta 0.306;
  - our 3500 vs Snes9x 3502: **0 px >4**, max delta **2**, mean 0.304;
  - our 3600 vs Snes9x 3604: **0 px >4**, max delta **2**, mean 0.306
    (57,344/57,344 pixels within RGB565 rounding; before the fix this aligned
    frame had 19,914 pixels >4, mean 21.719, because BG2 rendered at vertical
    scroll 0 instead of 240).
- Movement/controls frame (our canonical script + Left `0x0200` held 3600..3800,
  captured at frame 3700 vs Snes9x reference script + same Left input at 3700):
  4,968 pixels >4, all inside the character/AI lower bbox x=34..210,
  y=109..196; upper background/HUD rows (including the horizontal camera
  scroll and HDMA-split stage painting) have 0 px >4 and match within RGB565
  rounding.
- Special move: Down (3600), Down+Right (3608), Right (3616), Y punch (3624)
  produces Ryu's Hadouken fireball visible in frames 3635-3650 and
  `FIRST ATTACK 5000` from frame 3650. Our 3640 vs Snes9x aligned 3635:
  2,918 px >4 confined to the characters/fireball/effect bbox
  x=120..184, y=48..196; background outside that bbox matches within RGB565
  rounding. Fireball palette/color math and hit text render normally.
- VRAM at aligned frame 3600/3604: **byte-identical 65,536/65,536 bytes**
  (including BG tilemaps/characters and the dynamic OBJ tile region).
- WRAM at the same frames: 38,210 bytes differ out of 131,072; 37,907 of those
  are power-on fill (our core zeroes WRAM, Snes9x fills uninitialized WRAM with
  `0x55`) and only 303 bytes are game-state/RNG/pose timing differences.

## Controls evidence

Baseline vs held input at frame 3700, input applied from frame 3600 (canonical
script), pixel differences >4 compared with the no-input baseline:

| Input | Mask | px >4 | bbox |
|---|---|---:|---|
| Right | `0x0100` | 5,810 | x=32..209, y=35..196 (walk/camera) |
| Left | `0x0200` | 38,331 | x=0..255, y=22..214 (walk/camera scroll) |
| Up | `0x0800` | 4,188 | x=58..205, y=115..196 (jump) |
| Down | `0x0400` | 4,904 | x=52..195, y=115..196 (crouch) |
| A | `0x0080` | 33,853 | full active band (kick) |
| B | `0x8000` | 31,589 | full active band (punch) |
| X | `0x0040` | 1,671 | x=58..94, y=115..194 (light attack) |
| Y | `0x4000` | 31,581 | full active band (punch) |
| Hadouken (A/Y/B finisher) | Down, Down+Right, Right + button | 30k-35k | fireball and `FIRST ATTACK 5000` visible; validated at frames 3635-3650 against Snes9x |

Movement/jump/crouch/attacks and the quarter-circle Hadouken all respond in the
recompiled JIT path with zero CPU exceptions.

## Audio (4,500-frame headless WAV, canonical script)

- Ours: 44.1 kHz stereo, 3,312,970 frames (75.124 s), peak 25,766, RMS
  1,836.50, non-zero frames 89.19%, clipped 0, dropped 0; DSP log
  `dspSamples=2403970 peak=25766 rms=1836.50 nonzero=2954966 dropped=0`.
- Snes9x 1.63: 32,040 Hz stereo, 2,398,974 frames (74.874 s), peak 24,582,
  RMS 1,859.17, non-zero frames 80.79%, clipped 0.
- RMS ratio ours/Snes9x = **0.9878** (~-0.11 dB), peak ratio 1.048. Host
  resampler/rate, nonzero-frame duty and waveform phase are not sample-identical
  (see `docs/SNES_AUDIO.md`); this is a level/activity check, not waveform
  validation.

## Tests and build

- `cmake -S . -B build -A x64` and `cmake --build build --config Release`:
  clean, no `/W4` warnings.
- `build\Release\snestests.exe`: **88 tests passed** (86 prior + 2 new HDMA
  regressions).
- `build\Release\retrotests.exe`: all tests passed (Mega Drive regression).
- `ctest --test-dir build -C Release --output-on-failure`: 2/2 passed
  (`retrotests`, `snestests`).
- `snesretrotool.exe convert "<ROM>"`: 256 cache hits, 0 failed,
  `ReleaseSNES\Street Fighter II - Fight Again.exe` (4,878,928 bytes) ready.
- Packaged `ReleaseSNES\Street Fighter II - Fight Again.exe --headless 3600`:
  exit code 0, `Native cache loaded: 256 blocks`,
  `Headless run: frames=3600 nonblack=49408 jit_failures=0 audio_frames=2650769`.

## Known open issues / scope limits

- Street Fighter II - Fight Again and the SNES platform remain **experimental /
  Planned**, not supported.
- CPU/frame timing/RNG differs from Snes9x: the same canonical input script
  selects FeiLong in our machine and Ken in Snes9x, and AI/character animation
  phases differ during live fights. The reference script with the character
  confirm at frame 2786 selects FeiLong in Snes9x; aligned comparisons use the
  matched poses (no static timing warping was hidden).
- Live fight frames after frame 3500 that involve different AI poses (e.g.
  FeiLong jumping/attacking on later frames) differ only in the character
  boxes; exported background/HUD regions and VRAM match within RGB565 rounding
  at aligned frames. The 303-byte WRAM game-state difference and the
  uninitialized `0x55` fill are documented above.
- Validation covers boot/title, menus, character select, the first fight
  (Ryu vs FeiLong), movement/jump/crouch/basic attacks, Hadouken, first-attack
  text and 4,500-frame audio. Other characters/stages, later rounds, KO/GAME
  OVER flow, two-player/extra modes and full game completion were not
  exhaustively validated here.
- Host audio uses a 44.1 kHz resampler versus Snes9x's 32,040 Hz output;
  waveform-level/timing equivalence is not claimed.
- PPU modes 2-6 completeness, mosaic, exact dot-level mid-frame timing and
  Super Metroid's top-strip defect remain outside this title's validated path
  (`docs/SNES.md`, `docs/SNES_PPU.md`).

## Combined-branch integration (final)

This branch's full per-channel HDMA state machine and HBlank-bounded CPU PPU
write replay (`dot 274`) are also used by World Warrior, Turbo, The New and
Street Fighter Alpha 2 in the combined branch. Rechecked actual SF2 Fight Again
aligned fight frames still match Snes9x 1.63 at 0 px >4 / max delta 2;
`snestests` has 101 tests passing.
