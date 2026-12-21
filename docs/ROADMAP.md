# Roadmap

**Vision.** Retro Recomp is a multi-platform retro recompiler for PC: take a
legally obtained ROM for a retro platform, translate its guest CPU code into
native host machine code, run it on a model of the original hardware, and
present it through the native launcher/window — repeating that for more
retro platforms over time.

**Where that stands today.** Exactly one platform is implemented: the Sega
Mega Drive (68000 → IR → Windows x86-64), built and validated game by game
(see `docs/COMPATIBILITY.md`). Phases 1-8 below are that first
platform's history and remaining Mega Drive work. No other retro platform
has a decoder, JIT path, or hardware model yet; Phase 9 is the
platform-expansion programme, and nothing in it is supported until its own
evidence exists. The **Super Nintendo (SNES)** is the chosen first expansion
and is under development as a separate core (`snescore`): its ROM container,
embed/cache identity, tooling and documentation exist, but it has no CPU/PPU/
JIT path and no validated games (see the SNES section of Phase 9 below and
`docs/SNES.md`).

## Phase 9 - Additional retro platforms (SNES in development)

This is the project's forward goal, recorded here as intent — not as
support. A platform enters the "supported" column only after completing
every step below on real ROMs, with the same evidence standard the Mega
Drive pipeline was held to (`AGENTS.md` §1, §5, §8).

1. **Define the platform boundary.** Generalise what is Mega Drive-shaped
   today without breaking its evidence: ROM format/identification per
   platform, a guest-frontend interface (decoder/disassembler/analysis/
   state), cache keying by platform + guest state + host backend (in
   addition to ROM SHA-256), per-platform machine/hardware composition,
   and launcher ROM/platform selection. (The executables/library were
   already renamed from the legacy `md*` names to `retro*`; the `.mdc`
   cache extension, `MDROM1` trailer, and `MD_*` diagnostic variables stay
   as compatibility identifiers — see `BUILD.md`.)
2. **Choose the next platform by criteria, recorded here when chosen:**
   documented guest CPU and hardware; legally obtainable test ROMs and a
   reference emulator/captures for comparison; deterministic testability
   (decoder tests, interpreter, differential JIT testing); and a hardware
   model scope that fits the existing host services (D3D11/WASAPI/input/
   launcher). **Chosen: the Super Nintendo (SNES)** — the 65C816/PPU/SPC700
   are documented, Snes9x (`C:\Games\Emuladores\snes9x`) is the reference
   emulator, and the pipeline is testable under the same rules. The decision
   and current progress are recorded in the SNES section below.
3. **Bring the platform through the Mega Drive pattern, in order:**
   ROM validation → guest decoder/disassembler → static analysis → IR
   lowering → reference interpreter → differential tests → native backend
   integration (JIT + persistent cache, cache-version rules honoured) →
   hardware model (bus, video, audio, input, timing, persistence) →
   launcher/host integration → compatibility evidence.
4. **Document per platform:** its own hardware and CPU documents under
   `docs/`, its own labelled compatibility/games evidence, and updates to
   `README.md`/`AGENTS.md` platform tables. Platform documents for the
   Mega Drive are never silently re-scoped to the new platform.
5. **Repeat** for each further platform. Host-backend additions (beyond
   Windows x86-64) follow the same rule: a new backend is planned until it
   passes the differential tests on real ROMs.

### SNES core - experimental pipeline implemented (Phase 9 step 3 in progress)

Implemented so far (additive only; Mega Drive behaviour, caches and Release
folder untouched):

- **Separate core target** `snescore` with the whole SNES core under
  `src/core/snes/` (`rom`, `cache`, `embedded_rom`, `release`), plus
  `snesretrotool` and `snestests` (`docs/SNES_ARCHITECTURE.md`). The Mega
  Drive core was moved into `src/core/megadrive/` at the same time, so each
  platform core has its own directory and `src/common/` holds only
  platform-neutral helpers; the top-level namespace was renamed from `md` to
  `RetroRecomp` (`RetroRecomp::snes` for the SNES core).
- **ROM container** (`RetroRecomp::snes::SnesRom`): SMC copier-header strip,
  LoROM/HiROM header parse, little-endian checksum/complement validation,
  reset vectors (`docs/SNES.md`).
- **Embedded-ROM identity:** `SNESROM1` trailer in its own files; Mega Drive
  `MDROM1` and SNES `SNESROM1` readers reject each other's trailers.
- **Cache identity ahead of the JIT:** `snes_cache` / `.snc` with
  `snesCacheKey(sha, guestStateLayout, hostBackend)` (platform + guest state
  + host backend + version, never ROM hash alone).
- **Release packaging:** `ReleaseSNES/` via `snes/release.*`, kept out of the
  Mega Drive `Release/` folder.
- **Documentation:** `docs/SNES.md`, `SNES_ARCHITECTURE.md`, `SNES_CPU.md`,
  `SNES_PPU.md` and `SNES_AUDIO.md`.
- **Launcher ROM identification and conversion:** `retrolauncher` links
  `snescore` and uses `common/platform_id.*` to identify the console of the
  selected ROM (SNES header probe first, then the `SEGA` signature, then the
  extension). SNES images load, display their container header and convert
  through the SNES pipeline to `ReleaseSNES/<ROM>.exe` (`snes_cache/*.snc`,
  `snesgame` host); reconversion uses the validated cache. Two defects found
  earlier are fixed and tested: the SMD `$AABB` copier-header marker no longer
  deinterleaves SNES images, and the SNES header probe's ExHiROM check no
  longer reads past the end of images smaller than 4 MiB. ExHiROM (map mode 5)
  is supported by the ROM container and bus; Tales of Phantasia and Daikaijuu
  Monogatari 2 (both the `[!]` and `[h1]` dumps) convert and run headlessly with
  0 JIT failures. Tales of Phantasia also plays its opening credits/scenes,
  reaches the title menu and enters New Game name entry (headless frame checks
  with Start input); its APU upload handshake is covered by a port-timing
  regression and a synthetic JIT instruction-cycle regression.
- **65C816 frontend + memory map:** `src/core/snes/cpu/` implements the full
  256-opcode decoder, disassembler, `SnesCpuState`, recursive-descent static
  analysis with M/X width tracking, and the reference interpreter (8/16-bit
  binary and BCD ALU, all addressing modes, stack, `MVN`/`MVP`, NMI/IRQ/BRK/
  COP frames and `RTI`, `WAI`/`STP`); `src/core/snes/bus.*` maps
  LoROM/HiROM/ExHiROM ROM, 128 KiB WRAM and SRAM with placeholder `$2000-$5FFF`
  registers. Evidence:
  121 `snestests` tests, including the real Super Mario World dump (analysis:
  1369 instructions / 172 block entries / 1 indirect site / 0 issues, plus a
  2000-instruction boot slice executed in the reference interpreter).
  `snesretrotool` gained `analyze` and `disasm` commands (`docs/SNES_CPU.md`).
- **SNES IR, native JIT, cache and machine (baseline):** `snes/recompiler/`
  (IR, x64 block compiler with native PC updates + helper calls for instruction/branch semantics,
  `snesRecompileRom`, `.snc` cache round-trip/validation),
  `snes/bus.*` (MMIO routing), `snes/ppu.*` (registers, 64 KiB VRAM, CGRAM,
  OAM, modes 0/1/3/7 + 4bpp sprites, windows, colour math (including the
  CGWSEL.1 half transparent-subscreen fixed-colour rule), hidden scanline 0,
  per-line general HDMA register updates (including Window/scroll/TM/BGMODE/
  colour-math/COLDATA destinations), HDMA frame-start snapshots plus a
  per-channel state machine (A2A/NTRL preloads, mid-frame enables,
  repeat/pause/termination, direct/indirect cursors and mode-2 double writes),
  visible-frame PPU memory capture before the final HBlank and CPU
  PPU-register write replay bounded at HBlank start (dot 274), H/V timer IRQ
  (`$4200` bits 5-4, `$4207-$420A`, `$4211`) and SLHV/OPVCT H/V counter latch),
  `snes/sdd1.*` (S-DD1 `$4800-$4807` registers, `$43x2-$43x6` DMA shadow,
  `$C0-$FF` MMC bank windows and on-the-fly DMA decompression for Street
  Fighter Alpha 2, with volatile S-DD1 banks excluded from the PC-keyed native
  cache and compiled on demand under the live mapping), `snes/apu.*` + `snes/apu/spc700.*` +
  `snes/apu/dsp.*` (SPC700 CPU, IPL upload/echo/entry protocol including
  re-entry, hardware timers, 64 KiB ARAM, 8-voice S-DSP full-scale BRR/Gaussian/ADSR/noise/echo
  audio, 32 kHz->44.1 kHz resampling and host audio options), `snes/machine.*`
  (frame loop, VBlank/NMI with post-RDNMI assertion delay, HVBJOY
  VBlank/HBlank flags, multiply/divide, Cx4 coprocessor RAM/commands for
  cartridge type `$F3`, S-DD1 bus/DMA decompression, 8 DMA
  channels including reverse B-bus->CPU DMAP bit7 transfers, WRAM ports,
  auto-joypad layout verified against Snes9x, manual `$4016/$4017` serial
  shift/latch state after auto-joypad (Super Mario All-Stars input routing),
  NTSC/PAL frame timing with real VBlank lengths, H/V timer IRQ, APU CONTROL
  input-latch/timer fixes and IPL
  port-write handshake timing). The JIT validates RAM-resident blocks
  against current WRAM bytes before reuse, so self-modifying trampolines such
  as Chrono Trigger's `$0500` NMI jump table recompile instead of running stale
  native code; RAM blocks are not persisted in `.snc` caches.
- **Host and launcher conversion:** `snesgame` reads the embedded `SNESROM1`
  ROM and `.snc` cache, loads `settings.ini` (window mode/size, vsync,
  integer scale, wide screen, fill window, anti-aliasing, Show FPS, SNES
  controller bindings), centres its window, resizes with the window,
  presents 256x224 through D3D11 with the generic game icon, provides the F2
  Extras modal settings panel (Back+Start / Share+Options / L3+R3 / window menu)
  with live presentation changes, F11 window-mode cycling, SNES
  keyboard/Xbox/PlayStation control remapping shared with the launcher
  Controls tab, and a separate SNES game identity (`snes/game_id.*`). It
  saves runtime blocks back to `.snc`. `retrolauncher` enables
  Recompile/Start for SNES, converts to `ReleaseSNES/<ROM>.exe` (cache hits
  on reconversion), creates/updates `ReleaseSNES/settings.ini` and launches
  it; `snesretrotool convert` mirrors this path and `snesgame --headless`
  smoke-tests packaged builds without touching the desktop. Super Mario World
  reaches its title screen, overworld map and Yoshi's Island 1 at ~60 fps; the
  65C816 JIT and reference interpreter are pixel-identical over 400 frames
  (53,636 non-black pixels, 11,974 IPL bytes, 0 compile failures, active audio
  at the frame cut; pre-DSP-scale-fix capture peak 3,971 / RMS 429.45), and
  title rendering matches
  Snes9x 1.63 (stable frame pixel-identical, intro iris frame 99.85% with
  mid-frame CPU/HDMA timing on 88 edge pixels). Contra III and Super
  Castlevania IV reach Stage 1 with the current JIT; Castlevania's menu is
  pixel-identical to Snes9x and Contra's title differs only in the selected
  row blink. Chrono Trigger boots through its intro to the controllable
  opening bedroom (reverse DMA fixed its boot fill and self-modifying-WRAM
  JIT invalidation fixed its NMI trampoline), and Super Metroid (PAL) boots to
  controllable Ceres station (PAL region support and STAT78 bit4). For the
  current batch, Mega Man X, Mortal Kombat, Mortal Kombat II, Mortal Kombat 3
  and Ultimate Mortal Kombat 3 convert and reach their first stage/fight with
  active audio and 0 JIT failures; Mega Man X/MK2 static frames match Snes9x
  1.63 within RGB565 rounding, MK1's title gradient matches, MK3/UMK3 title and
  story frames match after RGB565 quantisation with bottom HBlank-blanked rows
  matching Snes9x, and MK1/MK2/MK3/UMK3 fight progression works after the
  H/V-timer IRQ, per-line HDMA/CPU replay, SLHV H/V-counter latch, CGWSEL.1
  half-math, per-line COLDATA, APU IPL port-write timing and HVBJOY HBlank
  fixes; MK3/UMK3 now also boot in the reference interpreter with 0-pixel title
  differentials, and UMK3's menu icon, mode-selector border and select-screen
  large-preview transitions match Snes9x at aligned frames after capturing PPU
  memories before the final HBlank; F-Zero (E, PAL) reaches the first Grand
  Prix race at Mute City with Mode 7 rendering and matching audio RMS after
  fixing DMA A1T/A1B bank wrapping and missing DMA CPU-halt cycles
  (`docs/SNES_F_ZERO.md`). Donkey Kong Country reaches the Kongo Jungle map
  and first playable Jungle Hijinxs scene with aligned Snes9x matches and
  active audio after fixing OAM byte-address VBlank reload, colour-math
  subtract-half clamping and VRAM read prefetch (`docs/SNES_DKC1_NOTES.md`).
  Donkey Kong Country 2 reaches the first playable Pirate Panic deck scene with
  aligned Snes9x matches outside Diddy's idle-pose box, OAM equal to its WRAM
  shadow and audio RMS 1.0007x after OAM VBlank/force-blank reload and top-edge
  sprite-wrap fixes (`docs/SNES_DKC2_NOTES.md`). Mega Man X2/X3 use the new
  experimental Capcom Cx4 coprocessor (cartridge type `$F3` at `$6000-$7FFF`);
  its self-test passes and both titles are listed in `docs/SNES.md` after
  maintainer compile/gameplay validation. The five Street Fighter titles
  (World Warrior, Turbo, The New, Fight Again, SFA2) reach first fights with
  controls/audio; aligned fight frames match Snes9x 1.63 at 0 px >4 (VRAM
  identical) after per-channel mid-frame HDMA replay, HBlank-bounded CPU PPU
  write replay, post-RDNMI NMI ordering and S-DD1 support
  (`docs/SNES_SF2*_NOTES.md`, `docs/SNES_SFA2_NOTES.md`). Follow-up
  fixes replay visible-period OAM/CGRAM uploads per scanline (fixing sprite
  frame-early jitter across the Street Fighter titles) and present the active
  display band so Fill Window stretches past forced-blank top/bottom bars
  (`docs/SNES_SF_BARS_NOTES.md`). The optional exact-ROM-gated **Apply
  Patches** setting applies the selective fast-upload patch to the SFA2 USA
  runtime copy (bulk uploader at `$C7:0452` -> 3 bytes per handshake, 17 blank
  gates retired, faster SPC receiver; other uploaders and IPL keep the stock
  one-byte protocol) and the four Sodom name corrections (KATANA -> SODOM on
  the life bar, select, VS and VS results screens), reducing the pre-fight
  stall from 181 to 49 frames while leaving the ROM, embedded trailer and
  `.snc` cache untouched; it is exposed only for that dump and covered by
  `snestests` plus packaged headless evidence (`docs/SNES_SFA2_NOTES.md`).
  The Super Street Fighter II - The New Challengers variant batch adds eight
  working ROMs (Europe `[f1]`, Italian, Spanish v0.95/v1.00, Japan, clean USA,
  French and the `(U) [h1]` hack) through their first fights with controls,
  Snes9x parity and active audio, documents the malformed `(E) [b1]` bad dump
  as invalid, and fixes hardware NMI/IRQ entry cycle accounting (7 emulation /
  8 native cycles) to eliminate an intermittent black bottom letterbox row
  (`y=214`) on those fight frames (`docs/SNES_SSF2NC_NOTES.md`).
  Super Mario All-Stars (U) [!] reaches World 1-1 in all four compilation
  games with working controls, Snes9x static-screen parity and active audio
  (RMS 1.0008x) after fixing manual `$4016/$4017` serial shift/latch state
  following auto-joypad (`docs/SNES_SMAS_NOTES.md`). Super Mario World 2:
  Yoshi's Island adds the experimental Super FX/GSU-2 baseline and reaches
  controllable Level 1-1 through the title/file menu/intro pages; title
  logo/island rows and menus match Snes9x 1.63 within RGB565 rounding with
  residual cloud/particle animation phase (`docs/SNES_YOSHIS_ISLAND_NOTES.md`).
  Super Mario Kart uses the experimental DSP-1 baseline and reaches the
  title, menus, character select, 50cc class and Mushroom Cup race with
  active audio (`docs/SNES_MARIO_KART_NOTES.md`); Star Fox, Star Fox 2
  (Beta) and the Super Mario World Hell Edition/Winter hacks are
  maintainer-validated on the current core. All current `roms/` dumps are
  maintainer-validated for playability (`docs/SNES.md`).
  Super Metroid's gameplay top-strip rendering defect remains
  unresolved, and dynamic fight/attract timing phases plus waveform/resampler
  audio validation remain open.
- **Tests:** `snestests` (112 tests: container/checksum/vectors including odd
  reset vectors, 65C816 decoder/interpreter/analysis, PPU windows/colour
  math/scanline timing/full BG-OBJ priority/mode-2 offset-per-tile/Mode7 affine/MPYL-VMAIN/negative OAM X/HDMA CGRAM palette
  snapshots/OBJ palette rule/HDMA late-disable snapshot/H-V timer IRQ/CPU
  register replay/last-HBlank OAM update/OAM byte address with VBlank/force-blank reload and sprite VPos wrap/DMA A1T-A1B bank wrap and CPU stall/CGWSEL half/COLDATA/HV-counter latch/HVBJOY HBlank/
  auto-joypad layout/manual serial `$4016/$4017` shift-latch state/OBJ equal-priority OAM order, Cx4 self-test/math/bus/ROM-load, GSU bus/ROM/RAM windows/register masks/program arithmetic/MULT/SMS/LMS/STOP IRQ/PLOT-RPIX/CPU IRQ delivery, DSP-1 HiROM mapping/status/SRAM isolation/multiply/inverse/range/radius/sin-cos/projection/raster protocol, S-DD1 register/mirror/MMC/decompression/cache-bank exclusion, mid-frame HDMA A2A/NTRL resume and mode-2 double writes, HDMA enable after scanline start applies next line, HBlank-bounded CPU write replay, visible-period OAM/CGRAM per-line replay, active display band tracking, presentation crop/fill geometry, exact-hash SFA2 Apply Patches (fast upload/Sodom) overlay, post-RDNMI NMI delay, hardware NMI/IRQ interrupt-entry cycle accounting, SPC700/IPL/DSP synthetic audio including full-scale
  Gaussian loop-boundary/End+Mute and index-first IPL port-write timing, JIT differential/cache
  round-trip/machine 400-frame differential, embed round trip, release
  packaging, cache key, separate SNES game id, SNES settings/bindings
  round-trip) plus the Mega Drive-side test that the `MDROM1` reader ignores
  `SNESROM1` trailers.

Still planned: S-DSP/SPC700 exact pipeline/resampler accuracy and waveform-level
Snes9x validation (full-scale Gaussian DSP RMS now matches Snes9x within ~1-2%
on the current batch), complete PPU modes 2-6,
mosaic and exact mid-frame timing, resolution of Super Metroid's gameplay
top-strip defect, broader Snes9x gameplay/control comparisons, SRAM
persistence, formal control-input validation, JIT inlining of hot operations,
and the full compatibility evidence in `docs/SNES.md` before any SNES
support claim.

## Mega Drive platform (first platform) - Phases 1-8

The phases below describe the Sega Mega Drive implementation only.

## Phase 1 — Foundation (complete)

- Project structure, CMake, build script
- ROM inspection and header parsing
- Initial architecture documentation
- Launcher skeleton

## Phase 2 — ROM Analysis (complete for static subset)

- Header validation
- 68000 decoder and disassembler
- Recursive control-flow analysis
- Instruction coverage report
- Static limitation: computed jumps require runtime discovery

## Phase 3 — Recompiler (complete, iterating)

- IR, builder, optimizer
- x86-64 emitter and backend
- Native runtime and dispatcher
- Differential JIT/interpreter tests
- Persistent cache with validation
- Known work: performance-oriented register/flag allocation, RAM fast paths

## Phase 4 — Hardware (substantial, not complete)

- Bus, work RAM, bank registers
- VDP registers, VRAM/CRAM/VSRAM, DMA, planes, window, sprites, shadow/highlight
- Interrupts, controllers
- Z80 interpreter and reset/bus behavior
- YM2612/PSG/WASAPI
- Remaining: exact VDP timing/FIFO, interlace, accurate FM, Z80 bus timing,
  I/O edge cases

## Launcher GUI

- Native dark Win32 launcher and matching dark settings dialog
- ROM browse/validation/info
- Staged recompilation + progress + log
- Settings persistence (including region-sensitive hardware behaviour documented
  in `COMPATIBILITY.md`)
- Cache clear
- D3D11 game window, integer scaling, VSync, window modes
- WASAPI audio and XInput

## Phase 6 — Compatibility (in progress)

- Shinobi III boots, initializes the VDP/Z80, decompresses assets and renders the
  intro story, title screen and attract-mode gameplay; it runs for 40,000+ frames
  without resetting.
- The title/OPTIONS screens, the Round 1-1 forest, the lava cavern, the Round 1-2
  waterfall cavern and the Round 1 boss are playable with keyboard/controller.
- Fixed: the Round 1 boss black screen caused by a JIT `MOVEM.L (An)+` defect that
  corrupted the stack pointer and jumped to the boot code
  (`docs/COMPATIBILITY.md`, defect 13).
- Next: scripted/bot traversal of the remaining rounds, audio validation against a
  reference recording, interlace and optional visual accuracy features.

## Phase 7 — Performance (partially addressed)

- 60 FPS presentation pacing implemented
- Headless emulation far above real time
- Profiling counters exposed
- Remaining: VDP sprite caching, flag/register allocation in JIT, audio optimization

## Phase 8 — Finalization (partial)

- Automated tests: passing (see `TESTING.md` for the suite and how to run it)
- Documentation set: complete for the Mega Drive platform; per-platform
  documents are added as future platforms land (Phase 9)
- Release build: works (self-contained `Release\` folder with the ROM embedded)
- Remaining: complete compatibility evidence across all rounds, audio validation,
  reference screenshots, final performance report

## Planned next commits

Mega Drive platform:

1. Scripted traversal of the remaining rounds (or replay of human-recorded input
   movies) to validate bosses, scrolling and the round-clear flow.
2. Validate YM2612/PSG against reference recordings.
3. Optimize VDP sprite parsing and JIT flags.
4. Add an automated boot-to-title-screen integration test with a user-supplied ROM.
5. Implement interlace and the remaining visual accuracy features.

Multi-platform expansion (Phase 9):

6. Define and implement the per-platform boundary (ROM identification,
   guest-frontend and cache-keying interfaces, machine composition,
   launcher platform selection) with the Mega Drive pipeline as the first
   instance - no behaviour change for existing Mega Drive games/caches
   beyond what a deliberate cache-version bump documents.
7. **SNES (chosen next platform, started):** the container layer, `SNESROM1`
   embed identity, `.snc` cache keying, `ReleaseSNES` packaging, `snescore`
   targets and `docs/SNES*.md` documentation are in place. Next: implement
   the 65C816 decoder/interpreter/JIT, then the PPU/APU hardware model.
8. Implement that platform end to end per Phase 9 step 3, with its own
   documents and compatibility evidence (`docs/SNES.md`), before
   claiming any support.
