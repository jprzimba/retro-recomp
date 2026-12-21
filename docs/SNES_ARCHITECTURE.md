# SNES core architecture (experimental pipeline, implemented baseline)

This document describes how the Super Nintendo core is structured. It covers
the SNES core only; the Mega Drive core's architecture is
`docs/ARCHITECTURE.md`.

**Status:** the pipeline runs end to end in the launcher ? ROM container ? static
analysis ? SNES IR ? native x64 JIT ? persistent `.snc` cache ? SNES machine
(65C816 + experimental PPU + SPC700/S-DSP audio + DMA + MMIO) ? `snesgame` host
with the ROM embedded in `ReleaseSNES/<ROM>.exe`. It is **experimental**: the
SPC700/S-DSP audio baseline works (full-scale BRR/Gaussian DSP; headless RMS
within ~1-2% of Snes9x 1.63 on the current batch; host resampler and exact
pipeline/waveform accuracy remain open), the PPU has an experimental window/colour-math/general-HDMA/
per-scanline-CPU-replay model with H/V timer IRQ and SLHV counter latch,
incomplete modes 2-6, no mosaic and approximate dot-level mid-frame timing, and
an experimental Capcom Cx4 coprocessor serves Mega Man X2/X3, an
experimental S-DD1 coprocessor serves Street Fighter Alpha 2, an
experimental Super FX/GSU-2 baseline serves Super Mario World 2: Yoshi's
Island, Star Fox and Star Fox 2, and an experimental DSP-1 baseline serves
Super Mario Kart. Twenty-eight titles (36 validated ROM variants, including
eight additional Super Street Fighter II - The New Challengers dumps) are
listed in `docs/SNES.md` (Donkey Kong
Country 3 and Mega Man X2/X3 were validated separately by the maintainer);
every dump currently in `roms/` is maintainer-validated, but
no SNES game has completed
the compatibility evidence standard yet (`docs/SNES.md`).

## Core separation

The SNES core is a **separate library from the Mega Drive core** so the two
platforms can be maintained independently and a Mega Drive change can never
alter SNES behaviour (or vice versa):

| Target | Kind | Contents |
|---|---|---|
| `snescore` | static library (`src/core/snes/`) | whole SNES core: ROM container, cache identity, embed/release helpers, 65C816 frontend, recompiler/JIT, bus/PPU/APU/machine |
| `snesretrotool` | console tool (`tools/snesretrotool.cpp`) | `info`/`validate`/`analyze`/`disasm`/`frames`/`run`/`convert` (convert runs recompile + ReleaseSNES packaging) |
| `snesgame` | Win32 game host (`src/snesgame/main.cpp` + `renderer/d3d11_renderer.cpp`, icon `resources/snesgame.rc`) | reads the embedded `SNESROM1` ROM + `.snc` cache, loads `settings.ini`, runs the machine, presents the framebuffer |
| `snestests` | test runner (`tests/test_snes_*.cpp`) | container, 65C816, PPU, JIT/cache/machine, embed/release/cache-key tests |

`retrocore`, `retrotool`, `retrotests` and `retrogame` keep their Mega Drive
behaviour, caches, `MDROM1` trailer and `Release/` folder untouched;
`retrolauncher` links both `retrocore` and `snescore` and routes SNES ROMs to
the SNES pipeline. Each platform core has its own directory: Mega Drive in
`src/core/megadrive/`, SNES in `src/core/snes/`. Shared code is limited to genuinely
generic helpers (`common/sha256.*`, `common/crc32.*`, `common/paths.*`,
`common/types.h`, `common/log.*`, `common/x64/emitter.*`, the shared
presentation settings in `common/game_settings.h`, and the platform-neutral
PlayStation HID report parser in `common/sony_pad.*`), compiled into both
libraries/hosts where needed. SNES controller bindings and SNES game identity
live in `src/core/snes/input.h` and `src/core/snes/game_id.*`, never in the Mega Drive
`input.*` or `game_id.*` tables; the known-hash table currently covers Super
Mario World, Chrono Trigger, Contra III, Super Castlevania IV and Super
Metroid.

Conventions: namespace `RetroRecomp`; the SNES core lives in
`RetroRecomp::snes` under `src/core/snes/`, separate from the Mega Drive core under
`src/core/megadrive/`.

## File layout

```
src/core/snes/rom.h|.cpp              SNES ROM container (SMC strip, header, checksum)
src/core/snes/cache.h|.cpp            SNES cache keying/version (.snc)
src/core/snes/embedded_rom.h|.cpp     SNESROM1 trailer reader/writer
src/core/snes/release.h|.cpp          ReleaseSNES packaging (embed + cache)
src/core/snes/bus.h|.cpp              LoROM/HiROM/WRAM/SRAM map + SnesIo hook
src/core/snes/cx4.h|.cpp              Capcom Cx4 coprocessor (Mega Man X2/X3)
src/core/snes/gsu.h|.cpp              Super FX/GSU-2 coprocessor baseline (Yoshi's Island/Star Fox)
src/core/snes/dsp1.h|.cpp             DSP-1 coprocessor command layer (Super Mario Kart)
src/core/snes/dsp1_tables.h           DSP-1 numeric lookup tables
src/common/presentation.h        shared active-source-rect/viewport geometry
src/core/snes/sdd1.h|.cpp             S-DD1 DMA decompression coprocessor (Street Fighter Alpha 2)
src/core/snes/patches.h|.cpp          exact-hash in-memory game fixes (SFA2 fight-delay patch)
src/core/snes/cpu/state.h             SnesCpuState + flags (ABI field order)
src/core/snes/cpu/decoder.h|.cpp      65C816 decoder (all 256 opcodes)
src/core/snes/cpu/disasm.h|.cpp       65C816 disassembler
src/core/snes/cpu/interp.h|.cpp       reference interpreter + interrupt delivery
src/core/snes/cpu/analysis.h|.cpp     recursive-descent static analysis
src/core/snes/recompiler/ir.h|.cpp    SNES block IR (resolved encodings/widths)
src/core/snes/recompiler/jit.h|.cpp   native x64 block compiler + .snc cache I/O
src/core/snes/recompiler/recompiler.h|.cpp  validate -> analyze -> compile -> cache
src/core/snes/ppu.h|.cpp              PPU registers, VRAM/CGRAM/OAM, renderer
src/core/snes/apu.h|.cpp              APU mailbox, IPL protocol, timers, ARAM, audio resampling
src/core/snes/apu/spc700.h|.cpp       SPC700 CPU interpreter
src/core/snes/apu/dsp.h|.cpp          8-voice S-DSP (BRR, ADSR/GAIN, noise, echo/FIR)
src/core/snes/input.h                 SNES actions/bindings (separate from Mega Drive)
src/core/snes/settings.h              SNES host settings (common presentation + SNES bindings)
src/core/snes/game_id.h|.cpp          separate SNES game identity table
src/core/snes/machine.h|.cpp          CPU+JIT+PPU+APU+DMA+timing, frame loop (2 pads)
src/core/snes/save_state.cpp           full SNES save-state serialization + validation
src/common/state_io.h                  shared binary state reader/writer (MD + SNES)
src/snesgame/main.cpp            standalone game host (embedded ROM + .snc + settings.ini)
resources/snesgame.rc            generic game icon (id 2) for snesgame
tools/snesretrotool.cpp          diagnostics (info/validate/analyze/disasm/frames/run/convert)
tests/test_snes_rom.cpp          container tests (incl. the real SMW dump)
tests/test_snes_cpu.cpp          65C816 decoder/interpreter/analysis tests
tests/test_snes_ppu.cpp          PPU windows, colour math, HDMA/CPU replay, H/V IRQ/counter, joypad
tests/test_snes_cx4.cpp          Cx4 commands, bus mapping and ROM-load tests
tests/test_snes_gsu.cpp          GSU bus/register/program/plot/IRQ tests
tests/test_snes_dsp1.cpp         DSP-1 mapping/protocol/command tests
tests/test_snes_sdd1.cpp         S-DD1 register/mirror/MMC/decompression tests
tests/test_presentation.cpp      active-band crop/fill geometry tests
tests/test_snes_jit.cpp          JIT differential, cache round-trip, SMW boot/audio
tests/test_snes_audio.cpp        synthetic SPC700/IPL/DSP audio tests
tests/test_snes_savestate.cpp    SRAM persistence + save-state differential/file/validation tests
tests/test_snes_platform.cpp     embed + release + cache-key + game-id + SNES settings + SFA2 patch tests
docs/SNES*.md                    platform documentation (this set)
```

## Execution pipeline (Phase 9 step 3)

The SNES pipeline follows the Mega Drive order (`AGENTS.md` §5):

1. **ROM validation** (done): `RetroRecomp::snes::SnesRom`.
2. **Guest decoder/disassembler/analysis** (done): 65C816 under
   `src/core/snes/cpu/`, single source of truth for encodings; recursive static
   analysis with a coverage/issue report.
3. **IR lowering** (done, baseline): `src/core/snes/recompiler/ir.*` resolves
   encodings, addressing modes and M/X widths at compile time; blocks end at
   control-flow/width-changing instructions so each block has a fixed E/M/X
   variant.
4. **Reference interpreter** (done): `snes/cpu/interp.*` executes the full
   65C816 instruction set through `SnesBus`; it is the differential oracle and
   can drive the machine (`SnesMachine::setUseJit(false)`).
5. **Differential tests** (done baseline): synthetic JIT/interpreter state
   equality, cache round-trip/validation, and 400 frames of Super Mario World
   with pixel-identical framebuffers, identical WRAM and active audio.
6. **Native backend** (done, baseline): x64 blocks
   `void block(SnesCpuState*)` (RCX = state in R15, same ABI pattern as Mega
   Drive) with native PC updates; instruction and relative-branch semantics
   (including taken/page-cross branch cycle penalties) call a semantic helper
   through `SnesCpuState::execHelper` (relocatable cached code). Blocks are
   keyed by 24-bit address + width bits;
   ROM blocks persist to `.snc`, while RAM-resident blocks are compared
   against their current WRAM bytes before every reuse and recompiled when
   self-modifying code changes them (RAM blocks are never saved). Inlining hot
   operations natively is planned.
7. **Hardware model** (done baseline): `bus.*` (ROM/WRAM/SRAM/MMIO),
   `cx4.*` (Capcom Cx4 coprocessor for LoROM cart type `$F3`: 8 KiB RAM at
   `$6000-$7FFF` in system banks, ROM reader, math/wireframe/sprite/OAM
   commands including the `$0E` self-test commands), `sdd1.*` (S-DD1
   `$4800-$4807` registers, `$43x2-$43x6` DMA shadow, `$C0-$FF` MMC bank
   windows and on-the-fly DMA decompression for Street Fighter Alpha 2;
   volatile `$20-$3F`/`$A0-$BF`/`$C0-$FF` blocks are excluded from the PC-keyed
   native cache and compiled on demand under the live mapping), `gsu.*`
   (experimental Super FX/GSU-2 baseline for LoROM cart types
   `$13/$14/$15/$1A`: `$3000-$32FF` register/cache window, 128 KiB shared GSU
   RAM windows, `$40-$5F`/GSU-2 `$C0-$FF` ROM windows, instructions/flags/ALT/
   cache/ROM buffer/MULT/BCD/plot/RPIX modes and STOP IRQ with CLSR/CFGR
   costs; Yoshi's Island/Star Fox), `dsp1.*` (experimental DSP-1 command
   layer for cartridge types `$03`/`$05`: HiROM/LoROM bus windows, data/status
   protocol, output drain and raster streaming, multiply/inverse/sin-cos/
   radius/range/length/rotate/polar/project/target/attitude-matrix/objective/
   subjective/dot commands with numeric lookup tables; Super Mario Kart,
   DSP-2/3/4 variants planned), `ppu.*`
   (registers, VRAM/CGRAM/OAM, modes 0/1/3/7, 16x16 BG tiles, 4bpp sprites,
   VMAIN remap/increment, windows, colour math including the CGWSEL.1 half
   transparent-subscreen fixed-colour rule, hidden scanline 0, general per-line
   HDMA register updates into per-row PPU snapshots with a hardware-style
   per-channel state machine (A2A/NTRL preloads, mid-frame enables,
   repeat/pause/termination, direct/indirect cursors and mode-2 double writes),
   frame-start HDMA snapshot and per-scanline CPU register replay bounded at
   HBlank start (dot 274), HDMA setup writes applied relative to the draw
   transfer point at H-counter ~1106 so a late `$420C` enable affects the
   next scanline, per-scanline visible-period OAM/CGRAM memory replay
   and active display-band tracking for host presentation, per-line COLDATA recompute,
   SLHV H/V counter latch, HVBJOY HBlank/VBlank flags, software renderer),
   `apu.*`, `apu/spc700.*`,
   `apu/dsp.*` (SPC700 CPU, IPL upload/re-entry, timers, mailbox, 8-voice S-DSP
   full-scale BRR/Gaussian/ADSR/noise/echo audio, 32 kHz->44.1 kHz resampling and host audio
   options, IPL high-level transfer waiting on both progress/data port
   writes so index-first uploaders work under per-instruction interpreter
   sync), `machine.*` (NTSC/PAL frame timing with real VBlank lengths,
   VBlank/NMI flags with a short post-RDNMI assertion delay, H/V timer IRQ
   (`$4200` bits 5-4, `$4207-$420A`, `$4211`),
   multiply/divide, 8 DMA channels including DMAP bit7 reverse B-bus->CPU
   transfers, A1T 16-bit offset wrap inside the fixed A1B bank and DMA CPU
   bus-halt cycles at 8 master clocks per byte, WRAM ports, auto-joypad layout
   verified against Snes9x, manual serial joypad `$4016/$4017` shift/latch
   state (auto-joypad leaves both shift indices at 16 until manual strobe;
   required by Super Mario All-Stars), GSU stepping in CPU-cycle slices
   including WAI and GSU IRQ delivery, general HDMA transfer). Planned: Snes9x
   audio waveform/pipeline/resampler accuracy, mosaic,
   modes 2-6, dot-level mid-frame timing and HDMA to storage ports remain
   planned; header-declared SRAM persistence and full save states are
   implemented (`saves/<game>.srm`, `saves/<game>_slotN.state`).
8. **Host integration** (done): `snesgame` executable reads the embedded
   `SNESROM1` ROM and `.snc` cache, logs the separate `SnesGameId`, loads
   `settings.ini` (window mode/size, vsync, integer scale, wide screen, fill
   window, anti-aliasing, Show FPS, SNES controller bindings), centres the
   window, handles resize, maps keyboard/Xbox/PlayStation pads (Sony Raw
   Input plus a DirectInput fallback for generic/parallel PS-style HID pads)
   through the
   SNES bindings, opens the F2 Extras modal settings dialog (live presentation
   changes plus the platform-aware Controls page for in-game Keyboard/Xbox/
   PlayStation remapping, saved back to settings.ini; the dialog is navigable
   with D-pad/left stick, face buttons and shoulders without the keyboard), and presents the
   framebuffer via
   D3D11 with the generic game icon; the launcher converts SNES ROMs to
   `ReleaseSNES/<ROM>.exe`, switches Settings > Controls to SNES remapping when
   a SNES ROM is loaded, writes/updates `settings.ini`, and launches them.
   Cartridge SRAM is persisted under `ReleaseSNES/saves/<game>.srm` and the host
   exposes 8 save-state slots in `saves/<game>_slot1..8.state` (F8 save, F9
   load, F6/F7 slot, F5 reset, current slot in the title bar). The
   shared `common/presentation.h` + D3D11 presenter crop the active SNES display
   band (`SnesFramebuffer::activeTop/activeBottom`) so Fill Window/wide-screen
   modes stretch/crop forced-blank top/bottom bars; Mega Drive keeps full
   320x224 geometry (active rows 22..214 in the Street Fighter batch). For the
   exact Street Fighter Alpha 2 (USA) dump only, the Extras Video & Audio page
   shows an SNES fixes group box with **Apply Patches** (`applySfa2Patches`),
   which enables the selective SPC700 fast-upload patch and the Sodom
   KATANA -> SODOM name corrections; accepting a change reloads/resets the game
   with `src/core/snes/patches.*` applied to the runtime copy (the launcher Audio
   category exposes the same row only for that ROM). Existing converted builds
   and `.snc` caches stay compatible because the sound patch only touches
   volatile S-DD1 bank `$C7`, which is never persisted.
9. **Compatibility evidence** (in progress): Super Mario World, Contra III,
   Super Castlevania IV, Chrono Trigger and Super Metroid convert and reach a
   first playable screen on the experimental core; the Super Mario World title
   frame and Castlevania IV menu match Snes9x 1.63 captures pixel-for-pixel,
   and JIT/interpreter differential runs exist for the titles recorded in
   `docs/SNES.md`. The current batch adds Mega Man X, Mortal Kombat,
   Mortal Kombat II, Mortal Kombat 3 and Ultimate Mortal Kombat 3 (first
   stage/fight reached headlessly; MGX/MK2 static frames match headless
   Snes9x 1.63 within RGB565 rounding; MK1 title gradient and fight progression
   fixed via CGWSEL.1 half math, per-line COLDATA, SLHV H/V latch and H/V timer
   IRQ; MK3/UMK3 title/story match after RGB565 quantisation, bottom HBlank
   rows match Snes9x, and both JIT and interpreter reach live fights after
   the APU IPL port-write fix; HVBJOY HBlank bit6 blanks Midway bottom rows
   correctly). F-Zero, Donkey Kong Country/2 and the five Street Fighter titles
   (World Warrior, Turbo, The New, Fight Again, Alpha 2) reach first
   races/stages/fights; the Street Fighter batch adds mid-frame HDMA channel
   replay, HBlank-bounded CPU PPU-write replay, post-RDNMI NMI ordering and
   S-DD1 decompression (`docs/SNES_SF2*_NOTES.md`, `docs/SNES_SFA2_NOTES.md`).
   The Super Street Fighter II - The New Challengers variant batch adds eight
   working region/translation/hack ROMs with first-fight/Snes9x parity and
   documents the malformed `(E) [b1]` dump as invalid; its hardware NMI/IRQ
   entry cycle accounting fix (7 emulation / 8 native cycles) removes an
   intermittent black bottom letterbox row (`docs/SNES_SSF2NC_NOTES.md`).
   Super Mario All-Stars reaches World 1-1 in all four compilation games with
   working controls, Snes9x static-screen parity and active audio after the
   `$4016/$4017` serial shift/latch fix (`docs/SNES_SMAS_NOTES.md`).
   Super Mario World 2: Yoshi's Island uses the experimental Super FX/GSU-2
   baseline and reaches controllable Level 1-1 through the title, file menu
   and intro pages; title logo/island rows and menus match Snes9x 1.63 within
   RGB565 rounding with residual cloud/particle animation phase
   (`docs/SNES_YOSHIS_ISLAND_NOTES.md`).
   Super Mario Kart uses the experimental DSP-1 baseline and reaches the
   title, menus, character select, 50cc class and Mushroom Cup race with
   active audio; Star Fox/Star Fox 2 (Beta) are maintainer-validated on the
   GSU baseline and Super Mario World Hell Edition/Winter on the SMW pipeline;
   all current `roms/` dumps are maintainer-validated for playability
   (`docs/SNES_MARIO_KART_NOTES.md`, `docs/SNES.md`).
   Full evidence (audio waveform/pipeline accuracy, formal controls, complete
   gameplay and broader PPU/Snes9x comparisons) is pending in
   `docs/SNES.md`.

## Cache identity

`src/core/snes/cache.h`: `kSnesCacheVersion` (currently 3), `kSnesCacheDirName` =
`snes_cache`, `kSnesCacheExtension` = `.snc`, and
`snesCacheKey(sha, guestStateLayout, hostBackend)` =
`snes-<layout>-<backend>-v<version>-<sha>`. Cache files (`jit.cpp`
`loadSnesCache`/`saveSnesCache`) are validated by magic (`SNRC`), version,
`sizeof(SnesCpuState)`, ROM size, ROM SHA-256, per-entry CRC-32 and trailing
`RET` (0xC3). Any mismatch rejects the cache instead of executing it.
