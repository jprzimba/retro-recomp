# Donkey Kong Country 2 — SNES validation notes

**Status: experimental / Planned (not supported).** This document records the
conversion, headless comparison and fixes for the USA dump of Donkey Kong
Country 2 (`roms/Donkey Kong Country 2 [!].smc`). It does not claim SNES
platform support; the platform and this title remain planned/experimental
under `AGENTS.md` §8 and `docs/SNES.md`.

## ROM and pipeline

- File: `roms/Donkey Kong Country 2 [!].smc` (user-supplied ROM, never
  modified or committed).
- Size: 4,194,304 bytes, raw HiROM (FastROM), header at `$00FFC0`.
- SHA-256:
  `b79c2bb86f6fc76e1fc61c62fc16d51c664c381e58bc2933be643bbc4d8b610c`.
- Header: title `DIDDY'S KONG QUEST`, cartridge type `$02` (ROM+RAM+battery),
  ROM size code `$0C` (4 MiB), SRAM `$01` (2 KiB), region `$01` (USA),
  developer `$33`, version `$01`, checksum stored `9860` (complement `679F`,
  pair OK) computed `9860` match, native reset `$4944`, emulation reset
  `$83F7`. Validation: VALID.
- Static 65C816 analysis: **COMPLETE**, 200 instructions, 29 block entries,
  462 code bytes, 1 indirect site (`$80:F3E3`), 0 issues. The game executes
  most logic from runtime-discovered banks/blocks after loading.
- Recompile: 58 blocks precompiled, 6,834 native bytes, 0 failed; reconversion
  reports 58 cache hits. Cache entry:
  `snes_cache/snes-cpu65c816-v1-x64-v3-b79c2bb86f6fc76e1fc61c62fc16d51c664c381e58bc2933be643bbc4d8b610c.snc`.
- Packaged build: `ReleaseSNES/Donkey Kong Country 2 [!].exe` (4,862,544
  bytes, embedded `SNESROM1` ROM + `.snc` cache). Packaged
  `--headless 3600` exits 0; `game.log` records `Native cache loaded: 58
  blocks` and `Headless run: frames=3600 nonblack=57344 jit_failures=0
  audio_frames=2653664`. The host reports `SNES game id: Unknown` because the
  new `snes/game_id.cpp` table currently registers only Super Mario World;
  this does not affect conversion or execution.

## Input script and first playable scene

Reference headless capture (`build/val_snes/s9x_headless.py` + official
Snes9x 1.63 libretro core `1.63 af870e0`, no GUI/desktop input) uses the same
script:

```
1200:5:0x1000,1500:5:0x0080,2000:5:0x0080,2600:5:0x0080,3200:5:0x0080,3600:90:0x0100,3640:4:0x8000
```

- `1200:5:0x1000` Start: title → Select Game.
- `1500:5:0x0080` A: select save slot 1.
- `2000:5:0x0080` A: ONE Player.
- `2600:5:0x0080` A: open the `PIRATE PANIC` level card on the Gangplank
  Galleon map.
- `3200:5:0x0080` A: enter the level. The screen fades through black at frame
  3300 and Pirate Panic's ship-deck scene is playable at frame 3400 (Diddy on
  deck, top-row bananas, ship rigging).
- `3600:90:0x0100` Right: walk/scroll the deck; `3640:4:0x8000` B: jump while
  moving.

Snes9x reaches the same screens at the same input frames.

## Defects found and fixed

### 1. Missing start-of-VBlank OAM address reset left OAM stale

DKC2's NMI handler streams a 544-byte shadow OAM from WRAM to `$2104` every
VBlank (`$420B=01`, `$2104` writes, no per-frame `$2102/$2103` rewrite after
the one-time boot setup). Our PPU kept the internal OAM word address after the
first 544-byte transfer parked in the high-table range (`oamWord_ == 256`), so
later frames rewrote only the 32-byte high table and left the 512-byte low
table stale from the map/card screen: the deck background rendered without
Diddy or bananas. Hardware reloads the internal OAM address from the last
`$2102/$2103` values at the start of VBlank when not in force-blank, and on the
1→0 transition of `$2100` bit 7 (Fullsnes/Anomie, *OAM Address Reset*).

Fix (`src/core/snes/ppu.h`, `src/core/snes/ppu.cpp`): the OAM address reload
(`SnesPpu::reloadOamAddress()`) and start-of-VBlank reload added while
validating Donkey Kong Country are shared by this title. `setVBlank(true)`
reloads the internal byte address from `$2102/$2103` when not force-blanked,
and `writeReg(0x00)` calls it unconditionally on the force-blank bit 7 1->0
transition. Donkey Kong Country 2's 544-byte stream therefore starts at byte 0
on every VBlank without a separate machine-level call.

After the fix our OAM matches the game's WRAM shadow OAM
(`$7E:0200..$041F`) byte-for-byte, including Diddy and the banana sprites.

Regression tests (`tests/test_snes_ppu.cpp`):
- `snes_ppu_oam_address_reset_reloads_latched_address`
- `snes_machine_vblank_oam_address_reset_supports_544_byte_dma_stream`
- `snes_ppu_sprite_y_wraps_across_top_edge`

### 2. Sprite vertical wrap across the top edge

OAM VPos is 8-bit and wraps vertically: values near 255 place the sprite
partly above line 0 so its lower rows appear at the top of the screen (DKC2
uses Y=251/255 for the top-row banana sprites and some Diddy parts). Our
renderer computed `sy = Y + 1` in 0..256 and rejected rows below that, treating
Y=251..255 as offscreen. The fix uses effective top line
`(VPos + 1) & 0xFF` and modulo-256 comparisons for row selection and local
sprite row (`ly = (y - sy) & 0xFF`), also handling large sprites wrapping from
the bottom into the top.

Regression test (`tests/test_snes_ppu.cpp`):
- `snes_ppu_sprite_y_wraps_across_top_edge`

The generated 65C816 code ABI and `.snc` cache format are unchanged
(`kSnesCacheVersion` stays 3); only PPU/machine state handling changed.

## Comparison against Snes9x 1.63 (headless)

Our machine's approximate CPU/frame timing gives an accumulated animation-phase
lead over Snes9x at the same absolute frame (about 44 frames by the map at
frame 2200 and about 62 frames by the deck at frame 3600; level-relative game
logic and HDMA wave generation align when the reference frame is offset). At
aligned frames:

- **Deck / first playable scene** (`ours` frame 3600 vs Snes9x frame 3662,
  static deck script without movement):
  - full-frame RGB difference: mean 0.85, max 255, 519 pixels with per-pixel
    delta >4 (505 >16), all 519 inside the Diddy sprite box
    x=28..67, y=131..167;
  - outside that Diddy box: **0 pixels >4**, maximum channel delta **2**,
    mean 0.31, 39,094 pixels differing only by RGB565 expansion rounding
    (budget: static frames 0 px >16, max delta <=2);
  - VRAM: 463 differing bytes confined to `$3400-$36BF` (the dynamic OBJ
    character-tile buffer holding the current Diddy/banana animation frames);
    all background/static tilemap/CHR bytes match;
  - WRAM: 146 differing bytes out of 131,072; the per-scanline BG2 HDMA wave
    table at `$8012-$8200` differs by only 1 byte, the rest are frame counters
    and the 71-byte OAM shadow difference (Diddy idle pose);
  - OAM: ours equals its WRAM shadow `$0200-$041F` exactly; vs Snes9x's shadow
    only 71 bytes differ, all in Diddy's idle-animation sprite records;
  - the residual full-frame pixels are Diddy's idle-animation pose phase; the
    static scene, sky/sea BG2 per-line scroll gradient (`HDMA ch1` BG2HOFS),
    COLDATA color-math band (`HDMA ch2` `$2132`), palette and VBlank/OAM
    updates match Snes9x within RGB565 rounding.

- **Controls** at the playable deck (ours, same frame, baseline vs 60-frame
  hold):
  - Right `0x0100` (`3600:60`): 32,741 pixels >4 (walk + camera scroll; PC
    moves into the normal gameplay loop);
  - Left `0x0200` (`3600:60`): 1,153 pixels >4, bbox x=4..66, y=129..165
    (Diddy walks toward the left edge);
  - B `0x8000` jump (`3600:4`, sampled at frame 3610): 1,163 pixels >4,
    bbox x=32..71, y=95..166 (vertical jump);
  - A `0x0080` and X `0x0040`: 0 pixels changed at the standing deck state;
    Y `0x4000`: 924 pixels >4, bbox x=33..72, y=121..167;
  - canonical Right + B (`3600:90:0x0100,3640:4:0x8000`), frame 3600 vs 3660:
    43,988 pixels >4 in ours; Snes9x with the same script has 43,576 pixels
    >4 over the same interval, confirming comparable movement/jump response.

- **Audio** (4,500-frame headless WAV with the canonical script):
  - ours: 44.1 kHz stereo, 3,319,970 frames (75.283 s), peak 17,301, RMS
    1,962.03, non-zero frames 91.90%, clipped 0, dropped 0; tool DSP log
    `dspSamples=2409049 peak=17301 rms=1962.03 nonzero=3051072 dropped=0`;
  - Snes9x 1.63: 32,040 Hz stereo, 2,401,106 frames (74.941 s), peak 17,303,
    RMS 1,960.72, non-zero frames 91.54%, clipped 0;
  - RMS ratio ours/Snes9x = **1.0007**, peak ratio 0.9999. Resampler/rate and
    waveform phase are not sample-identical (see `docs/SNES_AUDIO.md`); this is
    a level/activity check, not waveform validation.

## Tests and build

- `cmake -S . -B build -A x64` and `cmake --build build --config Release`:
  clean, no `/W4` warnings.
- `build\Release\snestests.exe`: **81 tests passed** at this title's
  validation (84 on the combined batch branch; includes the 3 new regressions
  added here).
- `build\Release\retrotests.exe`: all tests passed (Mega Drive regression).
- `ctest --test-dir build -C Release --output-on-failure`: 2/2 passed
  (`retrotests`, `snestests`).
- `snesretrotool.exe convert "<ROM>"`: 58 cache hits, 0 failed,
  `ReleaseSNES\Donkey Kong Country 2 [!].exe` ready.
- `ReleaseSNES\Donkey Kong Country 2 [!].exe --headless 3600`: exit code 0,
  `jit_failures=0`.

## Known open issues / scope limits

- Donkey Kong Country 2 and the SNES platform remain **experimental /
  Planned**, not supported. Validation covers boot, title, save/mode select,
  Gangplank Galleon map, the Pirate Panic level card and the first playable
  ship-deck scene with controls and audio level check; full level completion
  and later worlds were not validated here.
- Approximate CPU/frame timing shifts animation phase relative to Snes9x
  (about 62 frames by the deck at absolute frame 3600). Aligned comparisons
  are required; exact frame-for-frame timing is still open.
- Residual aligned-frame difference is Diddy's idle sprite pose and the linked
  dynamic OBJ VRAM tiles (`$3400-$36BF`), plus 1 byte in the HDMA wave table.
- Host audio uses a 44.1 kHz resampler versus Snes9x's 32,040 Hz output;
  waveform-level/timing equivalence is not claimed.
- PPU modes 2-6 completeness, mosaic, exact dot-level mid-frame timing,
  Super Metroid's top-strip defect and the full compatibility evidence standard
  remain outside this title's validated path (`docs/SNES.md`,
  `docs/SNES_GAMES.md`).
