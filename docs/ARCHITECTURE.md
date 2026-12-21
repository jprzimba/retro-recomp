# Architecture

**Scope.** Retro Recomp is a multi-platform retro recompiler for PC. This
document describes the architecture as it exists today — the Sega Mega Drive
platform, the first and currently only implemented one — plus the target
platform model that additional retro platforms are expected to fit. The
target model is a design goal, not implemented generality: see "Platform
model" below for what is shared today and what is still Mega Drive-specific.
A separate **SNES core** (`snescore`) is an experimental separate library with
its own ROM container, embed/cache identity and documentation
(`docs/SNES_ARCHITECTURE.md`). An experimental **PlayStation core**
(`psxcore`, `src/core/psx/`) adds its own disc container, `PSXCD100` trailer,
`.psxc` cache, `psxgame` host and `ReleasePSX/` folder; it stays
planned/unsupported (`docs/PSX_ARCHITECTURE.md`, `docs/PSX.md`).

## Goals

1. Execute retro guest CPU game code as native PC code. Today that means
   Sega Mega Drive 68000 code as native Windows x86-64 code.
2. Model the hardware needed by Shinobi III accurately enough to preserve gameplay.
3. Keep the recompiler modular so new ROMs, guest CPUs, platforms, and host
   backends can be added through the same pipeline (decoder → IR → reference
   interpreter → native backend → hardware model → evidence).
4. Make every claim measurable: analysis reports, instruction coverage, JIT
   statistics, frame timing and differential tests.
5. Add further retro platforms under that model without weakening the
   evidence standard: a platform is documented as supported only when its
   own pipeline runs real ROMs and passes its own differential tests.

## Platform model

Retro Recomp is organised in layers that repeat per platform. The table
states, honestly, which parts are already shared/core and which parts are
still shaped by the (only) Mega Drive implementation:

| Layer | Role | Status today |
|---|---|---|
| Host / presentation | Launcher UI, game window, D3D11/WASAPI output, keyboard/gamepad input | Implemented for Windows x86-64; built around the Mega Drive framebuffer (320×224), pad protocol, and 59.92 Hz pacing |
| Native host backend | Lowers IR to host machine code, JIT dispatcher, persistent cache | x86-64 emitter/codegen and cache exist, bound to the `M68KState` ABI and Windows x64 calling convention |
| IR + reference interpreter | Architecture-independent operations, optimizer, C++ interpreter used for differential testing | IR is architecture-neutral by design; the builder/interpreter are 68000-oriented (`megadrive/recompiler/m68k`, `megadrive/recompiler/ir`) |
| Guest CPU frontend (per platform) | Decoder, disassembler, static analysis, architectural state | The 68000 frontend (`megadrive/recompiler/m68k`) is the validated one; the experimental SNES core has a 65C816 frontend (`src/core/snes/cpu/`) and the experimental PSX core has a MIPS R3000A decoder/interpreter/GTE (`src/core/psx/cpu/`) |
| Platform hardware (per platform) | ROM format/identification, bus, video, audio, input, timing, battery persistence | The Mega Drive model is validated (`src/core/megadrive/hardware/`, `megadrive/rom`, `megadrive/runtime/machine`); the SNES core has an experimental bus/PPU/APU/machine (`src/core/snes/`) and the PSX core has an experimental ISO9660/CD, GPU, DMA/timers, SPU and joypad baseline (`src/core/psx/hardware/`); both stay unvalidated/unsupported, and the SEGA 32X is not part of them |

Generalising the platform boundary — a per-platform composition of guest
frontend + state + cache keying + hardware, selected by ROM identification in
the launcher — is future work (`docs/ROADMAP.md`). Until it lands, adding a
platform means adding its frontend and hardware alongside the Mega Drive
ones and wiring selection explicitly; no platform abstraction is claimed by
this document.

## SNES core (separate, experimental)

The Super Nintendo core is deliberately a **separate library** so Mega Drive
maintenance never touches it (and vice versa):

- Targets: `snescore` (static library), `snesretrotool` (diagnostics),
  `snesgame` (standalone game host) and `snestests` (its own test runner).
  `retrocore`, `retrotool`, `retrotests` and `retrogame` are unchanged;
  `retrolauncher` links both `retrocore` and `snescore`, identifies the
  console of the selected ROM and routes SNES images through the SNES
  conversion pipeline (`snes_cache/`, `ReleaseSNES/<ROM>.exe`).
- Sources: `src/core/snes/` — ROM container `rom.*`, cache identity `cache.*`,
  `embedded_rom.*` (SNESROM1 trailer), `release.*` (`ReleaseSNES/` packaging),
  `bus.*`, `ppu.*`, `apu.*`, `machine.*`, `cpu/` (65C816 decoder,
  disassembler, analysis, interpreter) and `recompiler/` (SNES IR, native x64
  JIT, `.snc` cache, conversion workflow). The whole SNES core lives in
  `src/core/snes/` next to the Mega Drive core in `src/core/megadrive/`;
  `src/common/` holds only platform-neutral helpers. Console identification
  lives in the neutral `src/common/platform_id.*` (compiled into `retrocore`):
  the SNES internal-header probe runs first, then the Mega Drive `SEGA`
  signature, then the file extension.
- Namespace `RetroRecomp::snes`; shared code is limited to generic helpers
  (`common/sha256`, `common/crc32`, `common/paths`, `common/types`,
  `common/log`, `common/x64/emitter`).
- The pipeline (65C816 → SNES IR → reference interpreter → native x64 JIT →
  experimental PPU/APU/DMA machine → `snesgame` host) is implemented as an
  experimental baseline; SPC700/S-DSP audio is functional but not yet Snes9x-audio-validated, modes 2-6 are incomplete, mosaic and exact mid-frame timing remain planned,
  and formal gameplay/control validation is in progress for five booting
  titles (`docs/SNES_ARCHITECTURE.md`, `docs/SNES.md`).

## PlayStation core (separate, experimental)

The PlayStation core is a third **separate library** with its own artifacts:

- Targets: `psxcore` (static library), `psxprobe` (headless BIOS/disc/audio
  diagnostics), `psxgame` (standalone host using `PSXCD100` embedded discs and
  `psx_cache/*.psxc`) and `psxtests` (24 tests). `retrolauncher` links
  `retrocore`, `snescore` and `psxcore`, identifies PSX disc content before the
  `.bin` fallback and routes PSX images through `ReleasePSX/`.
- Sources: `src/core/psx/` - disc container `disc.*`, `embedded_rom.*`
  (`PSXCD100`), `release.*`, `machine.*`, `cpu/` (MIPS R3000A, GTE, interrupts),
  `recompiler/jit.*` (baseline x64 JIT + `.psxc` cache), `hardware/` (bus,
  BIOS, RAM, DMA, GPU/software rasterizer, CD-ROM, timers, joypad, SPU
  baseline), `settings.h`, `input.h`.
- Requires a user-supplied 512 KiB BIOS; no HLE BIOS is implemented. Boots
  Crash Bandicoot (USA) to its intro logo with a real BIOS and matches the
  adapted MIT `pctation` reference rasterizer on checked frames, but remains
  experimental/unsupported (`docs/PSX_ARCHITECTURE.md`, `docs/PSX.md`).

## High-level components

Current Mega Drive system:

```
+----------------------------- Launcher (Win32) ------------------------------+
| ROM selection | validation | recompilation workflow | settings | log viewer |
+----------------------+--------------------------------------+---------------+
                       |                                      |
                       v                                      v
             +-------------------+                  +----------------------+
             |   Recompiler      |                  |      GameHost        |
             | analysis + JIT    |                  |  window, D3D11, WASAPI |
             +---------+---------+                  +----------+-----------+
                       |                                      |
                       v                                      v
        +---------------------------- Machine (60 Hz) ----------------------+
        | 68000 state  <── native blocks / reference interpreter            |
        | Bus ── ROM, 64K RAM, battery SRAM (.srm), IO, Z80 RAM, YM2612, PSG, VDP |
        | VDP ── per-line rendering into 320x224 ARGB framebuffer            |
        | Z80 ── sound driver; YM2612 + PSG mix into AudioMixer              |
        +--------------------------------------------------------------------+
```

## Execution model

- The machine advances in **scanlines**. For NTSC, a frame is 262 lines and the
  68000 budget is 128,006 cycles (7,670,453 Hz / 59.922751 Hz).
- At the start of each line the VDP updates its status and interrupt lines.
  VInt is delivered at line 224 (vector 30, level 6); HInt uses the VDP line
  counter and vector 28 (level 4).
- The 68000 runs blocks of recompiled code until the line cycle target is reached.
  Blocks end at control flow or after a bounded number of instructions, so
  interrupts are checked at regular boundaries.
- The Z80 runs its own cycle budget per line (59,736 cycles per frame) when the
  bus is granted and reset is released.
- The VDP renders the line using the state at that moment, preserving raster
  scroll changes.
- Audio is generated per scanline in fractional 48 kHz samples and pushed to a
  lock-free ring consumed by WASAPI.

## Modules

Directory layout: each platform core lives under `src/core/<platform>/`; the Mega
Drive core is `src/core/megadrive/` and the SNES core is `src/core/snes/`; `src/common/`
holds only platform-neutral helpers.

As implemented today (the Mega Drive platform, `src/core/megadrive/`):

### common (platform-neutral)
SHA-256, CRC-32, path helpers, logging, console identification
(`platform_id`) and shared types.

### megadrive (ROM and game identity)
ROM loading and validation (Mega Drive header/checksum format),
`embedded_rom` (`MDROM1` trailer), `game_release` (`Release/` packaging) and
the known-game registry (`game_id`: Mega Drive per-game behaviour is keyed on the ROM
hash).

### megadrive/recompiler/m68k
- `decoder`: encodes the 68000 instruction set into a structured `Insn`.
- `analysis`: recursive-descent discovery from reset and exception vectors.
- `disasm`: human-readable listing used by reports and diagnostics.
- `state`: architectural state, flags, stack helpers, exception delivery and
  complex instruction helpers shared by the JIT and interpreter.

### megadrive/recompiler/ir
- Architecture-independent operations with explicit sizes and memory effects.
- `ir_builder`: 68000 instruction → IR basic block.
- `optimizer`: NOP removal, dead flag suppression, adjacent move elimination and
  constant folding.
- `ir_interp`: reference execution and fallback; used for differential testing.

### megadrive/recompiler/x64
- `emitter`: hand-written x86-64 encoder for the required instruction forms.
- `codegen`: lowers IR to machine code using the Windows x64 ABI, with the state
  pointer in R15 and helpers for memory/complex operations.

### megadrive/recompiler
- `jit`: block cache, compilation, on-demand execution and statistics.
- `cache`: persistent native-code cache, keyed by SHA-256 and validated per entry.
- `recompiler`: launcher-facing analysis/precompile/save workflow.

### megadrive/hardware
- `memory/bus`: 68k and Z80 address maps, IO ports, DMA source access, and
  header-described battery SRAM/FRAM (word/byte-even/byte-odd lanes) plus
  serial EEPROM (`$E8`), with atomic `.srm` persistence under `saves/`; see
  defect 39 in `docs/COMPATIBILITY.md`.
- `vdp`: VRAM/CRAM/VSRAM, registers, DMA, status, interrupts, scanline renderer.
- `z80`: Z80 interpreter for the sound driver.
- `audio`: YM2612 (simplified FM), SN76489 PSG, stereo mixer.
- `controllers`: 3/6-button protocol and TH handling.

### megadrive/runtime
- `machine`: hardware ownership, reset, frame/scanline loop, audio scheduling.
- `save_state`: complete Mega Drive snapshot serialization (68000, RAM, SRAM/
  EEPROM, VDP, Z80, YM2612, PSG, pads, timing) keyed to the ROM SHA-256.
- `framebuffer`: 320×224 ARGB, PPM/BMP screenshots.
- `input`: launcher-independent input state.
- `game_mods`: native game mods built on recompiler hooks (no ROM patching).
  The hook API (`Jit::setHook` / `Machine::setHook`) installs a host callback on
  a guest address; it runs at block boundaries, receives the live `M68KState`
  and may redirect execution by changing `pc`. Hooks cost one hash lookup per
  block only while any hook is installed. `installExtrasMod` is the first user:
  it adds an EXTRAS entry below OPTIONS in the Shinobi III title menu by
  extending the cursor wrap and drawing the label with the game's own font.
  Choosing it parks the game's main-loop routine on a ROM `RTS` and opens a
  host-driven settings page (drawn in the game's font into plane A) that mirrors
  the launcher's settings; B restores the title screen. `installGa2ExtrasMod`
  is the same mod for Golden Axe II, whose menu lives on plane B with a
  tile-stream textbox: it extends the item count in the cursor update,
  intercepts the arrow draw for the added row, opens the page from the
  confirm dispatch instead of the game's next state, and draws the page
  on plane B with the GA2 font (glyphs for digits and A-Z only).
  `installGa1ExtrasMod` does the same for Golden Axe I (US and JP dumps
  share the menu code): the mode-menu cursor wrap is extended at the
  state-$08 tick, the page is drawn on plane A with the tile-$300 font,
  and the label is cleared when the dispatch leaves the menu.
  `installGa3ExtrasMod` (Golden Axe III, plane A, tile = ASCII) and
  `installNinjaExtrasMod` (3 Ninjas Kick Back, menu item-routine chain
  with the page drawn into the plane shadow buffer) follow the same
  shape. The Streets of Rage trilogy mods mirror them per game:
  `installSor1ExtrasMod` (mode step at `$1104`, raw tile-index font on
  plane A), `installSor2ExtrasMod` (post-wait tick hook, plane-B page
  with `$8760 + ASCII` cells) and `installSor3ExtrasMod` (appended
  below BATTLE; plane-A page with the fixed-order font).

### renderer / launcher
- Direct3D 11 full-screen textured triangle, nearest sampling, integer scaling,
  optional FXAA post-processing at back-buffer resolution.
- WASAPI shared-mode event-driven audio thread.
- Win32 launcher with owner-drawn dark controls and a recompilation log.
- After recompilation the launcher packages `<projectRoot>/Release`:
  `<ROM stem>.exe` (a copy of `retrogame.exe` with the ROM added as an `MDROM1`
  trailer), `settings.ini`, the native cache and `d3dcompiler_47.dll` when
  available. `settings.ini` is created only when missing; existing user changes
  are preserved across recompiles. No metadata file is generated. `retrogame.exe`
  has no launcher UI; it reads the embedded ROM (falling back to legacy
  `game.ini` for old builds) and uses its own folder as the cache and screenshot
  base.
- The launcher's **Start Game** launches the packaged executable as a child
  process and waits for it, so the generated build is exactly what the user
  plays. Reopening the launcher verifies the embedded ROM hash and cache and
  enables Play without recompilation.
- The generated executable is self-contained for the ROM: the original ROM file
  and any metadata file are not required to play. The embedded image is
  user-supplied data and must not be redistributed; `Release/` is gitignored.
- The launcher and `retrogame` share the same native Settings dialog. In-game,
  **F2** (or controller Back+Start / L3+R3, or the window system menu's **Extras...**)
  opens it as an Extras panel. The frame loop is blocked while the modal dialog
  runs (emulation paused), audio is stopped and restarted, and accepted changes
  are applied live and saved to the build's `settings.ini`.
- Title-menu EXTRAS entries (Shinobi III, Golden Axe I/II/III, 3 Ninjas
  Kick Back, Streets of Rage 1/2/3) are host hooks on the running code,
  not ROM patches; the ROM image is never modified.

## Threading

- Launcher UI thread: UI and recompilation worker coordination.
- Recompilation worker: analysis and precompilation; posts progress messages.
- Game thread: owns the game window, D3D11 device, machine and frame loop. It has
  a 16 MB stack to keep driver/compiler calls safe.
- Audio thread: WASAPI render loop; pulls from the lock-free `AudioMixer` ring.

The 68000, VDP, Z80 and audio mixing are deterministic and run on the game thread.
Audio output is decoupled only through the ring buffer.

## Design decisions

- **JIT instead of static-only translation:** Shinobi III uses computed jumps and
  jump tables. Static recursive descent cannot discover all reachable code; blocks
  are therefore compiled on demand and added to the cache.
- **IR between decoder and x64:** enables testing against an interpreter and keeps
  the backend replaceable.
- **Native flags materialization:** condition codes are stored in `M68KState` after
  each flag-affecting instruction. This is slower than keeping flags in host
  registers but far simpler to verify and correct. It is still far above the
  required throughput.
- **Helpers for complex semantics:** memory, division, BCD, shifts with X, and
  exceptions are C++ helpers. The instruction stream itself is native code; it is
  not interpreted.

## Limitations

- Only one platform is implemented: the Mega Drive core in `src/core/megadrive/`
  (`recompiler/m68k/`, `hardware/`, the Mega Drive-shaped `Machine`/`Bus`/`Rom`)
  reflects that. The SNES core in `src/core/snes/` currently has only its container,
  embed/cache identity and release packaging (no execution pipeline). The
  platform model above is the target shape for additional retro platforms,
  not a description of existing generality.
- Static analysis sees 298 blocks; runtime discovery is required for gameplay.
- VDP timing is line-granular; FIFO and exact DMA stalls are not modeled.
- YM2612/PSG are simplified and not yet validated against the soundtrack.
- Compatibility coverage past Round 1 is still being validated; current evidence
  and known issues are in `COMPATIBILITY.md`.
