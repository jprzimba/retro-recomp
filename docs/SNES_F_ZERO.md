# F-Zero (E) — SNES validation notes

**Status: experimental / Planned (not supported).** This document records the
conversion, comparison and fixes for the European F-Zero dump
(`roms/F-ZERO (E).smc`). It does not claim SNES platform support; every SNES
title remains planned until the full compatibility evidence standard in
`AGENTS.md` §8 is met.

## ROM and pipeline

- File: `roms/F-ZERO (E).smc` (user-supplied ROM data, never modified or
  committed).
- Size: 524,288 bytes (512 KiB), raw LoROM image (`header offset $007FC0`).
- SHA-256:
  `dddacae010766c1201f50810fcf15dff7c0f6d41ac1a1004c8eea4873a71db12`.
- Header: title `F-ZERO`, region `$02` (Europe/PAL 50 Hz), cart type `$02`
  (ROM+RAM+battery), SRAM 2 KiB, ROM size code `$09`, checksum stored `C2FC`
  (complement `3D03`), computed `C2FC` match, native reset `$0000`,
  emulation reset `$8000`.
- Static 65C816 analysis: **COMPLETE**, 925 instructions, 141 block entries,
  2 indirect sites (`$00:860F`, `$00:8046`), 0 issues.
- Recompile (`.snc` cache version 3): 282 precompiled blocks, 33,300 native
  bytes, 0 failures; reconversion uses 282 cache hits.
- Packaged build: `ReleaseSNES/F-ZERO (E).exe` (1,192,528 bytes, embedded
  `SNESROM1` ROM + `.snc` cache). Packaged `--headless 3100` exits 0.

## Reference

The installed emulator is Snes9x 1.63 at `C:\Games\Emuladores\snes9x`
(`snes9x-x64.exe`; version confirmed from `changes.txt`). Pixel captures and
WRAM/VRAM/audio comparisons use the official Snes9x 1.63 libretro core
(`1.63 af870e0`) driven headlessly through `build/val_snes/s9x_headless.py`
and `build/val_snes/headless_s9x/snes9x_libretro.dll`, with no GUI window or
desktop input. Snes9x runs this PAL image at 50.0069 fps / 32,040 Hz audio.

## Input script and first race

The script below navigates the PAL boot logos, title screen, car select,
class select and starts the first Grand Prix race (Mute City, one-player
race):

```
600:5:0x1000,750:5:0x1000,900:5:0x1000,1100:5:0x1000,1400:5:0x1000
```

- `0x1000` is Start; each press is held for 5 frames at 50 Hz.
- The race is reached through the normal game flow (title → Grand Prix
  Mode/Select Your Car → Blue Falcon → League/Class → first race).
- The no-input run reaches the normal "YOU LOST" result screen by frame 5000,
  matching Snes9x on that screen; no freeze or crash occurs.

## Defects found and fixed

### 1. DMA A1T wrap incorrectly carried into A1B

F-Zero's title upload uses a DMA whose source is `$0C:FF40` with length
`0x00C0` (bytes ending exactly at `$0C:FFFF`). The source address is a 16-bit
A1T offset inside the fixed A1B bank register; wrapping past `$FFFF` must wrap
A1T within the bank and leave A1B unchanged. The old `runDma` maintained one
24-bit address and wrote the carry back into A1B, turning it into `$0D`.

Every following OBJ tile upload then read `32 KiB` (`+0x8000`) too far in the
ROM (for example, title tiles came from file offset `0x6EC00` instead of
`0x66C00`), garbling the F-ZERO logo, menu text and copyright onto unrelated
tile fragments. VRAM comparison with Snes9x showed the lower half and
background tiles identical, with 4,417 differing bytes confined to the
OBJ tile area `$8000-$AB3F`.

Fix (`src/core/snes/machine.cpp`, `runDma`): keep A1T as a 16-bit offset that
wraps inside the fixed A1B bank, and write only A1T/DAS back after transfer.
Regression test:
`snes_machine_dma_wrap_preserves_a1b_and_charges_cpu_cycles` in
`tests/test_snes_ppu.cpp`.

After this fix the title screen at frame 600 matched Snes9x within RGB565
rounding (0 pixels >16, max delta 2).

### 2. Missing DMA CPU-halt cycles desynchronized raster IRQ timing

A second race-time defect appeared only after the race started: the Mode 7
camera scroll (`$0C`/`$0D` HDMA offset table written during visible time at
`$0E:A6`/`$0E:B6`) first differed from Snes9x by one unit around frame 2955,
then diverged progressively and shifted the whole Mode 7 background.

F-Zero performs large OAM/VRAM DMA transfers every frame and uses H/V raster
IRQs alongside the NMI (`$4200 = $B1`). The old `runDma` returned immediately
without charging CPU cycles for the bus halt, so the game's IRQ/main-loop
schedule ran ahead of real hardware and the camera/raster update path drifted.

Fix (`src/core/snes/machine.cpp`, `runDma`): charge the CPU for DMA bus time at
8 master clocks per byte (8/6 = 4/3 CPU cycles per byte), adding the stall to
`cpu_.cycles` and `cpu_.totalCycles` for both A→B and reverse B→A transfers.
This keeps the existing cycle accounting for normal CPU instructions and
matches the documented PAL/NTSC frame budgets. Regression coverage is included
in the same test (256-byte DMA charges 342 CPU cycles).

## Verification after both fixes

### Video

- Boot/title/menu/select screens render cleanly; static menu layouts match
  Snes9x. Menu cursor/color-pulse phases can differ by a frame because of
  input/transition phase alignment (for example, `GRAND PRIX` text pulse and
  fade timing); this is an animation-phase difference, not corrupted tiles.
- Race frames 2940-3050 compared at aligned game time (Snes9x offset +7):
  frames 2940/2950/3030 are pixel-identical after RGB565 rounding (0 px >16,
  max delta 2). Other aligned frames differ by only 57-313 pixels, localized to
  the flickering OBJ shadows, the blinking `CHECK` indicator and the pulsing
  HUD power-bar/gauge animation phase; the Mode 7 track, city, car sprites and
  HUD geometry match.
- Later race frame 4000 aligns to Snes9x frame 4006 with 80 px >16 (max delta
  148), again confined to the HUD animation phase; the background/car geometry
  matches.
- Frame 5000 reaches the normal "YOU LOST" result screen and matches Snes9x
  (32 px >16 in the small result/HUD details).
- Before the DMA fixes the title had 7,285 px >16 and the race camera diverged
  completely by frame 2970; both defects are gone in the final build.

### Controls

Input scripts applied from frame 1600 (after race start) at frame 2100:

- Hold B (`0x8000`) vs baseline: 18,751 px >16 difference (accelerates /
  changes the run and track scroll).
- Hold A (`0x0080`) vs baseline at the sampled frame: 0 px difference
  (no visible effect in the sampled coasting state).
- Hold Right (`0x0100`) or Left (`0x0200`) vs baseline: 716 px >16 difference
  each, steering the car.

### Audio

3,100-frame PAL headless capture (62.0 s, race reached):

- Ours: 44.1 kHz stereo (resampled from 32 kHz DSP), peak 18,940, RMS
  2,455.77, non-zero samples 94.77%, dropped 0.
- Snes9x 1.63: 32.04 kHz stereo, 61.985 s, peak 17,162, RMS 2,462.82,
  non-zero samples 93.23%.
- RMS ratio (ours / Snes9x) = 0.997; audio is active through boot, menus and
  the race with no silence/dropout or hard clipping. Waveform/pipeline and
  resampler accuracy remain open as documented in `docs/SNES_AUDIO.md`.

### Tests and build

- `retrotests`: all tests passed.
- `snestests`: all tests passed (78 tests; includes the new DMA bank-wrap/stall
  regression).
- `ctest -C Release`: 2/2 passed.
- `snesretrotool convert "roms/F-ZERO (E).smc"`: COMPLETE analysis, 282 cache
  hits, 0 failed, `ReleaseSNES/F-ZERO (E).exe` ready.
- `ReleaseSNES/F-ZERO (E).exe --headless 3100`: exit 0.

## Known open points

- F-Zero is still **Planned / experimental**, not a supported platform claim;
  full gameplay/lap/controls evidence, exact Snes9x animation phases and
  waveform-level audio validation remain open.
- The remaining aligned-frame pixel differences are flickering shadow/HUD
  animation phase (isolated pixels), not tile or Mode 7 geometry corruption.
- SNES modes 2-6 completeness, mosaic, dot-level mid-frame timing and Super
  Metroid's top-strip defect remain outside this game's validated path.
