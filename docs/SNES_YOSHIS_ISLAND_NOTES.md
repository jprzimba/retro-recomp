# Super Mario World 2: Yoshi's Island (U) (V1.0) - SNES Super FX/GSU baseline notes

**Status: experimental / Planned (not supported).** This document records the
GSU coprocessor baseline, conversion, title/intro/first-level validation and
reference comparisons for the user-supplied dump
`roms/Super Mario World 2 Yoshi's Island.smc`. It does not claim SNES platform
support; the platform and title remain planned/experimental under `AGENTS.md`
section 8 and `docs/SNES.md`. The ROM is user data and is never modified,
moved into the repository or committed.

## ROM and pipeline

- File: `roms/Super Mario World 2 Yoshi's Island.smc` (2,097,152 bytes, raw
  LoROM image, no copier header).
- SHA-256: `bd763c1a56365c244be92e6cffefd318780a2a19eda7d5baf1c6d5bd6c1b3e06`.
- Header at `$007FC0`: title `YOSHI'S ISLAND`, map mode LoROM, cartridge type
  `$15` (Super FX 2 / GSU-2), ROM size code `$0B` (2 MiB), SRAM code `$00`
  (none), region `$01` (USA), developer `$33`, version `$01`, checksum stored
  `5E32` (complement `A1CD`, pair OK), computed `5E32` match, native reset
  `$814F`, emulation reset `$8000`. Validation: **VALID**.
- Static 65C816 analysis: **COMPLETE**, 374 instructions, 55 block entries,
  884 code bytes, 0 indirect sites, 0 issues.
- Conversion/recompile: **OK**; the packaged build
  `ReleaseSNES/Super Mario World 2 Yoshi's Island.exe` is ready with the
  persistent cache
  `snes_cache/snes-cpu65c816-v1-x64-v3-bd763c1a56365c244be92e6cffefd318780a2a19eda7d5baf1c6d5bd6c1b3e06.snc`
  (110 cache hits on the conversion run, 0 failures). `kSnesCacheVersion`
  stays 3: the GSU state lives in `SnesMachine`, not in `SnesCpuState`, and no
  generated-code ABI or `.snc` format changed.

## Super FX / GSU baseline

`src/core/snes/gsu.h|.cpp` adds a dedicated Super FX / GSU-2 interpreter used by
the machine independently of the 65C816 frontend:

- CPU-visible GSU registers and cache RAM at `$3000-$32FF` (six system-bank
  mirrors), including SFR/SCMR/SCBR/CLSR/CFGR/PBR/ROMBR/RAMBR/CBR, R0-R15,
  PC start on the R15 high write, write masks, VCR read-only, and IRQ
  acknowledge on the upper SFR read.
- Shared 128 KiB GSU RAM: CPU system-bank `$00:6000-$7FFF` and `$70/$71`
  windows (`$72/$73` mirror), GSU-side `$70-$73` banks, plus LoROM GSU ROM
  banking and CPU Super FX `$40-$5F`/GSU-2 `$C0-$FF` linear ROM windows
  (`src/core/snes/bus.*`).
- GSU execution: IWT/IBT/LMS/LM/SMS/SM/SBK/LDW/LDW-byte/STW/STB/LDB,
  BCD/binary add/sub/cmp/add-carry/sub-carry, AND/OR/XOR/BIC, MULT/UMULT
  (register and immediate forms), Fmult/Lmult/SEX, shifts/rotates/swap/merge,
  ALT1/ALT2/ALT3/B flags, branches/loop/jump/link, cache, ROM buffer
  GETB/GETC, COLOR/CMODE/PLOT/RPIX screen modes 0-3, STOP/IRQ and CLSR/CFGR
  clock/cost selection.
- `src/core/snes/machine.*` advances the GSU continuously in CPU-cycle slices
  (`advanceGsu`, six master clocks per 65C816 cycle), including while the CPU
  is in WAI, and delivers the GSU IRQ through the 65C816 IRQ vector once it is
  unmasked. This avoids the old "only at scanline end" batch behavior and
  keeps the GSU deterministic relative to the CPU timeline.
- `prepareHdmaLineStates` now applies HDMA setup writes relative to the real
  HDMA start point at H-counter ~1106 (dot ~276) of each scanline
  (`hdmaStartOffset`/`hdmaStartCycle`), so a late `$420C` enable affects the
  next scanline instead of the current one. Yoshi's Island's title/story
  setup enables HDMA late in line V=12; this fixed a one-scanline-early
  title/story HDMA cut. The same file keeps the per-channel A2A/NTRL state
  machine and mid-visible-frame enable replay.
- Differential checks during development (standalone harnesses under
  `build/val_snes/`, not tracked): 20,000 sequential random GSU differential
  tests against the upstream `fxinst.cpp` reference passed, and replaying the
  B1EF and 8925 game tasks matched reference GSU registers/RAM exactly.

## Gameplay validation and input

The game boots from the Nintendo logo through the story pages to the title
screen, accepts Start to open the three-slot file menu (`PLAY WHICH FILE?`),
accepts A on `NEW` to enter the intro story pages, advances those pages with
A through the "Welcome To Yoshi's Island" transition, and reaches the first
playable Level 1-1 scene. A small first milestone was confirmed with the
following script in our emulator:

```
14050:5:4096,14400:5:128,15000:5:128,15600:5:128,16200:5:128,16800:5:128,
17400:5:128,18000:5:128,18600:5:128,19200:5:128,19800:5:128,20400:5:128,
21000:5:128,21600:5:128,22200:5:128,22800:5:128,23400:5:128,
24000:5:128,24500:60:256
```

(`4096` = Start, `128` = A/jump, `256` = Right; the script is split here for
readability only.) The equivalent reference script starts Start at frame
13850 and the file-select A at frame 14100, with the same later A/Right
schedule. After the story pages, Yoshi is controllable in Level 1-1:

- A jump at frame 24000 changes the frame around frame 24040 (jump pose,
  HUD/timer unchanged), and Right held from frame 24500 moves Yoshi into the
  next screen/branch by frame 24600, matching the same Snes9x state.
- An earlier held-Right run reached the in-level tutorial trigger area
  ("Grab baby Mario!" / "Throw eggs...") and the orange flower-field screen
  with countdown timer 3, matching the Snes9x capture at the aligned state
  (5,815 pixels >16, confined to animated foreground/background phase); the
  timer reaching 0 showed the expected baby-Mario kidnapping/game-over
  transition rather than a crash or freeze.
- All runs had 0 JIT compilation failures; the 65C816 JIT and reference
  interpreter share the same GSU/machine path, and the existing JIT
  differential/cache tests remain green.

## Snes9x 1.63 comparison

Reference: official Snes9x 1.63 libretro core (`1.63 af870e0`) driven
headlessly through `build/val_snes/s9x_headless.py`, RGB565 256x224 output,
60.0988 fps, 32,040 Hz audio. Our core's frame phase differs slightly because
the GSU is cycle-stepped per CPU slice rather than Snes9x's scanline-batched
model; aligned captures are compared at the closest game-state frame.

- Boot/static story screens: Nintendo logo and the static story pages match
  the Snes9x captures within RGB565 rounding (no missing tiles/palettes; the
  earlier text corruption was a GSU SMS PC-advance bug that is fixed).
- Title screen: our frame 14000 aligns with Snes9x frame 13810. The entire
  logo and island region (rows 112..223) is identical within **RGB565
  rounding: 0 pixels >4, max channel delta 2**; the 6,617 pixels >16 on the
  full frame are confined to rows 0..110 and are the animated cloud/water
  phase (the title logo/island itself matches Snes9x; the user also
  confirmed the logos match and sprites alternate).
- File menu: our frame 14500 aligns with Snes9x frame 14000; layout, three
  file slots, NEW icons, `PLAY WHICH FILE?` text, backdrop and island match,
  with 3,251 pixels >16 confined to the animated cloud/water phase.
- Level 1-1: idle frame 23000 differs by 954 pixels >16 (animation phase only);
  jump frame 24040 differs by 1,063 pixels >16; walk transition frame 24600
  differs by 2,747 pixels >16. The HUD, Yoshi/Baby Mario, terrain, pipes,
  clouds, flower field and tutorial message boxes all render as in Snes9x,
  with no missing tile/sprite layers.
- Audio: the SPC700/S-DSP audio path runs (45,196-byte IPL upload, active SPC
  execution, DSP nonzero samples; 25,000-frame run peak 16,358, RMS 1,133.41
  in the diagnostic report). Full waveform-level/RMS comparison against
  Snes9x is still pending for the experimental audio baseline.

## Tests and build

- New `tests/test_snes_gsu.cpp` (4 tests): GSU bus/ROM/RAM windows and
  register masks/start; arithmetic/ADD flags/signed MULT/SMS/LMS/STOP IRQ;
  PLOT/RPIX round-trip; CPU IRQ delivery through the 65C816 vector and upper
  SFR acknowledge.
- New in `tests/test_snes_ppu.cpp`:
  `snes_machine_hdma_enable_after_scanline_start_applies_next_line` drives a
  V+H timer IRQ at V=10, H=295 to enable HDMA after the line's HDMA start
  point and checks the first table write lands on row 12 (row 11 only reads
  the header), matching the late-enable timing rule.
- `build\Release\snestests.exe`: **108 tests passed** (103 prior + 5 new).
- `build\Release\retrotests.exe`: **163 tests passed**.
- `ctest --test-dir build -C Release --output-on-failure`: **2/2 passed**.
- Packaged smoke run: `ReleaseSNES\Super Mario World 2 Yoshi's Island.exe
  --headless 1000` logs `Native cache loaded: 110 blocks` and
  `Headless run: frames=1000 nonblack=29407 jit_failures=0
  audio_frames=738405`.
- `cmake --build build --config Release`: clean build, no new `/W4` warnings.

## Open issues and scope

- The SNES platform and this title remain **experimental / Planned**, not
  supported. Validation covers boot, title/file menu/input, intro pages and
  Level 1-1 entry plus idle/jump/right movement and the first tutorial
  triggers; the full level, boss, save files and SRAM persistence are not yet
  validated.
- GSU timing/scheduling differs in phase from Snes9x's batch model, so
  animation/fade/attract phase and a few HUD/particle frames differ; the
  static title/island and file-select/menu art match Snes9x within RGB565
  rounding. Only the Yoshi's Island Super FX 2 task set was exercised; other
  Super FX/Super FX 2 titles remain unvalidated.
- Known PPU/audio limitations from `docs/SNES.md` (PPU modes 2-6, mosaic,
  exact dot-level mid-frame timing, audio waveform/resampler validation)
  remain open. Validation evidence for this title is recorded in `docs/SNES.md`.
