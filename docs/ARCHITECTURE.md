# Architecture

## Goals

1. Execute Sega Mega Drive 68000 game code as native Windows x86-64 code.
2. Model the hardware needed by Shinobi III accurately enough to preserve gameplay.
3. Keep the recompiler modular so new ROMs and CPU backends can be added.
4. Make every claim measurable: analysis reports, instruction coverage, JIT
   statistics, frame timing and differential tests.

## High-level components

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

### common
ROM loading and validation, SHA-256, CRC-32, path helpers, logging, and the
known-game registry (`game_id`: per-game behaviour is keyed on the ROM hash).

### recompiler/m68k
- `decoder`: encodes the 68000 instruction set into a structured `Insn`.
- `analysis`: recursive-descent discovery from reset and exception vectors.
- `disasm`: human-readable listing used by reports and diagnostics.
- `state`: architectural state, flags, stack helpers, exception delivery and
  complex instruction helpers shared by the JIT and interpreter.

### recompiler/ir
- Architecture-independent operations with explicit sizes and memory effects.
- `ir_builder`: 68000 instruction → IR basic block.
- `optimizer`: NOP removal, dead flag suppression, adjacent move elimination and
  constant folding.
- `ir_interp`: reference execution and fallback; used for differential testing.

### recompiler/x64
- `emitter`: hand-written x86-64 encoder for the required instruction forms.
- `codegen`: lowers IR to machine code using the Windows x64 ABI, with the state
  pointer in R15 and helpers for memory/complex operations.

### recompiler
- `jit`: block cache, compilation, on-demand execution and statistics.
- `cache`: persistent native-code cache, keyed by SHA-256 and validated per entry.
- `recompiler`: launcher-facing analysis/precompile/save workflow.

### hardware
- `memory/bus`: 68k and Z80 address maps, IO ports, DMA source access, and
  header-described battery SRAM (word/byte-even/byte-odd lanes, `.srm` file
  persistence; see defect 39 in `docs/COMPATIBILITY.md`).
- `vdp`: VRAM/CRAM/VSRAM, registers, DMA, status, interrupts, scanline renderer.
- `z80`: Z80 interpreter for the sound driver.
- `audio`: YM2612 (simplified FM), SN76489 PSG, stereo mixer.
- `controllers`: 3/6-button protocol and TH handling.

### runtime
- `machine`: hardware ownership, reset, frame/scanline loop, audio scheduling.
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
  `<ROM stem>.exe` (a copy of `mdgame.exe` with the ROM added as an `MDROM1`
  trailer), `settings.ini`, the native cache and `d3dcompiler_47.dll` when
  available. `settings.ini` is created only when missing; existing user changes
  are preserved across recompiles. No metadata file is generated. `mdgame.exe`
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
- The launcher and `mdgame` share the same native Settings dialog. In-game,
  **F2** (or controller Back+Start, or the window system menu's **Extras...**)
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

- Static analysis sees 298 blocks; runtime discovery is required for gameplay.
- VDP timing is line-granular; FIFO and exact DMA stalls are not modeled.
- YM2612/PSG are simplified and not yet validated against the soundtrack.
- Compatibility coverage past Round 1 is still being validated; current evidence
  and known issues are in `COMPATIBILITY.md`.
