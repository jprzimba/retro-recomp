# Street Fighter II - The New (Super Street Fighter II, Europe) — SNES validation notes

**Status: experimental / Planned (not supported).** This document records the
conversion, headless validation and fixes for the user-supplied European dump
`roms/Street Fighter II - The New.smc`. It does not claim SNES platform support;
the platform and this title remain planned/experimental under `AGENTS.md` §8 and
`docs/SNES.md`.

## ROM and pipeline

- File: `roms/Street Fighter II - The New.smc` (user data, never modified or
  committed). On-disk size 4,194,816 bytes including a 512-byte SMC copier
  header; the raw image is 4,194,304 bytes.
- File SHA-256 (with copier header):
  `32501b3c4b0aacb243851b49947ad7e8b10131312f0da9379a6519e2f74576cd`.
- Raw image SHA-256 (copier header stripped, cache key):
  `a52b98da8f65bf2210b7d2e931548c672838fa7e44d852f2e3c6f3cd2ba950d6`.
- Container: HiROM (FastROM), header at `$00FFC0`, title
  `Super Street Fighter2`, cartridge type `$00` (no SRAM/battery), ROM size
  code `$0C` (4 MiB), SRAM code `$00` (0 bytes), region `$02` (Europe),
  developer `$01`, version `$00`, checksum stored `59AC` (complement `A653`,
  pair OK) computed `59AC` match, native reset `$C25C`, emulation reset
  `$FFA0`. Validation: VALID.
- Region timing: the European header is honoured as PAL 50 Hz (312 scanlines,
  `$70928` CPU cycles/frame, PPU STAT78 bit 4). Snes9x 1.63 libretro reports
  50.0070 fps and 32,040 Hz audio for the same image, confirming the actual PAL
  timing behaviour.
- Static 65C816 analysis: **COMPLETE**, 950 instructions, 127 block entries,
  1,988 code bytes, 3 indirect sites (`$C0:04D9`, `$C0:01F3`, `$C0:01F9`),
  0 issues.
- Recompile: 254 blocks precompiled, 30,812 native bytes, 0 failures, 0 cache
  hits on first conversion; reconversion uses 254 cache hits, 0 failures.
  Cache: `snes_cache/snes-cpu65c816-v1-x64-v3-a52b98da8f65bf2210b7d2e931548c672838fa7e44d852f2e3c6f3cd2ba950d6.snc`.
  `kSnesCacheVersion` stays 3: only the machine HDMA replay changed, not the
  generated-code ABI, CPU state layout or cache format.
- Packaged build: `ReleaseSNES/Street Fighter II - The New.exe`
  (4,879,952 bytes, embedded `SNESROM1` ROM + `.snc` cache). Packaged
  `--headless 4500` exits 0; `game.log` records `Native cache loaded: 254
  blocks` and `Headless run: frames=4500 nonblack=20640 jit_failures=0
  audio_frames=3969058`. The host logs `SNES game id: Unknown` because the
  separate SNES game-id table currently registers only Super Mario World; this
  does not affect conversion or execution.

## Input script and first fight

Exact navigation script (same format for `snesretrotool frames --input` and the
headless Snes9x harness):

```
1650:5:0x1000,2200:5:0x1000,2600:5:0x1000,3600:5:0x0080
```

- `1650:5:0x1000` Start (title logo): boot/attract intro → title logo with
  `GAME START`.
- `2200:5:0x1000` Start: title logo → mode select (`SUPER BATTLE` /
  `VERSUS BATTLE` / `GROUP BATTLE`, SUPER BATTLE highlighted).
- `2600:5:0x1000` Start: confirms `SUPER BATTLE` → `PLAYER SELECT` map/roster
  with the cursor on Ryu.
- `3600:5:0x0080` A: selects Ryu → VS screen (Ryu vs Ken) → harbor stage.
  The round intro is on screen at frame 4200, `FIGHT`/`BATTLE 01` appears at
  ours frame 4213/4214, and gameplay inputs are accepted from about frame 4355
  (held inputs from 4320 take effect at 4360). Snes9x reaches the same screens
  with the same script.

Pad bits used: Start `0x1000`, Up `0x0800`, Down `0x0400`, Left `0x0200`,
Right `0x0100`, A `0x0080`, X `0x0040`, L `0x0020`, R `0x0010`, B `0x8000`,
Y `0x4000`, Select `0x2000`.

## Defect found and fixed

### HDMA channels enabled mid-visible stayed inactive after the frame-start snapshot

Super Street Fighter II configures its HDMA channels during VBlank but writes
`$420C` at the start of the visible play area: `$420C=06` (channels 1 and 2) at
about scanline 22, after the top black border, and `$420C=00` at about scanline
216, before the bottom black border. Channel 1 is indirect mode 3,
`BBAD=$0D` (writes `BG1HOFS/BG1VOFS/BG2HOFS/BG2VOFS` 4 bytes per line), and
channel 2 is indirect mode 2, `BBAD=$0F` (`BG2HOFS` 2 bytes per line, the
water/floor parallax). Their `$43xx` setup persists from VBlank, but the
frame-start `$420C` snapshot (`frameBaseHdmaen_`) is zero.

`SnesMachine::prepareHdmaLineStates()` already replayed visible-period
`$420C`/`$43xx` writes, but it initialized its `Channel` array only once from
`frameBaseHdmaen_`/`frameBaseDmaRegs_` before the scanline loop. Channels
1 and 2 therefore stayed `active=false` when `$420C=06` arrived later in the
frame, so every per-line HDMA write was dropped.

Symptoms before the fix: the BG1 harbor boat/crowd layer and BG2 water/floor
lost their per-line vertical bob/scroll animation, shifting backgrounds by
5–7 rows relative to Snes9x and corrupting the whole stage geometry. Measured
against Snes9x 1.63 at the same frames with the script above: frame 4240 had
15,883 pixels >4 (13,776 >16), frame 4260 13,390 pixels >4, frame 4300 14,927
pixels >4, frame 4320 14,343 pixels >4; after the fix the aligned static fight
frame 4320 differs only on one scanline (158 pixels, see below).

Fix (`src/core/snes/machine.cpp`, `prepareHdmaLineStates`): added
`initChannel(ch)` / `syncEnabledChannels()`. Whenever the replayed `$420C`
mask turns a channel on during visible time, the channel is initialised from
the current replayed `$43xx` registers (DMAP, BBAD, A1T/A1B, mode/unit,
indirect flag, A2B) and starts its table cursor at that scanline; clearing the
bit deactivates it and a later re-enable restarts from the current setup.
Channels already enabled at frame start keep their existing initialisation
path.

Regression test (`tests/test_snes_ppu.cpp`):
`snes_machine_hdma_enabled_mid_visible_after_frame_start_drives_lines` — a
synthetic LoROM configures channel 0 for TM (`$212C`), delays several
scanlines before writing `$420C=01`, and verifies rows before the delayed
enable stay red backdrop while rows after the enable switch to blue BG1.

## Comparison against Snes9x 1.63 (headless)

Reference: official Snes9x 1.63 libretro core (`1.63 af870e0`) driven
headlessly via `build/val_snes/s9x_headless.py` (no GUI/desktop input), RGB565
output (unchanged scenes can differ by 1–2 in expanded RGB888 channels), PAL
50.0070 fps / 32,040 Hz.

- Title / `GAME START` / mode select / character select / VS screen slides
  (frames 1750, 2200, 2300, 2500, 2800, 3000, 3400, 3600, 3650, 3800, 4000):
  **0 pixels >4, max channel delta 2** in all of them (RGB565 rounding only).
  The static VS screen after the animation finishes is pixel-identical (ours
  frame 4110 vs Snes9x frame 4104, 0 differing pixels); during the VS slide
  animation the phases differ by ~2–6 frames (animation-phase offset).
- Frame 4200 (round intro before `FIGHT`): pixel-identical (0 differing
  pixels, mean 0.0).
- First fight, frame 4320 (both fighters neutral, timer 99): 57,186/57,344
  pixels match within RGB565 rounding (every pixel outside y=158 differs by at
  most 2). The only differences are **158 pixels >4 (max delta 124, mean
  0.465) on scanline y=158, x=0..205** — the single scanline where the BG1
  HDMA table switches from `0xFFFB` to `0x0004`. VRAM is byte-identical at this
  frame (65,536/65,536 bytes); WRAM differs in 41,745/131,072 bytes (frame
  counters/RNG/stack/timing variables). Frame 4260 shows the same 158-pixel
  scanline-only difference. The one-scanline offset is the approximate
  CPU-to-HBlank enable timing (the `$420C=06` store lands just before our
  modelled HBlank while Snes9x starts the table one scanline later), not a
  tile/sprite/layer error.
- Game timing runs about 2 frames ahead of Snes9x at the round start (ours
  `FIGHT` at 4213/4214 vs Snes9x 4216; ours 4366–4370 align to Snes9x
  4368–4372 with 152–153 pixels >4, still only the y=158 HDMA boundary).
  Later fight frames drift by 1–2 frames and dynamic CPU AI/attacks diverge;
  the background bob HDMA table in WRAM can also differ by 1 pixel of
  animation phase (at frame 4400 ours table entry is `80 00 FC FF`, Snes9x is
  `80 00 FD FF`, so all background layers sit 1 row lower in ours; same-frame
  diff 23,959 pixels >4). Aligned early-fight frames and the static/menu
  comparisons above are the pixel evidence.

## Controls evidence (ours, same-frame baseline vs input)

Input event added to the navigation script; numbers are pixels with per-pixel
delta >4 vs the no-input run at the same frame (bbox x0..x1,y0..y1):

- Hold Right `4320:40:0x0100`: first effect at frame 4360, 2,402 px
  (x=58..105, y=116..196); frame 4370 2,612 px (Ryu walks toward Ken).
- Hold Left `4320:40:0x0200`: frame 4360 1,998 px (x=55..97, y=116..196);
  frame 4370 2,308 px (Ryu walks back).
- Hold Up `4320:40:0x0800`: frame 4360 4,450 px (x=53..191, y=89..196);
  frame 4370 34,753 px full-frame bbox (jump, airborne Ryu and stage/camera
  response).
- Attack taps at `4360:4`: A `0x0080` 1,566 px >4 at 4365 (x=57..95,
  y=116..194), B `0x8000` 1,566 px (x=57..95), Y `0x4000` 1,656 px
  (x=57..111, y=116..194), X `0x0040` 2,382 px (x=57..103, y=112..196);
  all localised to Ryu's sprite box and followed by recovery/CPU response.
- Special Hadouken:
  `4360:4:0x0400,4364:4:0x0500,4368:4:0x0100,4372:4:0x4100`
  (Down, Down+Right, Right, Right+Y): 2,142 px >4 vs baseline at 4370
  (x=58..96, y=116..194), 2,244 px at 4380, 5,770 px at 4385
  (x=0..223, y=23..199), and 28,821 px at 4390 when the blue Hadouken
  projectile hits Ken and the HUD shows `FIRST ATTACK 5000` / `FIRST ATTACK
  3000`. Snes9x with the same script renders the same Hadouken projectile,
  hit reaction and HUD text sequence (ours ~2 frames ahead at the special
  start; both show the blue projectile travelling/hitting at 4384–4392).

## Audio probe

4,500-frame headless capture with the navigation script plus the Hadouken
special inputs (`--wav`; ring drained every frame):

- Ours: 44.1 kHz stereo, 3,969,082 frames (90.002 s), peak 21,483, RMS
  1,321.97, non-zero frames 65.35%, clipped 0, dropped 0; tool log
  `dspSamples=2880060 frames=3969082 peak=21483 rms=1321.97 nonzero=2593777
  dropped=0`.
- Snes9x 1.63: 32,040 Hz stereo, 2,883,005 frames (89.981 s), peak 18,731,
  RMS 1,332.75, non-zero frames 65.23%, clipped 0.
- RMS ratio ours/Snes9x = **0.992** (peak ratio 1.147; ours peaks higher on
  some transient/SFX). Audio is active through boot, title, menus, select, VS
  and the fight with no silence or dropouts. Host 44.1 kHz resampler vs
  Snes9x 32,040 Hz and waveform/pipeline accuracy remain open per
  `docs/SNES_AUDIO.md`; this is a level/activity check, not waveform
  validation.

## JIT / interpreter observation

`snestests` skips the Super Mario World ROM test when the ROM is absent in the
worktree, so the JIT differential was also checked on this title:

- Frame 3750 (character select after the A press): JIT vs reference interpreter
  differ in 152 pixels >2, all inside the character-select timer digit box
  x=151..163, y=46..65; the rest of the screen is identical.
- Frame 4320: JIT reaches the Ryu vs Ken harbor fight (matching Snes9x), while
  the reference interpreter reaches a Ryu vs Cammy England-stage fight with
  zero exceptions/JIT failures. Both run the full navigation script and enter
  a playable fight; the opponent/stage choice and dynamic animation phase
  drift between JIT and interpreter, matching the known "dynamic fight/attract
  AI/RNG and fade phases drift from Snes9x and between JIT/interpreter" open
  issue in `AGENTS.md`/`docs/SNES.md`.

## Tests and build

- `cmake -S . -B build -A x64` and `cmake --build build --config Release`:
  clean build with no `/W4` warnings observed.
- `build\Release\snestests.exe`: **87 tests passed** (86 existing + the new
  HDMA mid-visible-enable regression).
- `build\Release\retrotests.exe`: all tests passed (157 tests).
- `ctest --test-dir build -C Release --output-on-failure`: **2/2 passed**
  (`retrotests`, `snestests`).
- `snesretrotool.exe convert "<ROM>"`: COMPLETE analysis, 254 blocks, 0
  failures; reconversion 254 cache hits; `ReleaseSNES\Street Fighter II - The
  New.exe` ready.
- `ReleaseSNES\Street Fighter II - The New.exe --headless 4500`: exit code 0,
  `Native cache loaded: 254 blocks`, `jit_failures=0`.
- `snesretrotool frames "<ROM>" 4320 --input "<navigation script>" --shot`:
  254/2,679 blocks dynamically compiled, 0 failures; JIT and packaged paths
  reproduce the same 158-pixel y=158 scanline difference.

## Known open issues / scope limits

- Street Fighter II - The New and the SNES platform remain **experimental /
  Planned**, not supported. Evidence covers boot, title, mode select,
  character select, VS screen, the first fight (Ryu vs Ken, harbor stage),
  movement/jump/attacks, Hadouken special, audio level and packaged headless
  smoke; later rounds/characters/opponents, full match completion and SRAM
  persistence (none on this cart type) were not validated here.
- Approximate CPU/raster timing causes a ~2-frame game phase lead over Snes9x
  and dynamic fight AI/RNG drift; the HDMA BG bob/scroll table can differ by
  one pixel of animation phase at later frames.
- The `$420C` mid-visible enable lands just before the modelled HBlank, so the
  BG1 HDMA table transition occurs one scanline earlier than Snes9x (158
  pixels differing only on y=158 of an otherwise RGB565-matching fight frame).
- JIT and reference interpreter reach the select screen within the timer-digit
  box and then diverge in CPU opponent/stage selection (known dynamic
  JIT/interpreter RNG/phase drift), not yet root-caused.
- Host audio uses a 44.1 kHz resampler vs Snes9x's 32,040 Hz output; waveform
  and pipeline timing are not validated.
- PPU modes 2–6 completeness, mosaic, exact dot-level mid-frame timing and
  Super Metroid's top-strip defect remain outside this title's validated path
  (`docs/SNES.md`, `docs/SNES_GAMES.md`).

## Combined-branch integration (final)

The combined branch keeps the full per-channel HDMA state machine from Fight
Again; the synthetic regression preloads `A2A`/`NTRL` as the game does.
Rechecked on the combined branch: aligned fight frame 4320 matches Snes9x 1.63
with 0 px >4 and max delta 2; `snestests` has 101 tests passing.

## Super Street Fighter II - The New Challengers variant batch follow-up

Additional region, translation and hack variants of this title are documented
in `docs/SNES_SSF2NC_NOTES.md`. That batch's hardware NMI/IRQ entry cycle fix
(7 emulation / 8 native cycles in `snesCpuNmi`/`snesCpuIrq`) stabilizes the
timed `INIDISP` letterbox boundary on the fight frames and removes the
intermittent black bottom active row (`y=214`); the aligned `(E) [f1]` frame
4320 matches Snes9x 1.63 with 0 px >4 and max delta 2 and no `y=158` artifact.
`snestests` now has 102 tests passing.
