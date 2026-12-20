# Super Street Fighter II: The New Challengers — SNES variant batch notes

**Status: experimental / Planned (not supported).** This document records the
conversion, headless validation and shared core fix for nine user-supplied
Super Street Fighter II: The New Challengers ROMs in `roms/` (region variants,
fan translations and one hack, plus one malformed dump). It does not claim
SNES platform support; the platform and every title remain planned/experimental
under `AGENTS.md` §8 and `docs/SNES.md`. The ROM files are user data and are
never modified, moved into the repository or committed.

## Batch scope and ROM results

Eight of the nine dumps reach the first fight (Ryu vs Ken/Ken's harbor stage
unless noted) with controls, active audio and Snes9x 1.63 parity; the ninth
`(E) [b1]` image is a malformed bad dump and is **not** a working ROM.

| ROM file in `roms/` | Raw image / cache SHA-256 | Region | Header/checksum | Analysis, native blocks |
|---|---|---|---|---|
| `Super Street Fighter II - The New Challengers (E) [f1].smc` | 4 MiB / `d602ad71e910d10ecacb3bd1ca2430a720e586de99ed6bfceb30c6056b874957` | Europe, PAL 50 Hz | stored `59AC` vs computed `5B8E` mismatch; VALID | 952 insns, 127 entries, 254 blocks, 30,896 bytes |
| `Super Street Fighter II - The New Challengers (E) [T+Ita0.93_blitz].smc` | 4 MiB / `442ca3b5acdd72907c46d3abad53d8f458bf7272b2deeeaac2ebd37795728194` | Europe, PAL 50 Hz | stored `59AC` vs computed `F790` mismatch; VALID | 950 insns, 127 entries, 254 blocks, 30,812 bytes |
| `Super Street Fighter II - The New Challengers (E) [T+Spa095_Juanjo].smc` | 4 MiB / `7221bf498929845361d93b75840ea61c43789b44bf01b0a25eeb54f85b54ef31` | Europe, PAL 50 Hz | stored `59AC` vs computed `FAC4` mismatch; VALID | 950 insns, 127 entries, 254 blocks, 30,812 bytes |
| `Super Street Fighter II - The New Challengers (E) [T+Spa100_Chilensis].smc` | 4 MiB / `633a85d500517ddd230debc632ccb99c02793250c72f4e00ede576a5d32c2108` | Europe, PAL 50 Hz | stored `59AC` vs computed `F473` mismatch; VALID | 950 insns, 127 entries, 254 blocks, 30,812 bytes |
| `Super Street Fighter II - The New Challengers (J).smc` | 4 MiB / `7033f0bad0f2b5bcbb57d9102fdfff36dcff378981f5e5c0767b0f7417ce12db` | Japan, NTSC 60 Hz | stored/computed `0321` match; VALID | 950 insns, 127 entries, 254 blocks, 30,812 bytes |
| `Super Street Fighter II - The New Challengers (U) [h1].smc` | 4 MiB / `6b8ae786c027ba523cf8c7da2c509810e468b23d553b001831e9c34040cf3996` | USA, NTSC 60 Hz | stored `610A` vs computed `6055` mismatch (`0xB5` = 9 patched bytes); VALID | 954 insns, 128 entries, 256 blocks, 31,000 bytes |
| `Super Street Fighter II - The New Challengers (U) [T+Fre].smc` | 4 MiB / `28e213efea0e129a3a600be33603ffb19a5182382e09f7170906e64011377002` | USA, NTSC 60 Hz | stored/computed `03CF` match; VALID | 954 insns, 128 entries, 256 blocks, 31,000 bytes |
| `Super Street Fighter II - The New Challengers (U).smc` | 4 MiB / `d17cb5c73174060fcbd9cba6c705643f19c3b8be24d0f7ee43aee674ff1ea38e` | USA, NTSC 60 Hz | stored/computed `610A` match; VALID | 954 insns, 128 entries, 256 blocks, 31,000 bytes |
| `Super Street Fighter II - The New Challengers (E) [b1].smc` | 4,195,328-byte malformed image / `37ac3e9728082a3b2d2596bf92ff377c4bbbc37e75c99f4b7c753a97d595e8b2` | header says Europe | stored `59AC` vs computed `2C14` mismatch | analysis COMPLETE but **unusable bad dump** (see below) |

All eight working dumps convert with analysis COMPLETE (0 issues, 3 indirect
sites), 0 JIT compile failures and packaged executables of 4,894,288 bytes;
reconversion uses the raw-image SHA-256 keyed `.snc` cache with 254 or 256
block hits. The European variants are 4,194,816-byte files with a 512-byte SMC
copier header stripped by the tool; the Japanese and clean USA dumps are raw
4 MiB images; the French translation is a 4,194,816-byte header-bearing image
whose stripped cache key is shown above.

Notes on the individual variants:

- **`(E) [f1]`** differs from the older canonical European dump
  (`Street Fighter II - The New.smc`, `docs/SNES_SSF2NEW_NOTES.md`) by three
  bytes at raw `$FFB0-$FFB2`: the FastROM store (`STA $420D`) is replaced by
  NOPs, so the checksum warning is expected and the extra instructions/blocks
  come from that patched boot code. The old `y=158` HDMA scanline artifact is
  absent; frame 4320 matches Snes9x exactly within RGB565 rounding.
- **`(E) [T+Ita0.93_blitz]`, `(E) [T+Spa095_Juanjo]`,
  `(E) [T+Spa100_Chilensis]`, `(U) [T+Fre]`** are fan translations. Their
  header checksum mismatch on the European images is a warning only (the
  patch changes ROM content without updating the stored checksum); each raw
  hash has its own `.snc` cache key, so they cannot collide with the untouched
  European dump. Italian (`INIZIA GIOCO`, `SUPER BATTAGLIA`, `PREMI`),
  Spanish (`INICIAR`, `SUPER BATALLA`, `MODO ARCADE!`, `MODO VERSUS!`,
  `GRUPO BATTLE`, `PRESIONA`) and French text render cleanly with no
  corrupted or missing glyphs.
- **`(U) [h1]`** is a 9-byte hack of the clean USA dump in five ranges: four
  `BF 00` -> `80 12` (`BRA +$12`) branches at `$C0:140A`, `$C1:9CAC`,
  `$C1:B2D3` and `$C7:A92C` skipping SRAM-writability probes/flag sets, plus
  one non-code byte at `$D5:15D5` (`29` -> `28`). The title/text/header are
  unchanged, and no hack-specific rendering anomaly was observed against
  Snes9x. Its timing phase changes the CPU-selected opponent; the validation
  aligned Snes9x by pressing A at frame 3599 to select Fei Long as our JIT
  does. One dynamic result difference was recorded: our Fei Long guards the
  validation Hadouken (chip damage, no score) while Snes9x's CPU takes the
  hit; this is the known CPU-AI/timing phase class, not a control/rendering
  failure.
- **`(E) [b1]`** is an invalid overdump, not a header-layout quirk. It has no
  copier header (its `0x400400` size is a multiple of 1024, so the tool treats
  the whole file as payload) and consists of the `[f1]` payload with two
  512-byte metadata/chunk blocks inserted at `0x180000` and `0x300200`,
  shifting banks `$D8-$FF`; the header is structurally valid but the computed
  checksum is `2C14` versus stored `59AC`. Our core renders only the static
  Capcom copyright screen (3,757 non-black pixels, identical from frames
  60-3000) and hangs in the SPC700 upload handshake wait at `$C0:0AF1`
  (`CMP $2140; BNE $0AF1`) with silent audio; Snes9x 1.63 auto-detects
  `Map_ExtendedHiROMMap` and outputs all-black frames/zero audio through frame
  4500, including with the navigation script. Plain header stripping cannot
  fix it, and no repaired image was produced or committed. It is documented as
  unsupported/invalid and is not listed among the working ROMs in
  `docs/SNES_GAMES.md`.

## Shared core fix: hardware interrupt entry cycles and the bottom letterbox row

The validation exposed an intermittent rendering defect shared by the
European, USA and Japanese variants of this game (and the same class as the
known one-scanline JIT/interpreter letterbox boundary): during the first fight
the bottom active scanline `y=214` was black on a fraction of frames
(pre-fix sweeps: 9/71 frames on `(E) [f1]` and 10/91 on `[T+Ita0.93_blitz]`,
25/75 sampled on clean `(U)`, 10/81 on `[T+Spa095_Juanjo]`, 10/100 on
`[T+Spa100_Chilensis]`, 46/156 on `(J)`, 26/81 on `(U) [h1]` and 30/78 on
`(U) [T+Fre]`), while Snes9x 1.63 renders the stage backdrop on row 214 on
every frame. The rest of the 57,344-pixel frame matched Snes9x within RGB565
rounding; the affected frames reported `Active display: rows 22..213` instead
of `rows 22..214`.

The game splits its display band with a 65816 H/V-IRQ handler at `$C0:04C0`:
the state machine schedules an H/V timer IRQ at V=22/H=160 to turn the display
on (`STA $2100` at `$C0:0506`, state 2) and at V=215/H=168 to force blank
(`STA $2100` at `$C0:0524`, state 3), then returns. On hardware, taking an
NMI/IRQ pushes the interrupt frame and fetches the vector, costing 7 cycles in
emulation mode and 8 cycles in native mode. `snesCpuNmi`/`snesCpuIrq` in
`src/core/snes/cpu/interp.cpp` executed the interrupt frame without adding those
cycles, so the handler's `INIDISP=$80` store was timestamped a few dots early.
When it landed just before the modelled dot-274 HBlank cutoff at the top of
line V=215, the per-scanline replay (`prepareHdmaLineStates`,
`cpuWriteEndCycle`) applied force-blank to the whole of output row 214 instead
of starting it on the next line. Snes9x's cycle-accurate scheduling always
places the store after the line's visible pixels, so Snes9x keeps row 214.

Fix (`src/core/snes/cpu/interp.cpp`): charge the 7-cycle emulation / 8-cycle native
hardware interrupt-entry cost in `snesCpuNmi` and `snesCpuIrq` (updating both
`cycles` and `totalCycles`). Software `BRK`/`COP` continue to use the decoder's
existing 8-cycle charge exactly once. The generated-code ABI, `SnesCpuState`
layout and `.snc` cache format are unchanged, so `kSnesCacheVersion` stays 3.
Regression test: `snes_cpu_hardware_interrupt_entry_cycles` in
`tests/test_snes_cpu.cpp` checks emulation NMI/IRQ (+7), native NMI/IRQ (+8)
and that BRK still totals 8 cycles.

Post-fix verification:

- The nine previously affected `(E) [f1]` frames (`4265, 4280, 4309, 4310,
  4312, 4313, 4329, 4330, 4332`) all now report `Active display: rows 22..214`.
- The clean `(U)` frames `4302` and `4308` (previously black row 214) now
  report `rows 22..214`.
- A central final pass re-copied the fixed build into all eight working run
  roots, reconverted each ROM (254/256 cache hits, 0 failures), ran each
  packaged executable with `--headless 4500`, and ran `snesretrotool frames`
  at fight frames 4320 and 4330. Every packaged run exited 0 with
  `jit_failures=0` and active audio, and every checked frame reported
  `rows 22..214 (193 lines)` with 0 JIT failures:

  | Variant | Cache hits | `--headless 4500` non-black / audio frames | frames 4320/4330 active band |
  |---|---|---|---|
  | `(E) [f1]` | 254 | 20,640 / 3,969,078 | rows 22..214 |
  | `(E) [T+Ita0.93_blitz]` | 254 | 20,640 / 3,969,078 | rows 22..214 |
  | `(E) [T+Spa095_Juanjo]` | 254 | 20,640 / 3,969,078 | rows 22..214 |
  | `(E) [T+Spa100_Chilensis]` | 254 | 20,640 / 3,969,078 | rows 22..214 |
  | `(J)` | 254 | 49,152 / 3,312,988 | rows 22..214 |
  | `(U) [h1]` | 256 | 49,048 / 3,313,067 | rows 22..214 |
  | `(U) [T+Fre]` | 256 | 49,399 / 3,312,710 | rows 22..214 |
  | `(U)` | 256 | 49,399 / 3,313,049 | rows 22..214 |

  The `--headless 4500` non-black/audio-frame counts differ between PAL and
  NTSC variants because frame count maps to different elapsed game time and
  the 4500th frame is a dynamic fight/animation phase; all runs kept active
  audio and zero JIT failures.
- Regression sanity checks on earlier batches with the fixed core: the static
  title frames of `Street Fighter II - The New` (frame 1750) and
  `Street Fighter Alpha 2 (U) [!]` (frame 1400) still match Snes9x 1.63 with
  0 pixels >4 and max channel delta 2 (RGB565 rounding).

## Per-variant validation evidence

Reference: official Snes9x 1.63 libretro core (`1.63 af870e0`, RGB565 output)
driven headlessly through `build/val_snes/s9x_headless.py`, matching the
process used for previous SNES batches. All variants use the same navigation
script from `docs/SNES_SSF2NEW_NOTES.md`:

```
1650:5:0x1000,2200:5:0x1000,2600:5:0x1000,3600:5:0x0080
```

- **`(E) [f1]`** — PAL, ~1 frame ahead of Snes9x after the round intro. Boot,
  title, mode select, select roster, static VS, pre-banner fight 4260 and
  first fight 4320/4360/4370 match Snes9x with 0 pixels >4 (max delta 2, raw
  max 2); ours frame 4300/4360/4370 equals Snes9x 4301/4361/4371 exactly
  modulo RGB565 rounding. Right, A, Up and Hadouken inputs were verified
  (A tap at 4365: 1,566 px localized Ryu diff, matching Snes9x's 1,566 px and
  same bbox; Hadouken produces the blue projectile and `FIRST ATTACK 5000` hit
  sequence). Audio 4500-frame nav capture: ours 44.1 kHz peak 15,566 RMS
  1,261.87 vs Snes9x 32,040 Hz peak 15,493 RMS 1,269.32 (RMS ratio 0.9941,
  peak 1.0047, 0 clipped/dropped). JIT vs `--interp` at title 1750 is
  pixel-identical; `--interp` shows the known one-scanline active-band
  boundary shift.
- **`(U)`** — NTSC. Bare script picks Ryu vs Ken in our JIT; Snes9x's bare
  script picks Dee Jay, and adding an A tap at 3603 makes Snes9x pick Ken and
  harbor, after which boot/legal text, title, mode select, VS 3950, ROUND 1
  4292->4299, neutral fight 4320->4326/4340->4345/4400->4405 and FIGHT frames
  match with 0 pixels >4 (raw max 2, max delta 0 after RGB565 rounding). Right,
  Left, Up, A/B/Y/X and Hadouken controls were verified (first Right effect
  4436 vs Snes9x 4442 equivalent; Hadouken hit at 4466 with `FAST ATTACK
  5000` HUD). Audio: ours 44.1 kHz peak 25,769 RMS 1,734.92, nonzero 83.47%
  vs Snes9x 32,040 Hz peak 24,582 RMS 1,749.75, nonzero 66.38% (RMS ratio
  0.9915, peak 1.048; windowed ratios 0.97-1.01; silent title windows in both;
  0 clipped/dropped, plus an inaudible ±1-4 LSB silence residue in ours).
  Title 1750 JIT/interp differ by 0 pixels; interpreter selects a different
  opponent/stage but both enter playable fights with 0 failures.
- **`(E) [T+Ita0.93_blitz]`** — PAL. The bare script already selects Ryu vs
  Ken in both engines. Boot, title/menus (1800-2450), select (2750-3800), VS
  4000 and neutral fight 4260/4300/4320/4360/4370 match Snes9x with 0 pixels
  >4 (max delta 2; aligned attract frames 500-1500 likewise); fades/blink and
  post-4400 dynamic AI/HDMA bob phases differ only by animation phase. Italian
  translation glyphs render cleanly. Right/Left/A controls verified (Right
  4360: 2,435 px total = 2,179 + 256 row-214; A tap 4365: 1,566 px non-row214,
  matching Snes9x's bbox). Audio nav+fight: ours peak 23,115 RMS 1,321.85 vs
  Snes9x peak 18,731 RMS 1,332.75 (RMS ratio 0.9918, duration ratio 1.0002).
  Title 1800 JIT/interp are pixel-identical with 0 failures.
- **`(E) [T+Spa095_Juanjo]`** — PAL. Title/menus/select/VS/ROUND 1/first fight
  match Snes9x with 0 pixels >4 (max delta 2); the countdown-digit box aligns
  to Snes9x 3748, and the round-intro sweep 4260-4340 aligns within 0-1 frame
  (only the `START` blink phase differs). Spanish text renders cleanly; the
  translation leaves some strings (`PLAYER SELECT`, `START`, `ROUND 1`,
  `FIGHT`, `FIRST ATTACK`) in English exactly as Snes9x does. Right/A/Hadouken
  controls verified (A tap 4365: 1,566 px, same bbox as Snes9x; Hadouken hit
  and knockdown by 4500). Audio: nav-only ours peak 15,271 RMS 1,262.59 vs
  Snes9x peak 15,493 RMS 1,269.32 (ratio 0.9947); with Hadouken ours peak
  23,115 RMS 1,321.85 vs Snes9x peak 18,731 RMS 1,332.75 (ratio 0.9919).
  Extra 7000-frame packaged `--headless` run exits 0 (`jit_failures=0`,
  `audio_frames=6,174,362`). Title 1750 and mode select 2500 JIT/interp are
  pixel-identical.
- **`(E) [T+Spa100_Chilensis]`** — PAL. Boot/title/etc. static screens,
  select 2800/3400, VS 4110 and static fight 4241/4320 match Snes9x with 0
  pixels >4 (max delta 2; VS 4110 pixel-identical, 0 diff); aligned action
  frames (Right 4358/4359, A-tap 4364/4365, Hadouken startup 4368/4369) also
  match. Only `PRESS START` blink phase accounts for 7/100 localized frames in
  the 4241-4340 window (83/100 exact). Right/A/Hadouken controls verified
  (Right 4358: 1,799 px bbox matching Snes9x 4359; A tap 4364: 1,566 px; both
  show `FIRST ATTACK 5000/3000`). Audio 4500 frames: RMS 1,321.85 vs 1,332.75
  = 0.9918x, peak 23,115 vs 18,731, nonzero 65.36% vs 65.23%, 0 clipped/dropped.
  Title 1750 JIT/interp pixel-identical; `--interp` shows the known
  one-scanline active-band shift.
- **`(J)`** — Japan NTSC. Our JIT selects Ryu vs Fei Long; the same bare
  script makes Snes9x pick Dee Jay, while adding an A tap at frame 3611 makes
  Snes9x pick Fei Long and gives same-content comparisons. Boot, title, mode
  select, select, VS and fight frames match Snes9x (e.g. our frame 4320 vs
  Snes9x 4355: 0 differing pixels; aligned title/mode-select/VS: 0). Gameplay
  inputs are accepted from ~4393/4394; Right walk (4404: 2,055 px, bbox
  x55..100,y117..196; 4420: 3,547 px) and A attack (4406: 1,408 px, bbox
  x58..95,y116..194) match Snes9x at its aligned +36-frame window. Audio:
  nav-only RMS 1,340.29 vs 1,334.58 (ratio 1.0043); with fight actions RMS
  1,354.13 vs 1,346.94 (ratio 1.0053); 0 clipped/dropped, game-authored
  silence on title/mode-select preserved in both. Title 2200 and mode select
  2300 JIT/interp are 0-diff and match Snes9x; frame 3000 interpreter shows
  the known 1-line band shift (rows 21..213 vs JIT 22..214) plus interior
  blink phase. Our JIT runs ~35-36 frames ahead of Snes9x by fight start.
- **`(U) [h1]`** — USA NTSC, 9-byte hack (see above). With Snes9x pressing A
  at 3599 to match Fei Long, aligned key screens and static fight poses
  (boot text, CAPCOM logo, intro portraits, title, mode select, select, VS,
  ROUND 1/BATTLE 01, FIGHT/BATTLE 01, idle fight, selection fades) match with
  0 pixels >4 and max delta 0; intro portraits are ~9 frames ahead and the
  fight ~4 frames ahead. Right/A/Hadouken controls verified: effects at 4360
  (3,351 px, bbox x55..199,y108..196, walk continues), A tap 4440:4 first
  effect 4443 (1,251 px then 1,408 px),
  Hadouken 4466-4500; aligned controls equal Snes9x frames exactly (ours
  f4364 == Snes9x f4368, f4444/f4446 == Snes9x f4448/f4450, f4450 == Snes9x
  f4451-4453, 0 diff). Audio 4500 frames: ours 44.1 kHz peak 26,005 RMS
  1,743.03 nonzero 84.41%, 0 clipped, 0 dropped vs Snes9x 32,040 Hz peak
  24,890 RMS 1,762.47 nonzero 67.80% (RMS ratio 0.9890, peak 1.0448).
  Title 1750 JIT/interp 0 pixels differ, 0 JIT failures.
- **`(U) [T+Fre]`** — USA NTSC French translation. Bare script picks Ryu vs Ken
  in our JIT; Snes9x with A at frame 3603 also picks Ken and matches. Aligned
  key screens (boot/legal, CAPCOM logo, title, mode select, select, VS,
  ROUND 1, neutral fight, FIGHT, controls) are pixel-identical within RGB565
  rounding (0 pixels >4, max delta 0); French text renders cleanly. Controls
  verified: Right first effect 4435 (1,799 px, bbox `[58,116,98,196]`,
  matching Snes9x 4442), A tap ours 4442 matches Snes9x 4449 exactly,
  Hadouken hits at 4466 with HUD `2 HIT`/`3500`/`1P 5000` and damage bar
  (Snes9x equivalent ~4468-4470). Audio: ours 44.1 kHz peak 25,769 RMS
  1,734.92, 0 dropped vs Snes9x 32,040 Hz peak 24,582 RMS 1,749.75 (RMS ratio
  0.9915, peak 1.0483), active through intro/select/VS/fight with no
  unintended silent windows. Title 1750 JIT/interp pixel-identical; the
  interpreter shows the known 1-line band shift and picks Dee Jay while JIT
  picks Ken (known shared selection drift), both entering playable fights with
  0 failures.

## Build, tests and packaged checks

- `cmake --build build --config Release` (MSVC x64, `/W4`): clean, no new
  warnings.
- `build\Release\snestests.exe`: **102 tests passed** (101 prior + new
  `snes_cpu_hardware_interrupt_entry_cycles`).
- `build\Release\retrotests.exe`: **163 tests passed** (Mega Drive regression).
- `ctest --test-dir build -C Release --output-on-failure`: **2/2 passed**
  (`retrotests`, `snestests`).
- All eight working variants: packaged `ReleaseSNES\...exe --headless 4500`
  exits 0 with `Native cache loaded: 254/256 blocks`, `jit_failures=0`, active
  audio (table in the shared-fix section). The invalid `[b1]` dump's generated
  test executable freezes on the copyright screen and is not a working build.

## Known open issues / scope limits

- The SNES platform and every title (including these eight variants) remain
  **experimental / Planned**, not supported. Validation covers boot, title,
  mode select, character select, VS, first fight and representative controls
  (movement, attack, special Hadouken), audio level/activity and packaged
  headless smoke; later rounds, other characters/stages, full matches and
  saved-state/SRAM behavior were not validated here (these carts have no SRAM).
- Approximate CPU/raster timing causes 1-36-frame game phase leads over Snes9x
  (varying by ROM/region), dynamic CPU AI/RNG/opponent selection and fade/blink
  phases differ, and background HDMA bob animation can drift by one animation
  pixel phase after the early fight. Snes9x opponent selection with the bare
  navigation script can differ from our JIT; align input timing (as recorded
  per variant above) for same-opponent comparisons.
- The JIT/interpreter letterbox boundary still differs by one scanline in the
  reference `--interp` path (for example rows 21..213 vs JIT/Snes9x 22..214)
  because the interpreter timestamps writes at instruction start while JIT
  blocks charge base cycles at block entry. The packaged JIT path is stable
  after the interrupt-entry fix; this interpreter boundary difference and
  interpreter-vs-JIT dynamic opponent/RNG drift remain open.
- Host audio uses a 44.1 kHz resampler versus Snes9x's 32,040 Hz output; RMS
  matches within ~1% and peaks within ~5% (with the known Hadouken capture
  peaks), but waveform/pipeline timing is not validated (`docs/SNES_AUDIO.md`).
  Ours has an inaudible ±1-4 LSB residue in game-authored silent windows.
- `[b1]` is an unusable malformed dump (two mid-image 512-byte inserts shifting
  the upper banks, checksum `2C14` vs `59AC`); it fails in both our core and
  Snes9x and is kept out of the working ROM list.
- PPU modes 2-6 completeness, mosaic, dot-level mid-frame timing and Super
  Metroid's top-strip defect remain outside this batch's validated path
  (`docs/SNES.md`, `docs/SNES_GAMES.md`).
