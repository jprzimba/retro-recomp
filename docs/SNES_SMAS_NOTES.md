# Super Mario All-Stars (U) [!] — SNES validation and serial joypad notes

**Status: experimental / Planned (not supported).** This document records the
conversion, headless validation and controller fix for the user-supplied dump
`roms/Super Mario All-Stars (U) [!].smc`. It does not claim SNES platform
support; the platform and title remain planned/experimental under
`AGENTS.md` §8 and `docs/SNES.md`. The ROM is user data and is never modified,
moved into the repository or committed.

## ROM and pipeline

- File: `roms/Super Mario All-Stars (U) [!].smc` (2,097,152 bytes, raw image,
  no copier header).
- SHA-256: `a9e3e57d591e995e8e0dd228b619b6aed42205eaf55316fa8ff33f236b3a32b3`.
- Container: LoROM, header at `$007FC0`, title `SUPER MARIO ALL_STARS`,
  cartridge type `$02`, ROM size code `$0B` (2 MiB), SRAM code `$03`
  (8,192 bytes), region `$01` (USA), developer `$01`, version `$00`,
  checksum stored `AA5C` (complement `55A3`, pair OK) computed `AA5C` match,
  native reset `$FFFF`, emulation reset `$8000`. Validation: **VALID**.
- Static 65C816 analysis: **COMPLETE**, 896 instructions, 82 block entries,
  4 indirect sites, 0 issues. Recompile: 164 blocks precompiled, 30,126 native
  bytes, 0 failures; reconversion uses 164 cache hits. Cache:
  `snes_cache/snes-cpu65c816-v1-x64-v3-a9e3e57d591e995e8e0dd228b619b6aed42205eaf55316fa8ff33f236b3a32b3.snc`.
  `kSnesCacheVersion` stays 3: no generated-code ABI, CPU state layout or
  cache format changed.
- Packaged build: `ReleaseSNES/Super Mario All-Stars (U) [!].exe` (2,797,648
  bytes, embedded `SNESROM1` ROM + `.snc` cache). Packaged `--headless 4500`
  exits 0; `game.log` records `Native cache loaded: 164 blocks` and
  `Headless run: frames=4500 nonblack=57344 jit_failures=0
  audio_frames=3314355`. The host logs `SNES game id: Unknown` (expected; the
  separate SNES game-id table currently registers only Super Mario World).

## Bug: compilation menu worked but gameplay controls were dead

Initial observation: the title, `SELECT GAME` carousel (all four games), file
selection and each game's title/level-select screens responded to Start and
the D-pad, but once a game started none of its controls responded in any of
the four games (Super Mario Bros., Super Mario Bros. 2, Super Mario Bros. 3
and Super Mario Bros.: The Lost Levels).

Root cause (runtime trace of `$4016/$4017`, `$4218-$421B` and WRAM/SRAM):

- All-Stars reads the manual serial controller ports `$4016/$4017` once when
  starting a game (`$00:86B5`): it stores `bit0=1` as `0` and `bit0=0` as `2`
  into SRAM `$701FF4/$701FF6`. The shell input routine at `$05:C800` then uses
  those values as offsets into `$4218,X`/`$4219,X`, mapping logical player 1
  and player 2 onto `$4218/$4219` (JOY1) and `$421A/$421B` (JOY2).
- On hardware/Snes9x the auto-joypad engine shifts both serial controller
  registers to bit 16 at VBlank; a subsequent manual `$4016/$4017` read
  returns bit0=1 until software strobes `$4016` high->low. Our core left the
  serial index at 0 (and returned a constant `$1C` for `$4017`), so both
  reads returned bit0=0. All-Stars therefore stored the swapped mapping
  (`$701FF4=2`, `$701FF6=0`), assigning player 1 to JOY2 (which has no input
  in a one-player run). The menu and shell navigation read JOY1 directly
  (`$00:86CF` and the shell input path), so they worked; the four game engines
  read the swapped player-1 buffer and got no buttons.

Fix (`src/core/snes/machine.h`, `src/core/snes/machine.cpp`):

- Model both manual serial ports per controller with latched data
  (`serialData_[2]`), per-port shift indices (`serialIdx_[2]`) and the shared
  `$4016` latch state (`serialLatch_`), matching the Snes9x reference.
- Auto-joypad (`$4200` bit0 set, applied once per frame in `loadJoypad`) sets
  both serial shift indices to 16, so manual `$4016/$4017` reads return bit0=1
  until software resets them.
- Writing `$4016` bit0 high on a rising edge latches both pads and resets both
  shift indices to 0; while the latch is high reads return the first button
  bit (B) without advancing; while low each `$4016`/`$4017` read advances its
  port index and returns bits 15..0, followed by 1s for indices ≥16.
  `$4017` keeps its prior `$1C` upper-bit base and now exposes bit0 from the
  port-2 shifter.
- Regression test: `snes_machine_serial_joypad_after_auto_joypad_matches_snes9x`
  in `tests/test_snes_ppu.cpp` builds a synthetic LoROM with an NMI handler
  that reads `$4016/$4017` after auto-joypad, then strobes and reads the first
  manual bit, and checks the values against the Snes9x-verified behaviour.
- `kSnesCacheVersion` stays 3; only machine input state and a new unit test
  changed. The change also matches the hardware/Snes9x serial latch timing for
  titles that poll `$4016/$4017` manually.

## Gameplay validation and input scripts

Navigation uses the same input format as `snesretrotool frames --input` and
the Snes9x headless harness. `0x1000` = Start, `0x0080` = A, `0x0100` = Right,
`0x0200` = Left, `0x0800` = Up, `0x8000` = B, `0x4000` = Y.

- **Super Mario Bros. 1** (`300:5:0x1000,800:5:0x1000,1200:5:0x1000,1600:5:0x1000`):
  title → `SELECT GAME` → file select (FILE A) → SMB title → World 1-1.
  With the fix: holding Right at frame 2000 (`2000:60:0x0100`) produces a
  2,746-pixel change at frame 2050 (bbox `0,144..256,224`); A tap
  (`1950:5:0x0080`) produces a 316-pixel jump pose at frame 1958 (bbox
  `x=40..56, y=169..208`); B+Right at 1950 produces 2,816 pixels (run/move);
  Start at 1950 produces 8,998 pixels (pause/menu). All controls are live.
- **Super Mario Bros. 3** (`300:5:0x1000,650:5:0x0200,900:5:0x1000,1600:5:0x1000,3600:5:0x1000,4500:10:0x0100,4650:10:0x0800,4800:5:0x0080`):
  title → `SELECT GAME` (Left selects SMB3) → FILE A → SMB3 title → World 1
  map → path movement → World 1-1 gameplay at frame ~4950. Map movement and
  in-level play respond.
- **Super Mario Bros. 2** (`300:5:0x1000,650:5:0x0200,750:5:0x0200,950:5:0x1000,1650:5:0x1000,2700:5:0x1000,3600:5:0x1000`):
  title → `SELECT GAME` (Left twice selects SMB2) → FILE A → SMB2 title →
  character select → World 1-1. Holding Right at frame 4200 produces a
  26,556-pixel change at frame 4350 (player/camera movement).
- **Super Mario Bros.: The Lost Levels** (`300:5:0x1000,650:5:0x0100,900:5:0x1000,1600:5:0x1000,2400:5:0x1000,2800:5:0x1000`):
  title → `SELECT GAME` (Right selects Lost Levels) → FILE A → Lost Levels
  title → World 1-1 gameplay at ~3300. Holding Right at frame 3300 produces a
  16,362-pixel change at frame 3450 (player movement).

## Snes9x 1.63 comparison

Reference: official Snes9x 1.63 libretro core (`1.63 af870e0`) driven
headlessly through `build/val_snes/s9x_headless.py` (RGB565 output).

- Static screens with the SMB1 navigation script: frame 600 (title), 700
  (`SELECT GAME`), 1200 (SMB file select) and 1500 (SMB title) all match
  Snes9x with **0 pixels >4, max channel delta 2** (RGB565 rounding; e.g.
  48,028 differing pixels at max delta 2 on the title, 25,629 on file select,
  34,025 on the SMB title).
- First level (frames 1900 and 2000): visually identical World 1-1 scene and
  HUD; the residual differences are HUD/animation phase (474 pixels >4 across
  x=89..246, y=23..206 at frame 1900; 36 pixels >4 localized to the coin icon
  x=89..93, y=23..30 at frame 2000). No missing tiles, sprites, layers or
  palettes.
- Controls vs Snes9x: same-frame Right-hold frames differ in background
  scroll/position phase (expected timing phase), and the A-jump frame differs
  by 246 pixels >4 in the jump-pose position; both engines show the same
  movement/jump responses.
- Audio (2,500-frame navigation + Right-hold capture):
  - Ours: 44.1 kHz stereo, 1,842,970 frames (41.791 s), peak 15,240, RMS
    1,005.12, 82.69% non-zero frames.
  - Snes9x: 32,040 Hz stereo, 1,333,262 frames (41.612 s), peak 15,262, RMS
    1,004.32, 81.62% non-zero.
  - **RMS ratio 1.0008, peak ratio 0.9986**; audio is active through menu,
    file select, title and level. Host resampler/pipeline waveform accuracy
    remains open per `docs/SNES_AUDIO.md`.
- **JIT vs reference interpreter (`--interp`)**: frames 700 and 1900 are
  **pixel-identical (0 differing pixels)** with 0 JIT compile failures.

## Build, tests and artifacts

- `cmake --build build --config Release`: clean build, no new `/W4` warnings.
- `build\Release\snestests.exe`: **103 tests passed** (102 prior + new
  `snes_machine_serial_joypad_after_auto_joypad_matches_snes9x`).
- `build\Release\retrotests.exe`: **163 tests passed** (Mega Drive
  regression).
- `ctest --test-dir build -C Release --output-on-failure`: **2/2 passed**.
- Validation artifacts are under `build/val_snes/alls/` and the isolated
  conversion run root `build/val_snes/smas_run/` (not tracked).

## Known open issues / scope limits

- The SNES platform and all titles remain **experimental / Planned**, not
  supported. Validation covers boot, `SELECT GAME`, all four games' file/title
  screens, first-level entry/controls and the SMB1 World 1-1/All-Stars menu
  path; later worlds, all save-file slots and long-session SRAM persistence
  (the 8 KiB SRAM is modelled in memory but host `.srm` persistence remains
  planned) were not validated here.
- Approximate CPU/raster timing causes animation/HUD phase and background
  scroll offsets versus Snes9x; the fixes in this batch address input routing
  only. Existing known PPU/audio/resampler limitations remain as listed in
  `docs/SNES.md` and `docs/SNES_GAMES.md`.
- The title is listed as row 30 in `docs/SNES_GAMES.md`; the repository changes
  for this validation are intentionally left uncommitted.
