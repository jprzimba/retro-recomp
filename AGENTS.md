# AGENTS.md — Development Instructions

This file is mandatory reading for any AI agent or developer modifying the
project. It describes the architecture, standards, and rules that keep the
recompiler genuine and testable.

## 1. Mission

**Retro Recomp** is a multi-platform retro recompiler for PC: its goal is to
add support for multiple retro platforms over time, translating each
platform's guest CPU game code into native host machine code and running it
against a model of the original hardware.

The project began as a Sega Mega Drive → Windows x86-64 recompilation system,
and that pipeline is the first — and currently only — implemented platform.
Shinobi III is its primary compatibility target. Native execution means
translating guest instructions into host machine code; an interpreter must not
be substituted for the recompiled main CPU path on any platform.

Expanding to a new platform does not relax any rule in this document. A
platform, guest CPU, host backend, or hardware feature is only *supported*
when it is implemented and validated (test, trace, or measured output; see
§8); until then it must be described as planned or unsupported, in code
comments, documentation, and reports alike. The Super Nintendo core is being
built as a **separate `snescore` library** (`src/core/snes/`, its own `SNESROM1`
trailer and `.snc` cache) so Mega Drive behaviour, caches and Release
packaging are untouched; its pipeline now runs end to end experimentally but
stays described as planned/unsupported until audio, PPU accuracy and Snes9x
compatibility evidence exist (`docs/SNES.md`). The
PlayStation core is likewise a **separate `psxcore` library**
(`src/core/psx/`, its own `PSXCD100`/`PSXCD200` disc trailer, `.psxc` cache, `psxgame`
host and `ReleasePSX/` folder); it boots Crash Bandicoot through a real BIOS
experimentally but remains planned/unsupported and requires a user-supplied
BIOS and further hardware/compatibility evidence (`docs/PSX.md`). Each
platform core
has its own directory: the Mega Drive core lives in `src/core/megadrive/`, the
SNES core in `src/core/snes/`, the PlayStation core in `src/core/psx/` and the
experimental Master System core in `src/core/mastersystem/`;
`src/common/` holds only platform-neutral helpers
(types, logging, paths, SHA-256, CRC-32, ROM console identification). The
executables/library were
renamed from their legacy `md*` names to `retrocore`, `retrolauncher`,
`retrogame`, `retrotool`, and `retrotests` together with the Retro Recomp
rename. Deliberately kept for compatibility: the `.mdc` cache extension,
the `MDROM1` trailer, and the `MD_*` diagnostic environment variables —
renaming those is a format/interface change, not a cosmetic one (§3, §5).

## 2. Before modifying code

1. Inspect the existing implementation and tests first.
2. Read the relevant document under `docs/` — for platform work, that
   platform's hardware/CPU/compatibility documents, not another platform's.
3. Reproduce the current behaviour with `retrotool` or `retrotests` (Mega Drive
   pipeline today; a new platform needs equivalent tooling covered by the
   same rule).
4. Identify whether a change affects the generated-code ABI, cache format,
   the guest CPU state layout (e.g. `M68KState` on the Mega Drive pipeline),
   or a platform's hardware model.
5. Make the smallest coherent change; compile and test immediately.

Do not delete or rewrite files you do not understand. The ROM is user data and
must never be modified, moved into the repository, or committed.

## 3. Build and test requirements

- Windows x64, MSVC C++20, CMake 3.25+.
- Build with `compile.bat` or:
  ```bat
  cmake --build build --config Release
  ```
- Run `build\Release\retrotests.exe` after every major change; SNES changes
  also run `snestests.exe`, and PlayStation core changes run `psxtests.exe`.
- A change to semantics requires a test. Prefer differential tests against the
  IR interpreter for new JIT behaviour.
- Keep the build warning-free under `/W4`. Do not silence warnings that indicate
  real bugs.
- Never commit without explicit authorization from the user.

## 4. C++ conventions

- Standard: C++20. No compiler-specific extensions except Win32 APIs.
- Namespace `RetroRecomp`; submodules `RetroRecomp::m68k`, `RetroRecomp::ir`,
  `RetroRecomp::x64` (Mega Drive) and `RetroRecomp::snes` (Super Nintendo core).
- Directory layout: each platform core lives under `src/core/<platform>/`
  (`src/core/megadrive/` for the Mega Drive: ROM container, recompiler, hardware
  and runtime; `src/core/snes/` for the SNES core). `src/common/` holds only
  platform-neutral helpers. New platforms add a sibling directory; do not mix
  another platform's files into `src/core/megadrive/` or `src/core/snes/`.
- Types: `u8/u16/u32/u64/s8/...` from `common/types.h`.
- Classes: `PascalCase`; functions/variables: `camelCase`; members end with `_`.
- Prefer `const`, `constexpr`, and `[[nodiscard]]` where meaningful.
- Do not use exceptions for emulation control flow. Use explicit status values.
- Avoid hidden allocations in hot paths. The emulation loop and rendering path
  should not allocate per frame.
- Comments must be in English and explain hardware/ABI decisions, not trivial code.

## 5. Recompiler rules

These rules are written against the current pipeline (68000 guest → IR →
Windows x86-64 host, the Mega Drive platform). The principles generalise to
every future guest CPU / host backend pair; the concrete 68000/x64 details
below bind the current backend until a second one exists.

- Each guest CPU gets its own decoder, disassembler, analysis, architectural
  state, and IR lowering. Mega Drive:
  `src/core/megadrive/recompiler/m68k/` (today's only implemented CPU). SNES
  (planned, separate core): `src/core/snes/cpu/` for the 65C816 - it must not be
  encoded into the 68000 modules, and no guest CPU may be documented as
  supported before its decoder, reference interpreter, and
  JIT-versus-interpreter differential tests exist. PlayStation (experimental,
  separate core): `src/core/psx/cpu/` for the MIPS R3000A + GTE, with its own
  JIT and `.psxc` cache keying.
- A new platform's native path follows the Mega Drive pattern: ROM
  validation → static analysis → IR → reference interpreter → native backend
  → persistent cache → hardware model → compatibility evidence
  (`docs/ROADMAP.md`). Skipping the interpreter/differential-test step is
  not allowed; it is what makes JIT claims testable.
- The decoder is the single source of truth for instruction encodings.
- Never silently ignore an unsupported instruction. Either implement it, or
  report it in the analysis/coverage report and raise the correct exception at
  runtime.
- IR must stay architecture-independent. Do not leak x86 register numbers into
  the IR.
- Flags are architectural state. Any change to flag semantics must be tested for
  8/16/32-bit operands, including X, Z-on-clear rules for ADDX/SUBX/NEGX and BCD.
- Effective addresses, especially `(d8,An,Xn)` and `(d8,PC,Xn)`, must respect the
  68000 index-size bit: `.W` sign-extends the low 16 bits; `.L` uses all 32 bits.
- Postincrement/predecrement must use the correct byte/word/long increment and
  A7 byte alignment (2 bytes).
- MOVEM uses contiguous slots for set mask bits, not `bitIndex * size` offsets.
  Predecrement uses the reversed mask layout.
- JIT blocks may be entered only at valid instruction boundaries.
- The generated-code ABI is:
  - Microsoft x64 calling convention
  - `void block(M68KState*)`
  - state pointer passed in RCX and retained in R15
  - R12/R13 preserved by generated code
  - helper calls use the standard Windows x64 ABI
- Any change to the state layout, helper ABI, or code generation must bump
  `kRecompilerCacheVersion` in `src/core/megadrive/recompiler/jit.h`. A future
  platform or
  host backend needs its own cache keying/versioning (platform + guest state
  + host backend, not ROM hash alone) so its entries can never be served to
  another platform's pipeline.

## 6. Cache rules

- Cache entries are keyed by ROM SHA-256 and validated by version, state size,
  ROM size, entry CRC-32, and a RET structural check. (Today every entry is
  a Mega Drive/68000 block; a future platform must key entries by platform
  and guest state as well, per §5, and must never serve another platform's
  entries.) The experimental SNES and PSX cores follow this rule with separate
  `snes_cache/*.snc` and `psx_cache/*.psxc` directories, cache keys embedding
  platform/guest-state/backend/version, and separate `SNESROM1` / `PSXCD100`/`PSXCD200`
  trailers.
- Never execute a cache entry that fails validation.
- Cache failures must fall back to compilation, not crash.
- When changing generated code, invalidate older caches by bumping the version.

## 7. Hardware rules

The rules below describe the currently implemented platform, the Sega Mega
Drive. A new platform must add its own hardware rules and its own document
under `docs/` before hardware code is written, and must not silently reuse
Mega Drive addresses, timings, or device models.

- Bus accesses must mask to the 24-bit 68000 address space.
- ROM is read-only; writes are ignored.
- Work RAM is 64 KB at `0xFF0000`, mirrored through `0xE00000-0xFFFFFF`.
- Z80 RAM is 8 KB at `0x0000-0x1FFF` in Z80 space.
- The Z80 must be reset when the 68k asserts the reset line, and must start at
  `$0000` when reset is released.
- VDP DMA source region selection uses register 23. RAM-region DMA uses the low
  16 bits with the appropriate RAM base.
- Interrupts: vector 28 = HInt (level 4), vector 30 = VInt (level 6), priority
  follows the 68000 interrupt mask.
- Timing may be approximate only where documented. Do not change timing without
  updating the performance/compatibility docs.

## 8. Documentation rules

- All documentation, comments, commit messages, and reports must be in English.
- The project is **Retro Recomp**, a multi-platform retro recompiler for PC.
  Project-wide documents (`README.md`, this file, `docs/ARCHITECTURE.md`,
  `docs/BUILD.md`, `docs/ROADMAP.md`) describe that goal and must always
  distinguish implemented platforms from planned ones.
- Platform-specific documents describe one platform/backend only and must
  say so (today: `docs/MEGA_DRIVE_HARDWARE.md`, `docs/M68K.md`, `docs/VDP.md`,
  `docs/Z80.md`, `docs/AUDIO.md`, `docs/NATIVE_CODE_GENERATION.md`, and the
  Mega Drive measurements in `docs/PERFORMANCE.md`; the experimental Master
  System core is documented in `docs/SMS.md`). A future platform gets
  its own documents; Mega Drive documents are never silently re-scoped to it.
- Update `docs/COMPATIBILITY.md` whenever an instruction, hardware feature, or
  known limitation changes. `docs/COMPATIBILITY.md` is the Mega
  Drive platform's evidence today; a new platform's evidence goes in its own
  clearly labelled section/document, with the same evidence standard. The
  SNES core's documents are `docs/SNES.md`, `SNES_ARCHITECTURE.md`,
  `SNES_CPU.md`, `SNES_PPU.md`, `SNES_AUDIO.md`, `SNES_F_ZERO.md`,
  `SNES_DKC1_NOTES.md`, `SNES_DKC2_NOTES.md`, `SNES_SF2WW_NOTES.md`,
  `SNES_SF2T_NOTES.md`, `SNES_SSF2NEW_NOTES.md`, `SNES_SSF2NC_NOTES.md`,
  `SNES_SF2FA_NOTES.md`, `SNES_SFA2_NOTES.md`, `SNES_SF_BARS_NOTES.md`,
  `SNES_SMAS_NOTES.md`; they describe only the SNES platform.
  The PlayStation core's documents are `docs/PSX.md` and
  `docs/PSX_ARCHITECTURE.md` (plus `src/core/psx/THIRD_PARTY_NOTICES.md`); they
  describe only the experimental PSX platform.
- Do not claim support without implementation and evidence (test, trace, or
  measured output). This applies to whole platforms as much as to single
  instructions: "planned" is the correct word until the pipeline in §5 runs
  end to end on real ROMs.
- Keep `README.md`, `AGENTS.md`, and `docs/` synchronized with code.

## 9. Performance rules

- Target 59.92 Hz presentation; do not speed up game logic to fake 60 FPS.
- Measure before optimizing. `retrotool boot` reports frames/second and
  `retrotool steps/diff` report JIT statistics.
- Do not allocate in the frame loop. Reuse buffers.
- Multithreading is allowed only with a clear benefit and correct synchronization
  (audio thread, launcher worker, game thread). The 68000 and VDP timeline must
  stay deterministic.
- VSync presentation is optional; frame pacing must be independent of the host
  refresh rate.

## 10. Current status

This section is the evidence record for Retro Recomp's first platform, the
Sega Mega Drive — still the only **validated** retro platform. The multi-platform
goal (§1) is documented intent: the **Super Nintendo** core exists as a
separate `snescore` library with its own ROM container, 65C816 frontend,
baseline native x64 JIT and `.snc` cache, experimental PPU/APU/DMA machine
(including windows, colour math, general per-line HDMA register updates,
PAL/NTSC timing, reverse B-bus DMA and self-modifying-WRAM block
invalidation), `snesgame` host (settings.ini, centered/resizable window,
F2 Extras settings panel, separate SNES controller bindings and game IDs,
icon, `--headless` smoke mode) and `ReleaseSNES/` packaging (tested by 121
`snestests`), with an experimental SPC700/S-DSP audio baseline (music/SFX
work and full-scale BRR/Gaussian DSP RMS now matches Snes9x 1.63 within ~1-2%
on the current batch, though exact pipeline timing, resampler quality and
waveforms are not yet fully validated) and lacking complete
modes 2-6/mosaic support, so it remains planned/unsupported (`docs/SNES.md`,
`docs/SNES.md`).
The launcher identifies the console of the selected ROM
(`src/common/platform_id.*`), displays the SNES container header, and routes
SNES images through the SNES conversion pipeline (Recompile/Start enabled,
`ReleaseSNES/`, `snes_cache/`).
The SNES pipeline is implemented as an experimental, unvalidated baseline:
the launcher converts SNES ROMs to `ReleaseSNES/<ROM>.exe` (embedded
`SNESROM1` ROM + `.snc` native cache) through the 65C816 frontend, baseline
native x64 JIT, static analysis, PPU renderer, SPC700 CPU/S-DSP audio and the
`snesgame` host. Super Mario World converts, boots to its title screen and
reaches the overworld map and Yoshi's Island 1, matches the reference
interpreter pixel-for-pixel over 400 frames, and its title rendering matches
Snes9x 1.63 (stable frame pixel-identical, intro iris frame 99.85% with
mid-frame CPU/HDMA write timing on 88 edge pixels). Contra III and Super
Castlevania IV reach Stage 1 (Castlevania's menu matches Snes9x
pixel-for-pixel); Chrono Trigger boots through its intro to the controllable
opening bedroom after reverse-DMA and self-modifying-WRAM JIT fixes; Super
Metroid (PAL) boots to controllable Ceres station after PAL region support.
Their sound drivers run on the SPC700/S-DSP and all shared host audio options
apply; headless audio RMS/timbre comparisons against Snes9x 1.63 exist for the
current batch (full-scale BRR/Gaussian DSP within ~1-2% RMS), though full
waveform/pipeline accuracy is not validated. PPU modes
2-6 remain incomplete (Chrono Trigger's mode-2 logo renders only partially),
mosaic and exact mid-frame timing are missing, and Super Metroid's gameplay
top-strip rendering defect is unresolved; no gameplay/control compatibility
standard is complete yet, so the platform remains planned/unsupported for
support claims (`docs/SNES.md`, 121 `snestests`).

The current SNES validation batch (separate `snescore`, headless only) added
five documented dumps to `docs/SNES.md`: Mega Man X (E), Mortal Kombat
(U) [!], Mortal Kombat II (U) (V1.1), Mortal Kombat 3 (U) [!] and Ultimate
Mortal Kombat 3 (U), alongside Super Mario World regression. The reference is
the official Snes9x 1.63 libretro core (`1.63 af870e0`) driven headlessly by
`build/val_snes/s9x_headless.py` (no GUI/desktop input), using RGB565 output
(unchanged scenes differ by 1-2 in RGB888 expansion). All five new titles
convert/analyze with 0 JIT compile failures and reach a first stage/fight
headlessly; canonically: Mega Man X reaches the highway intro stage at frame
8400 with game menu controls (static boot/spec/title pages pixel-identical to
Snes9x after fixes); Mortal Kombat reaches Round 1 and progresses to Round 2
with controls/sound; Mortal Kombat II reaches the story/gradient title and
first Round 1 fight (story frames 2400/3000 match within RGB565 rounding; Right
movement control diff verified); MK3/UMK3 evidence is recorded in
`docs/SNES.md`. Core defects found and fixed for the batch: 65C816 odd
reset vectors accepted (`$83D7`); CPU H/V timer IRQ (`$4200` bits 5-4,
`$4207-$420A`, `$4211` TIMEUP/ack/WAI wake, VBlank split at real V=225/240);
per-scanline CPU PPU-register replay and HDMA frame-start snapshots (games that
disable HDMA after visible no longer drop a frame's HDMA; MK2 story/scroll now
matches Snes9x); HVBJOY `$4212` HBlank flag bit 6 timing (Midway V-IRQ handlers
force-blank the last visible rows; MK3/UMK3 bottom rows 215-223 now match
Snes9x); APU IPL transfer waits for both `$2140` progress and `$2141` data
writes using per-port write sequence counters, fixing index-first uploaders on
the per-instruction interpreter path (MK3/UMK3 interpreter now boots to the
live fight with active audio; title frames 1200 are 0-pixel JIT-vs-interpreter
identical); PPU CGWSEL.1 submode half math uses unhalved Main + FixedColour
when the subscreen is transparent (Mega Man X pages fixed); per-line HDMA
COLDATA fixed colour recompute (MK1 title/Goro gradients); SLHV/OPVCT H/V
counter latch from the machine scanline mapping (MK1 sound queue drains,
ROUND 1->FIGHT/Round 2 progress); relative-branch taken/page-cross cycle
penalties; cache version bumped to 3. Autopad layout was verified empirically
against Snes9x (`$4218` = A/X/L/R bits, `$4219` = B/Y/Select/Start/directions,
idle 0) and kept as the contract. Default SNES gamepad bindings follow physical
positions (B bottom -> Cross/Xbox A, A right -> Circle/Xbox B, Y left ->
Square/Xbox X shoot/run, X top -> Triangle/Xbox Y) instead of label order, with
legacy settings.ini migration and removal of the old generic-pad Cross/Circle
swap quirk; this fixes Mega Man X shoot on PlayStation Square and keeps jump
on B (Cross) / dash on A (Circle) while keeping Super Mario World run on
Square and matching Mortal Kombat II's B low punch / A low kick defaults.
A follow-up MK2 bug pass fixed PPU defects: full BG/OBJ layer priority
interleaving (OBJ priority 0 must stay behind BG1
on the main screen; MK2's select-screen fade uses OBJ0 as a grey subscreen
colour-math mask, previously replacing the first portrait with flat grey),
9-bit two's-complement OAM X so negative positions such as -4 wrap partially
onto the left edge (MK2 secret-intro Shao Kahn), HDMA CGRAM data writes
(`$2122`) with 256-entry per-scanline CGRAM snapshots (MK2 tower/Battle Plan
portrait palettes), and mode-2/4/6 BG3 offset-per-tile per-column scroll
overrides (Kintaro crushing the Acclaim logo in the secret intro). The
select-fade frame matches Snes9x 1.63 within RGB565
rounding (0 px >16, max delta 2), and aligned Kintaro crush frames are also
0 px >16 / max delta 2. A follow-up MK1 pass fixed the Mode 7 affine
transform (signed 13-bit centers/offsets, M7_old latch, low-6-bit truncation;
Goro's Acclaim-logo warp/fling frames match Snes9x), MPYL general multiply
(signed M7B high byte, restoring the main-menu TOURNAMENT/OPTIONS highlight)
and VMAIN 9/10-bit address-rotation masks; MK1 title/menu frames match
Snes9x within RGB565 rounding (0 px >16, max delta 2). The Mega Man X HUD life-gauge top-half defect
was an equal-priority OAM sprite tie-break (higher index was winning; lower
OAM index now wins, matching Snes9x/hardware) and the frame-8500 HUD now
matches Snes9x. UMK3's menu icon animation, mode-selector border move and
character-select large-sprite preview also match Snes9x at aligned frames
after capturing VRAM/CGRAM/OAM before the final visible HBlank, so Midway's
next-frame OAM DMA no longer pairs with the current frame's tile/palette data.
F-Zero (E, PAL) additionally validates the Mode 7 race path: the converted
`ReleaseSNES/F-ZERO (E).exe` boots through title/car/league select to the first
Grand Prix race at Mute City, with 282 cache-hit blocks, 0 JIT failures, B/D-pad
controls, active audio (3,100 frames: RMS 2,455.77 vs Snes9x 2,462.82, 0.997x,
0 dropped) and aligned race frames matching Snes9x after two machine DMA fixes:
A1T 16-bit offset wrapping inside the fixed A1B bank (F-Zero title OBJ tiles
read 32 KiB too far after a DMA ending exactly at `$0C:10000`) and DMA CPU
bus-halt cycle charging at 8 master clocks per byte (without it F-Zero's raster
IRQ/camera-scroll timing desynchronized around race frame 2,955).
`docs/SNES_F_ZERO.md` records the full validation, including the normal "YOU
LOST" result screen at frame 5,000 and the remaining flickering shadow/HUD
animation-phase differences. Donkey Kong Country (U) (V1.2) converts (218
blocks, 0 failures) and reaches the Kongo Jungle map and first playable
Jungle Hijinxs scene with controls and active audio; aligned Snes9x 1.63
title/map/level frames match within RGB565 rounding (0 px >16, 0 px >4, max
delta 4, VRAM identical at the stable scene, WRAM 45 bytes different), JIT
vs interpreter is pixel-identical at frame 6800 and 7,600-frame audio RMS is
2,119.87 vs 2,121.18 (0.999x, 0 dropped). Fixing it added the hardware OAM
byte-address model with OAMADDL/H VBlank reload, subtract-half colour-math
negative-channel clamping and `$2139`/`$213A` VRAM read-prefetch semantics
(`docs/SNES_DKC1_NOTES.md`, 3 new `snestests`). Donkey Kong Country 2 (U) [!]
converts (58 blocks, 0 failures) and reaches the first playable Pirate Panic
deck scene with controls and active audio; its aligned Snes9x 1.63 deck frame
matches outside Diddy's idle-pose box (0 px >4, max delta 2; 519 px >4 inside
that box), OAM matches the WRAM shadow and 4,500-frame audio RMS is 1,962.03 vs
1,960.72 (1.0007x, 0 dropped). Fixing it added start-of-VBlank/force-blank OAM
address reload and 8-bit sprite VPos wrap across the top edge
(`docs/SNES_DKC2_NOTES.md`, 3 new `snestests`). Donkey Kong Country 3 is listed
in `docs/SNES.md` and was validated separately by the maintainer (not
re-run in this branch). Mega Man X2/X3 add the experimental Capcom Cx4
coprocessor baseline (`src/core/snes/cx4.*`, cartridge type `$F3` mapped at
`$6000-$7FFF` with 8 KiB RAM, math/wireframe/line/sprite/OAM/scale-rotate
commands and `$7F47` ROM loads); the former Cx4 self-test error screen is
resolved, both boot to the Capcom copyright screen and are listed in
`docs/SNES.md` following maintainer compile/gameplay validation. The
Street Fighter batch (World Warrior, Turbo, The New, Fight Again and Alpha 2)
reaches first fights with controls and active audio; Snes9x 1.63 aligned fight
frames match at 0 px >4 / max delta 2 with VRAM identical at checked frames.
Fixing the batch added a hardware-style per-channel HDMA replay state machine
(A2A/NTRL preloads, mid-frame enables, repeat/pause/termination, direct/indirect
cursors, mode-2 double writes; fixes Fight Again's BG2 vertical-scroll glitch
and World Warrior/Turbo/The New/SFA2 mid-visible HDMA), HBlank-bounded CPU PPU
write replay at dot 274, a post-RDNMI NMI assertion delay, and the S-DD1
coprocessor (`src/core/snes/sdd1.*` DMA decompression for SFA2, with volatile
S-DD1 MMC/mirror banks excluded from the PC-keyed native cache and compiled on
demand); notes are
`docs/SNES_SF2*_NOTES.md` and `docs/SNES_SFA2_NOTES.md` (12 new `snestests`).
The Street Fighter follow-up fixes added per-scanline replay of visible-period
OAM/CGRAM writes (including bottom forced-blank uploads) and active display-band
cropping in the shared presentation path so letterboxed games fill/stretch the
`Fill Window` option without forced-blank bands; `src/common/presentation.h`
holds the geometry, a new `tests/test_snes_ppu.cpp` regression covers OAM/CGRAM
per-line replay and `tests/test_presentation.cpp` covers crop/fill geometry.
An optional **Apply Patches** setting (`applySfa2Patches` in `settings.ini`,
default off, with legacy `fixSfa2FightDelay` accepted on load; SNES fixes group
box in F2 Extras and launcher Audio row) appears only when the loaded ROM is
the exact SFA2 (USA) SHA-256. When enabled, `src/core/snes/patches.*` applies:
(a) the selective fast-upload patch (MIT, from
`gufranco/snes-street-fighter-alpha-2-nochip`) to the runtime copy of S-DD1
bank `$C7`, where only the bulk sample uploader at `$C7:0452` switches to three
bytes per handshake, the 17 H/V-blank throttle gates become NOPs, and the
SPC700 byte receiver at `$0EC9` is faster; the other six uploaders and the IPL
boot ROM keep the stock one-byte protocol so every sound path remains intact,
cutting the pre-fight upload after `ROUND 1 FIGHT!` from 181 to 49 frames
(~3.0 s to ~0.82 s); and (b) the four Sodom name corrections (life bar,
character select, VS screen and VS results screen), replacing the USA build's
KATANA plate/text with SODOM. The ROM file, `SNESROM1` trailer and `.snc` cache
remain untouched because bank `$C7` is volatile and excluded from the
persistent cache. `snestests` covers the exact-hash gate, sound-patch spans,
Sodom spans and runtime overlay; packaged SFA2 with the option enabled logs
`SFA2 patches: applied` and exits 0 in `--headless 3000` with
`jit_failures=0` (`docs/SNES_SFA2_NOTES.md`).
The Super Street Fighter II - The New Challengers variant batch validated eight
additional ROMs (Europe `[f1]`, Italian, Spanish v0.95/v1.00, Japan, clean USA,
French and the `(U) [h1]` hack) through their first fights with controls,
Snes9x 1.63 parity and active audio; the ninth dump, `(E) [b1]`, is a
malformed overdump with two mid-image 512-byte inserts that fails in both our
core and Snes9x and is documented as invalid/unsupported. The batch also fixed
hardware NMI/IRQ entry cycle accounting (7 cycles in emulation mode, 8 in
native mode in `snesCpuNmi`/`snesCpuIrq`), which eliminated an intermittent
black bottom letterbox scanline (`y=214`) on those fight frames; the new
`snes_cpu_hardware_interrupt_entry_cycles` regression covers it, and
`docs/SNES_SSF2NC_NOTES.md` records the per-ROM evidence.
Super Mario All-Stars (U) [!] converted (896 instructions, 164 native blocks,
30,126 bytes) and reaches World 1-1 in all four compilation games with live
controls, Snes9x 1.63 static-frame parity and active audio (RMS 1.0008x);
its compilation-menu/gameplay input bug was fixed by modelling manual
`$4016/$4017` serial controller shift state after auto-joypad (both indices
left at bit 16 until a high->low strobe, per-port latched data and read
indices), covered by `snes_machine_serial_joypad_after_auto_joypad_matches_snes9x`
(`docs/SNES_SMAS_NOTES.md`).
Super Mario World 2: Yoshi's Island adds the experimental Super FX/GSU-2
baseline (`src/core/snes/gsu.*`, continuous CPU-slice stepping with GSU IRQ
delivery, shared 128 KiB GSU RAM/ROM windows, late-scanline HDMA start-point
timing) and reaches the title screen, file menu, intro story pages and
controllable Level 1-1 with matching title/island/menu art within RGB565
rounding (residual cloud/particle animation phase) and 0 JIT failures
(`docs/SNES_YOSHIS_ISLAND_NOTES.md`).
Super Mario Kart adds the experimental DSP-1 coprocessor baseline
(`src/core/snes/dsp1.*`, cartridge types `$03/$05`, HiROM/LoROM bus windows,
data/status protocol and multiply/inverse/sin-cos/projection/raster command
layer) and reaches the title screen, 1P/2P and mode/class menus, character
select (Start confirms), 50cc class and Mushroom Cup race with active
SPC700/S-DSP audio; Star Fox and Star Fox 2 (Beta) run on the experimental
Super FX/GSU baseline, and Super Mario World Hell Edition and Winter run on
the standard SMW pipeline; the maintainer personally validated all dumps
currently in `roms/` for playability (`docs/SNES_MARIO_KART_NOTES.md`,
`docs/SNES.md`). The DSP-1 layer is baseline-only (DSP-2/3/4 variants
are not yet distinguished).
Known open SNES issues remain: PPU modes 2-6
incomplete, mosaic and dot-level mid-frame timing missing, dynamic fight/attract
AI/RNG and fade phases drift from Snes9x and between JIT/interpreter,
Super Metroid's gameplay top-strip defect unresolved, and audio now uses
full-scale BRR samples with a 12-sample ring and 512-entry Gaussian
interpolation: the earlier half-scale linear/interpolation DSP (the Mega Man X
charged-shot timbre/level defect, and a global ~-4 to -7 dB RMS deficit) is
fixed, with headless RMS within ~1-2% of Snes9x on Mega Man X/MK1/MK2/MK3/
UMK3 (MK3 peaks at full scale like Snes9x) while host resampler/pipeline/
waveform validation stays open. Every SNES title stays Planned and the
platform remains experimental/unsupported; `snestests` now has 121 tests.
SNES native SRAM is persisted atomically in `ReleaseSNES/saves/<game>.srm`
(exact-size validation, periodic autosave, save on reset/exit, legacy path
fallback; soft resets preserve SRAM; `snesretrotool frames --sram <file>` for
diagnostics). Full SNES save states (`src/core/snes/save_state.cpp`, shared
`src/common/state_io.h`) serialize 65C816, WRAM/SRAM, PPU, APU/SPC700/S-DSP,
DMA/HDMA/timers, coprocessors and timing with ROM SHA-256/CRC-32 validation;
`snesgame` exposes 8 slots in `saves/<game>_slot1..8.state` (F8 save, F9 load,
F6/F7 slot, current slot in the title bar). `snestests` covers SRAM round-trip/
wrong-size/soft-reset behavior, real Super Mario World and Donkey Kong Country 3
SRAM windows, byte-identical real-ROM save-state continuation, and wrong-ROM/
corrupt-state rejection.
The launcher accepts compressed ROM archives (`.zip`, `.rar` and `.7z`):
`.zip`/`.rar` are extracted with Windows' bundled `tar.exe`, `.7z` with the
public-domain `7zr.exe` console extractor fetched by `compile.bat` into
gitignored `third_party/7zip/` and copied next to the launcher/tools. Archives
are unpacked into `build/archive_cache/<archive-sha256>/`; every supported ROM
image inside is added to the conversion queue (a multi-ROM archive queues all
of its ROM entries and skips non-ROM files such as readme text), so the normal
per-ROM release/cache/save flows are unchanged. `retrotests` covers archive
detection and multi-file ZIP/RAR/7z extraction.

Shared rendering foundation (`docs/REMASTER.md`): `graphicsProfile` settings
persist Classic / Enhanced / RTX Remastered profiles and `dlssMode` persists
Off/Auto/Quality/Balanced/Performance/Ultra Performance/DLAA (launcher Video
page, SNES Extras dialog and Mega Drive Extras menu); `SceneMetadata`
(`src/common/scene_metadata.h`) exports per-pixel layer/depth/coverage/flags/
motion hints alongside SNES PPU and Mega Drive VDP frames. The experimental
D3D12 renderer implements Enhanced compute relighting, RTX Remastered DXR
ray-traced shadows/2-probe ambient occlusion/reflections over a per-frame
height-field BLAS/TLAS, and conditional NVIDIA DLSS Super Resolution/DLAA
through the NGX SDK v310.9.16 that `compile.bat` fetches into gitignored
`third_party/dlss/` (building without it keeps DLSS unavailable; D3D11
Classic and native-resolution fallbacks remain). DLSS Frame Generation,
Reflex and Ray Reconstruction are not implemented. Verified on the RTX 3060
with `rtxprobe` (DXR tier 1.1, DLSS active 853x480 -> 1280x720) and a packaged
SNES host smoke run; the classic D3D11 renderer remains the default and
unchanged, and neither platform's support status changes.

An experimental PlayStation core (`src/core/psx/`, separate `psxcore` library)
adds content-based PSX identification before the Mega Drive `.bin` fallback,
an ISO9660/CD container, multi-track CUE parsing, and `PSXCD100`/`PSXCD200` embedded-disc release formats, a MIPS
R3000A reference interpreter + GTE subset + baseline native x64 JIT with
`.psxc` persistent cache, baseline GPU software rasterizer, DMA/timers/IRQ,
CD-ROM, digital joypad and experimental ADPCM SPU audio (with CD-DA and
XA-ADPCM input streaming/mixing), plus the `psxgame`
host (`ReleasePSX/`, settings.ini, F2 Extras, keyboard/Xbox/PlayStation
bindings, WASAPI audio, graphics profiles/SceneMetadata) and `psxtests`
(58 tests). It requires a user-supplied 512 KiB BIOS (no HLE or bundled BIOS);
OpenBIOS did not reach the game screen in the baseline. With SCPH1001.BIN and
Crash Bandicoot (USA) it boots the BIOS, parses `SYSTEM.CNF`, loads
`SCUS_949.00` and reaches the Naughty Dog intro logo; checked frames match the
adapted MIT `pctation` reference rasterizer and baseline SPU audio is non-zero.
With SCPH1001.BIN and Jackie Chan Stuntmaster it boots the BIOS and reaches the
intro movie and title screen using the CD streaming/DMA path, baseline MDEC
decoder and 24-bit packed display; it has not reached controllable gameplay
in this pass. With SCPH1001.BIN and Tekken 3 (multi-track CUE), headless Start
presses reach character select, the first fight and the Round 1 result/replay
transition into Round 2; implementing GTE `OP` and per-polygon TPage ABR
semi-transparency fixed exploded fight geometry and select-screen panel
corruption, stopping cyclic GPU DMA linked-list revisits prevents the
round-end replay transition from hanging the host, and XA-ADPCM streaming
from the data track now supplies non-silent music while CD-DA tracks decode
through the Play path. With SCPH1001.BIN and Yu-Gi-Oh! Forbidden Memories
(USA) the CD-ROM command completion-IRQ ACK delay (84 CD steps, ~0.74 ms),
ReadTOC staged response and Test 04/05 SCEx-counter responses fix the
post-BIOS black screen, the Konami-logo boot-check freeze and a story
fade-in Pause/GetlocL deadlock, reaching the animated title screen and
name-entry screen (selection cursor rendered via the new GPU line-primitive
path, and digital-pad held-state polling fixed to stop doubled map/menu
navigation) at 320x240 with active SPU audio and 0 JIT failures; the SPU also gained
disable/key-on gating, 16-byte ADPCM address alignment/RAM wrap,
stereo-aligned queue trimming, volume-sweep/negative-phase and pre-main-volume
mixing-saturation fixes (controllable gameplay not yet verified). Memory-card
slots 1/2 now implement the Sony serial protocol (81h address, Read/Write/Get
ID, 128-byte sectors, checksum and Good/Bad end byte) over the joypad port,
including a preformatted blank 128 KiB card image; `psxgame` persists both raw
`.mcd` images next to the game executable (`memory_card_1.mcd`,
`memory_card_2.mcd`), separate from `saves/`, and loads/saves them atomically. `PsxMachine` exposes
versioned, CRC-32 and disc-SHA-256 validated save states (`src/core/psx/save_state.cpp`)
containing CPU/GTE, RAM, scratchpad, expansion RAM, GPU VRAM/registers, MDEC,
SPU RAM/voices/ring, CD-ROM drive state, DMA, timers, interrupts, joypad and
both memory cards; `psxgame` maps 8 slots to
`saves/<game>_slot1..8.state` next to the game executable (F8 save, F9 load,
F6/F7 slot, current slot in the title bar). Memory-card
game-save compatibility beyond protocol/file-state regression tests has not
been validated. No ePSXe
frame comparison was completed, and GTE commands, GPU
features (dithering, 24-bit deblocking), SPU features (reverb/noise/XA, 8-bit XA
and exact resampling), MDEC timing/stream coverage and
second-player/analog input remain incomplete. The platform stays
experimental/planned/unsupported (`docs/PSX.md`, `docs/PSX_ARCHITECTURE.md`,
`src/core/psx/THIRD_PARTY_NOTICES.md`).

Shinobi III boots, initializes the VDP and Z80, loads assets, renders its intro
story screens, the title screen and attract-mode gameplay, and runs for 40,000+
frames without resetting. The earlier reboot was caused by decoder bugs, not a
game/sound-driver dependency: MOVEM had its mask and EA extension words reversed,
ADDA/SUBA/CMPA.L were decoded as ADDX/SUBX/CMPM, register-indexed bit operations
were undecodable, and ORI/ANDI/EORI to SR were not lowered to IR.

The garbled artwork was finally traced to the **IR optimizer**: its constant
tracker did not invalidate a register written by a shift/rotate, so it folded
`SUBQ #1,D2` after `LSL.W D1,D2` into `MOVE #0,D2` and destroyed the tile
decompressor's mask. Keep that invariant in mind when touching the optimizer.

The game is playable from the title screen through Round 1 (forest, lava cavern,
waterfall cavern) to the Round 1 boss. Three late defects were found by replaying
a human-recorded input movie (`Release\input_movie.bin`, `retrotool MD_MOVIE=`):

- **JIT `MOVEM.L (An)+` with An inside the mask** added the post-increment to the
  value loaded from memory instead of using the incremented base, which walked
  `A7` to `$00000030`. The following `RTS` read `$00000320` and jumped to the boot
  code, so attacking the Round 1 boss blanked the screen. The interpreter was
  already correct; the x64 generator is now fixed and `kRecompilerCacheVersion`
  was bumped. Differential JIT/interpreter tests guard it.
- **Palette-3 colours `3Eh`/`3Fh`** were treated as shadow/highlight operators even
  with S/TE disabled, which erased the stage-end `GO` marker and hit effects.
- **VDP status register** did not return the hardwired d13/d12/d10 bits or the
  FIFO-empty flag, so code polling "VDP ready" could spin forever with the display
  blanked.

Five more titles are validated to their first stage/area against Kega Fusion
3.64 captures: Contra Hard Corps (Stage 1; a self-modifying RAM HInt handler
required content-keyed JIT block variants, defect 40), Gunstar Heroes (Stage 1),
and Phantasy Star II/III/IV (first town/interiors), which needed real
battery-backed SRAM decoded from the ROM header with `.srm` persistence
(defect 39). Two Phantasy Star III text defects remain open (font space tile
and legend-scroll smear; see `docs/COMPATIBILITY.md`).

The Mortal Kombat trilogy is validated to its first fight (MK1's
GAME OVER→title return derails after the post-game-over RAM clear — known
issue). MK1/MKII needed odd-byte VDP port lanes in the bus (defect 41):
byte accesses to `$C00005` and friends returned zero, hanging their
VBlank-wait loops at boot.

Revenge of Shinobi (Stage 1), Shining Force I/II (town control; SRAM
verified end-to-end in II), and Street Fighter II Turbo (first fight) are
validated; SFII' CE and Super Street Fighter II boot to their
menus/title logo but derail in the Super-engine scene-load dispatcher
before the first fight (known issues). Super Street Fighter II's 5 MiB
image needed cartridge bankswitching in the bus (defect 42), the pad
needed its 6-button third phase (defect 43), and exception logging is
rate-limited after a fault-storm log flood (defect 44).

The misc batch (16 Ton, 16-Bit Rhythm Land, 6-Pak, 688 Attack Sub,
777 Casino) is validated to first gameplay/town/stations: 16 Ton
needed a serial EEPROM model in the bus (defect 45, microwire port
at `$200001`), and Rhythm Land needed even IO lanes to read zero
(defect 46) so its boot stub takes the handler-install path.
16 Ton's help pages also rolled on their own in the hosted build,
and 6-Pak's Sonic trembled in place at walking pace: the 6-button
pad TH counter never timed out (defect 47), so every third poll
reached the third phase and read as phantom Up+Down.

The next batch (Disney's Aladdin Final Cut hack dump, Alex Kidd in
the Enchanted Castle, Alien 3, Castlevania: Bloodlines, Side
Pocket) is validated to first stage/fight/table headlessly and
against Fusion captures with no new defects found; Aladdin is a
4 MiB hacked dump keyed by its own SHA-256.

Caesar's Palace then exposed a decoder ordering bug (defect 48):
TAS was shadowed by the CLR/NEG/NOT/TST catch-all, so its
unconditional early-init `TAS.B (A0)` raised vector 4 into a
permanent black reboot loop; the TAS check now runs first (cache
version 16). The eight games after that (original Aladdin,
Caesar's Palace, Cal Ripken Jr. Baseball, Caliber .50,
California Games, Cannon Fodder, Captain America and the
Avengers, Captain Planet) are validated to first stage/table
headlessly and against Fusion captures.

The following batch (V.R. Troopers, Warrior of Rome II, Wiz 'n'
Liz, Wonder Boy VI: Monster World IV, World Cup Soccer, World
Series Baseball '96, WWF Super WrestleMania, Ys III, Zool and
Zoop) is validated to first stage/fight/table headlessly and
against Fusion captures. Line-A/Line-F exceptions are now
implemented (defect 49), and self-loop blocks build
single-instruction-stepped so interrupts can land between their
instructions (defect 50, V.R. Troopers' SEGA-logo wait).

The sixteen-game batch (NHLPA Hockey '93, Ninja Burai Densetsu,
Populous II, Power Monger, RBI Baseball '95, RBI Baseball 3,
Spider-Man and Venom: Maximum Carnage, MLBPA Sports Talk
Baseball, Super Thunder Blade, Sylvester & Tweety in Cagey
Capers, ToeJam & Earl II, Toy Story, Uncharted Waters: New
Horizons, Vixen 357, X-Men 2: Clone Wars and X-Men) is validated
headlessly to first stage/fight/table/map for fourteen titles.
RBI Baseball '95 is a genuine SEGA 32X ROM and stays unsupported
(it fails its `MARS` check and jumps outside ROM/RAM). Vixen 357
boots to its title menu but loops the opening attract after
Beginning instead of reaching Scene 1 (known issue, unregistered).
Three defects were fixed (cache version 18): 68020 index scaling
was wrongly applied to 68000 effective addresses (defect 51,
X-Men 2 froze at boot), the Z80 interrupt was coupled to 68k
VInt acceptance so masked sound waits deadlocked (defect 52,
Uncharted Waters), and the IR optimizer's constant tracker
crossed mid-block loop heads (defect 53, Power Monger name
entry). Maximum Carnage needs the 3-button pad (6-button mode
breaks its title script).

The December batch (Aerobiz Supersonic, Art of Fighting, Bill
Walsh College Football 96, Crue Ball, Nakajima Satoru F1 Grand
Prix, Jelly Boy, Math Blaster: Episode One, Nakajima S.K. F1
Super License, Pacific Theater of Operations, Rent A Hero) is
validated headlessly to first stage/fight/table/map/activity
for the games that reach controllable play. Two emulator
defects were fixed: the USP/SSP stack-pointer swap on mode
changes (defect 54, cache version 19 — the Nakajima F1 games'
user-mode TRAP #0 task scheduler derailed at boot), and the
sprite renderer excluding tables at `$FC00` (defect 55 — Art
of Fighting's fighters were invisible). Bill Walsh stalls in
its gameplay-load DMA queue before kickoff (known issue).

The next six dumps (A Ressha de Gyoukou MD, Castle of Illusion,
Dragon's Revenge, From TV Animation Slam Dunk, Nakajima S.K.
F1 Grand Prix, Nakajima S.K. F1 Hero MD) are validated to first
level/fight/table/map/activity/race for the five new registrations.
The F1 Grand Prix file is the same dump as the previously
registered Nakajima Satoru F1 Grand Prix; re-investigation there
solved its open issue — the race is player-controlled once the
accelerator (A, default scheme) is held and a fresh shift-up tap
is given after the start lights go out. Slam Dunk needed a
per-game Japan version-register override (defect 56: its
non-standard region string `"1"` mapped to USA and tripped the
game's NTSC-only halt).

The 23-dump batch (Jurassic Park trilogy, Mega-Lo-Mania, Moonwalker,
Normy's Beach Babe-O-Rama, OutRun 2019, Paddle Fighter, Mighty Morphin
Power Rangers, Psycho Pinball, The Punisher, Samurai Shodown, Shadow
Dancer, Stormlord, Super Hang-On, Tetris, Thomas, Thunder Pro Wrestling,
Tiny Toon, Tony La Russa '95, European Club Soccer, XZR and Zany Golf)
is validated headlessly to first stage/fight/race/table/board for 22
titles (104 registered), each compared against a Kega Fusion 3.64 title
or gameplay capture. Three defects were fixed (cache version 20): the
JIT `NOT` flag materialization read stale host flags, derailing Normy's
on unpause (defect 57); the VBlank status flag was gated on the VInt
enable bit (defect 58, partial — Mega-Lo-Mania still stalls in its
upload-flag chain with CRAM zero and stays unregistered as a known
issue); and headerless ROMs were rejected for a missing SEGA signature
although the hardware never checks it (defect 59, Zany Golf). Two
rendering glitches remain documented: Super Hang-On's static menu
screens show noise slivers in ours (Fusion clean), and Moonwalker's
sprite intermittently vanishes during enemy melee. OutRun 2019's
overlapping attract HUD digits also appear in Fusion (faithful).

The next 21 dumps (Mighty Max, Aerobiz, Aleste/M.U.S.H.A., Flintstones,
Frogger, Balloon Boy, Galaxy Force II, Taruruuto Kun, Mamono Hunter Yohko,
Marko's Magic Football, Operation Europe, OutRunners, Pele!, Quad Challenge,
Ransei no Hasha, Strider, Super 15-in-1, Super High Impact, Wheel of Fortune,
World Series Baseball '98 and Zero Tolerance) are validated headlessly to
first stage/fight/race/map/activity for 19 registrations (123 total), each
compared against a Kega Fusion 3.64 title/gameplay capture. No emulator
code changed in this batch; the remaining known issues are documented per
game in `docs/COMPATIBILITY.md`: Balloon Boy's anti-copy check always fails
in ours (Fusion reaches its 2 IN 1 select; unregistered), Wheel of Fortune
freezes at the contestant screen (unregistered), Flintstones faults on the
rightward house-wall walk in both engines (Fusion passes), WSB '98 freezes
in its overhead at-bat view, Super 15-in-1's other 14 slots need the
<=4 MiB `$A13000` multicart mapper (only resident Shove It plays), and a
family of tile-overlay glitches (Galaxy Force II flight fragments confirmed
ours vs clean Fusion, Operation Europe border glyphs, Super Hang-On menu
noise) awaits a common VDP investigation. OutRunners' HUD strips over menus
and Marko's blank-on-kick and Zero Tolerance's intermittent sprite glitch
are also documented per game.

The next 25 dumps (AAAHH Real Monsters, Action 52, HardBall '95, Hit The
Ice, Crash Test Dummies, Micro Machines 2, Might & Magic III, Flink,
Pachinko Kuunyan, Pat Riley Basketball, PGA Tour Golf II, Phantom 2040,
Scooby-Doo Mystery, Shadow of the Beast, Show do Milhao 2, Spider-Man vs
The Kingpin, Star Trek DS9, Super Off Road, Team USA Basketball, Thunder
Force III, Top Pro Golf 2, Warlock, Wild Snake, World of Illusion and Zoom)
are validated headlessly to first stage/fight/race/map/activity for 21
registrations (144 total), each compared against a Kega Fusion 3.64
capture. Two per-game overrides were added: Phantom 2040 reports PAL
version 0xC0 (defect 60; stock USA halts at its region check, Fusion -eur
boots) and Might & Magic III gets a forced 64 KiB byte-odd battery-SRAM
mapping (defect 61; its header declares none). Known issues documented per
game in `docs/COMPATIBILITY.md`: HardBall '95 freezes at its logo (VInt
handler counters stall ~frame 226), Super Off Road/Shadow of the Beast spin
on the `$A11100` bus-grant poll (polarity conflict with defect 37; a
delayed-grant model is needed), Warlock fades to permanent black on play,
Flink faults during its boot tile upload, and the tile-overlay family
(Galaxy Force II flight fragments confirmed ours vs clean Fusion, Operation
Europe border glyphs, Team USA court's repeating motif, Super Hang-On menu
noise) awaits a common VDP investigation. Super 15-in-1's other 14 slots
still need the <=4 MiB `$A13000` multicart mapper.

The following 25 dumps (Aa! Harimanada, Advanced Daisenryaku, Air Buster,
American Gladiators, Clay Fighter, College Football USA 97, Congo, Fantasia,
Ferias Frustradas, Fire Mustang, Jammit, Joe Montana Sports, Mystical
Fighter, NBA Live '98, Rampart, RBI Baseball '93, Road Rash 3, Slaughter
Sport, Soldiers of Fortune, Tony La Russa Baseball (1993), True Lies, Two
Crude Dudes, Warpspeed, World Championship Soccer and Yuu Yuu Hakusho
Gaiden) are validated headlessly to first stage/fight/race/map/activity
for all 25 registrations (169 total), each compared against a Kega Fusion
3.64 capture. One emulator defect was fixed: dispatch loops returned on
`stopped` before delivering an already-consumed pending interrupt, parking
STOP-waiting games forever (defect 62; Slaughter Sport verified fixed,
same class as the previous batch's HardBall '95 stall). Documented known
issues per game in `docs/COMPATIBILITY.md`: Congo's boat-section freeze,
NBA Live '98's Exhibition court-load crash (Practice works), Warlock's
black-on-play, American Gladiators' unreached events, and the continuing
tile-overlay family (Galaxy Force II flight, Operation Europe borders,
Team USA court motif, Soldiers of Fortune forest stripes, Super Hang-On
menus) awaiting a common VDP investigation.

The next 27-dump batch (Addams Family Values, Asterix and the Power of the
Gods, Baby's Day Out, Bill Walsh Football '95, Bonanza Bros., Brett Hull
Hockey '95, Double Dragon 2/3/V, Double Dribble, Ecco Jr., ESPN Baseball
Tonight, ESPN Sunday Night NFL, Ex-Mutants, Lotus II RECS, Madden NFL
'94/'95/'96/'97/'98, Tecmo Cup Football, Tecmo Super Bowl III Final
Edition, Tecmo Super Bowl, Tecmo Super Hockey, Tecmo Super NBA Basketball,
Tecmo World Cup '93 and Teitoku no Ketsudan) is validated headlessly to
first stage/fight/race/map/play-call for 25 registrations (194 total), each
compared against a Kega Fusion 3.64 boot capture. Two emulator defects were
fixed: exception/interrupt vector PCs were loaded unmasked (defect 63 —
Tecmo Super Hockey's top-byte vector numbers and Tecmo Super NBA
Basketball's garbage-top-byte input handler PCs faulted on vector 4, fixed
with a 24-bit mask at the vector fetch and canonical 24-bit PC keying in
the JIT/interpreter, cache version 21), and the long `Dn,<ea>` ALU forms
(`ADD/SUB/OR/AND/EOR Dn,<ea>`, `CMPM`) decoded with size 3 instead of 4 so
post-increment/pre-decrement advanced address registers by 3 bytes
(defect 64 — the 1994-96 EA football engine's VDP transfer queue drifted
one byte per entry and eventually DMA'd zeroed descriptors over VRAM;
Madden '94/'95/'96 and Bill Walsh '95 now reach live play, cache version
22). Asterix gets the Phantom 2040 export+PAL `0xC0` region override.
Documented known issues in `docs/COMPATIBILITY.md`: Ex-Mutants (stays on a
white screen after the Malibu logo while Fusion reaches the title art),
Bonanza Bros. (Stage 1 reached but P1 confined to the spawn pocket),
ESPN Baseball Tonight's team-select/HUD rendering, Tecmo World Cup '93's
HUD overlap, Tecmo Super Bowl's kicking-side kickoff stall/preseason box,
Tecmo Super Bowl III's MAN play-select limitation and Teitoku no
Ketsudan's goal-map limitation.

The next seven-dump batch (Altered Beast, Art Alive, Barbie Vacation
Adventure, Championship Pro-Am, Chiki Chiki Boys, Clue, Cyborg Justice) is
validated to first stage/scene for five registrations (199 total): Altered
Beast (Round 1 Stage 1 with movement/jump/attack/pause verified), Art Alive
(Toolbox and canvas strokes), Barbie Vacation Adventure (bedroom walking,
room transitions, A interactions), Chiki Chiki Boys (Stage 1 after defect
65) and Clue (mansion walking, detective board and notebook pages).
Defect 65 corrected the Z80 /INT model: the VDP asserts the Z80 VBlank
interrupt every frame for one scanline regardless of register 1 bit 5,
which only gates the 68000 IRQ6 (Charles MacDonald's VDP notes). Chiki
Chiki Boys had been stuck on its 1P screen and Championship Pro-Am on its
pre-race wait before the fix; Championship Pro-Am now reaches the
track/attract race sequence with zero exceptions but no button affects it
(the pad is polled and ignored, Fusion shows the same attract sequence), and
Cyborg Justice reaches its menu and long 1P sequences with no button except
Start having any effect. Both stay unregistered with documented known
issues in `docs/COMPATIBILITY.md`.

The next ten-dump batch (After Burner II, Atomic Runner, Bahamut Senki,
Battle Mania, Beauty and the Beast: Roar of the Beast, Davis Cup World Tour
Tennis, Dick Tracy, EA Sports 2-in-1, Mick and Mack as the Global Gladiators
and Raiden Trad) is validated to first stage/match/map for all ten
registrations (209 total). Three hardware/timing defects were fixed: defect
66 made the VDP window plane replace plane A inside its region (transparent
window pixels fall through to plane B/sprites/backdrop instead of revealing
the scrolled plane-A cell), fixing Dick Tracy's duplicated HUD while
scrolling to match Fusion; defect 67 charged block cycles before
`executeBlock` in the reference interpreter so mid-block VDP HV-counter
reads (EA Hockey's RNG seed) match the JIT prologue and EA Hockey gameplay
is pixel-identical between engines; defect 68 treated SN76489 PSG period 0
as the 10-bit wrap 1024 (~109 Hz lowest tone) instead of clamping it to a
22 kHz near-Nyquist buzz (After Burner II). All ten reach playable scenes
with zero CPU exceptions, active audio and JIT/interpreter equivalence;
Bahamut Senki (6), Battle Mania (3), Davis Cup (1) and EA Sports 2-in-1
(27) report static-analysis data sites that are never executed. Cleanup:
the earlier 27-dump batch line now counts its cumulative total (194) so the
batch totals stay consistent.

The next four-dump batch (Animaniacs, Arcus Odyssey, Ecco the Dolphin and
Zombies Ate My Neighbors) is validated to first stage/map for all four
registrations (213 total): Animaniacs reaches the Warner Bros. Studios Lot
tutorial street (zero exceptions, JIT/interpreter pixel-identical, static
analysis INCOMPLETE with 3 unexecuted reserved-EA data sites), Arcus Odyssey
reaches Act 1 top-down temple gameplay (analysis COMPLETE), Ecco the Dolphin
reaches Home Bay (analysis INCOMPLETE with 1 unexecuted jump-table data site;
only intentional TRAP #0 calls) and Zombies Ate My Neighbors reaches Level 1
"Zombie Panic" (analysis COMPLETE). No emulator defect was found in this
batch; all four match Fusion 3.64 captures through their first playable
scenes with active audio and JIT/interpreter equivalence.

The next six-dump batch (F1 Hero MD, F1 Super License - Nakajima Satoru,
F1 World Championship, F15 Strike Eagle II, Fatal Fury 2 and Fatal Fury)
produces four new registrations (217 total): F1 World Championship (Brazilian
GP race), F-15 Strike Eagle II (first cockpit mission, after defect 69 fixed
byte-granular VRAM copy DMA and defect 70 fixed the JIT MOVEM load whose base
register is in the register mask, cache version 23), Fatal Fury 2 (first
fight, Mount Rushmore) and Fatal Fury (Pao Pao Cafe fight). The two already
registered Nakajima F1 dumps from earlier batches (F1 Hero MD and F1 Super
License) were revalidated without regression; F1 Super License's live race
control is now verified (B accelerator + fresh Up shift launches the car,
Left/Right steer, A brakes) and its earlier documented OPTIONS mapping was
corrected (A brake, B accelerator, C over take). All six match Fusion 3.64
through their playable scenes (Fusion needed USA country for F15 Strike
Eagle II; the other five ran with the default country setting).

The next 26-dump batch (Addams Family through Ayrton Senna's Super Monaco GP
II) produces 26 new registrations (243 total), each validated to its first
playable stage/fight/race/map/match with same-frame control diffs, audio
probes, zero fault exceptions and JIT/interpreter equivalence, and compared
with Kega Fusion 3.64 captures. Three emulator defects were fixed:
defect 71 removed status-read clearing of latched YM2612 timer flags and
made the `$27` reset bits self-clear while the timer keeps running (Ambition
of Caesar was silent; Sonic 3 regression rechecked unchanged), defect 72
allowed headerless ROMs whose reset vector/code starts at `$100` (Aq Renkan
Awa's C&E dump) instead of requiring `$200`, and defect 73 corrected the
European PAL console version value from the invalid `$40` to export PAL
`$C0` (ATP Tour Championship stock boot halt; Phantom 2040/Asterix/VDP PAL
flag covered). Cache version stays 23 because no generated-code semantics
changed. Static analysis is INCOMPLETE only for Aq Renkan Awa (one
unexecuted `$023696` data site), Arch Rivals (three unexecuted data sites),
Atomic Robo Kid (one guarded false-positive) and AWS Pro Moves Soccer's
COMPLETE static set plus dynamically compiled upper-ROM code.

Remaining work is compatibility evidence for the later rounds, audio timbre
accuracy (the `$28` key-on channel field, the hardware envelope-generator rate
tables, the algorithm topologies, operator feedback and the timer rate were all
fixed and the band balance now matches a Kega Fusion capture within ~1 dB up to
9 kHz, but LFO, SSG-EG and native-rate decimation are still missing), and
optional visual accuracy features (interlace, exact FIFO timing). Do not paper
over issues by skipping code, faking success, or hard-coding game state. See
`docs/COMPATIBILITY.md`.

Mega Drive save support now persists native cartridge saves in
`<base>/saves/<game>.srm` (atomic temp+replace writes, exact-size validation,
periodic autosave while dirty and save on reset/exit; legacy `<base>/<game>.srm`
is still read). Embedded release executables now key the save by their own
executable name instead of the old hard-coded `Shinobi III (embedded)`
placeholder, so packaged games get distinct save files. Sonic 3's FRAM uses the
same non-volatile byte-addressable path as header SRAM (`RA`/`$F8`); headless
input-script runs verified a 512-byte `.srm` written by Sonic 3's file-select
flow and an 8192-byte `.srm` written by FIFA Soccer '95. Complete Mega Drive
save states (`src/core/megadrive/runtime/save_state.*`, `common/state_io.h`) serialize
the 68000, work/Z80 RAM, cartridge SRAM/EEPROM, VDP, Z80, YM2612, PSG, pads,
framebuffer and timing state with ROM SHA-256 and CRC-32 validation. The host
exposes 8 slots in `saves/<game>_slot1..8.state` (F8 save, F9 load, F6/F7
previous/next slot, current slot shown in the title bar); `retrotests` covers
byte-identical continuation after load plus wrong-ROM/corrupt-state rejection.

An experimental Sega Master System core (`src/core/mastersystem/`, separate
`smscore` library, documented in `docs/SMS.md`) adds a `.sms` ROM container
(copier-header stripping, `TMR SEGA` footer parsing, SHA-256 identity), the
platform's own Z80 main-CPU frontend (`cpu/z80.*`: full documented instruction
set including block I/O, IM 0/1/2 and NMI, validated against Frank Cringle's
`zexdoc` exerciser with all groups matching real-hardware CRCs), the SMS bus
(Sega 16 KiB bank mapper at `$FFFC-$FFFF` with the fixed 1 KiB vector area,
cartridge RAM, Codemasters baseline, 8 KiB RAM mirrors, partial I/O decoding,
PSG/VDP/joypad ports and V counter), a Mode 4 VDP (VRAM/CRAM, data/control
ports, frame and line interrupts, sprite overflow/collision, SMS1
pattern/name-table mask model, per-line background and sprite rendering,
192/224/240-line modes, NTSC/PAL timing, documented V-counter ranges) and an
SN76489 PSG, with the `smsgame` host (window, shared graphics profiles,
WASAPI PSG audio, SMS keyboard/Xbox/PlayStation bindings, F2 Extras, F5 reset,
F11 window mode, Pause as the Z80 NMI), `smsprobe` (headless frames,
diagnostics, BMP), `z80exer` (CP/M exerciser harness) and `smstests` tooling.
The launcher identifies `.sms` images (also inside ROM archives), describes
them, never hands them to the Mega Drive recompiler and packages
`ReleaseSMS/<ROM stem>.exe` (host + embedded `SMSROM01` ROM). Sonic the
Hedgehog (SMS) boots to its title screen (matching a Kega Fusion 3.64 capture)
and plays Green Hill Zone with HUD, sprites and PSG audio. There is no SMS
native JIT/recompiler or persistent code cache, no SMS save states, and the VDP
lacks the TMS9918 legacy modes, mosaic, exact mid-frame timing and H counter;
two digital pads only (no lightgun/multitap/FM unit). The platform stays
experimental/planned/unsupported.

On top of the Mega Drive work sits the platform-expansion goal (§1): define
the per-platform boundary (ROM format/identification, guest CPU frontend,
state and cache keying, hardware composition, launcher selection) without
breaking the evidence above, choose the next platform by the criteria in
`docs/ROADMAP.md`, and bring it through the full pipeline before documenting
any support for it. Until that work exists, every platform statement in this
repository other than the Mega Drive's must read as planned or unsupported.
