# Retro Recomp

Retro Recomp is a native recompilation project for retro platforms on PC. It
analyses a ROM, translates the guest CPU's game code into native host machine
code, runs that code against a model of the original hardware, and presents the
result through a native window.

**Retro Recomp was originally developed for the Sega Mega Drive, and that is
still its first — and currently only — implemented platform:** Motorola 68000
game code is translated to native Windows x86-64 machine code and run against
the Mega Drive hardware model in this repository (VDP, Z80 sound subsystem,
YM2612/PSG audio, controllers, bus, DMA, cartridge SRAM/FRAM/EEPROM saves and
save-state slots).

**Adding more retro platforms, recompiled to PC the same way, is the project's
goal from here on.** No other platform is implemented or supported yet; future
platforms must go through the same decoder → IR → reference interpreter →
native backend → hardware model → compatibility-evidence pipeline before they
are documented as supported (see `docs/ROADMAP.md`).

**Initial target (Mega Drive):** `Shinobi III.bin` (Japanese title: *The Super Shinobi II*).

> **ROM notice:** Game ROMs are copyrighted. They are intentionally excluded
> from this repository. Place a legally obtained dump in the project root or select
> it in the launcher. The application never modifies the ROM file.

> **Naming note:** the executables and library were renamed from their legacy
> `md*` names to `retrolauncher.exe`, `retrogame.exe`, `retrotool.exe`,
> `retrotests.exe` and `retrocore`. A few legacy identifiers are kept on
> purpose for compatibility: the `.mdc` cache extension, the `MDROM1`
> embedded-ROM trailer, and the `MD_*` diagnostic environment variables.
> See `docs/BUILD.md`.

---

## Platforms

| Platform | Status in Retro Recomp | Pipeline today |
|---|---|---|
| Sega Mega Drive / Genesis | **Implemented - the first platform** | 68000 decoder/disassembler and static analysis → architecture-independent IR → reference IR interpreter (differential testing) → x86-64 JIT with persistent cache, running on the Mega Drive hardware model; 243 games validated to first gameplay (see [COMPATIBILITY.md](docs/COMPATIBILITY.md)) |
| Super Nintendo / SNES | **Experimental - separate `snescore` pipeline (not validated)** | Full 65C816 frontend + baseline native x64 JIT, `.snc` persistent cache, SNES machine (LoROM/HiROM/ExHiROM/WRAM/SRAM, PAL/NTSC region timing with real VBlank lengths, H/V timer IRQ, experimental PPU renderer with modes 0/1/3/7, 16x16 BG tiles, windows, colour math including CGWSEL.1 half transparent-subscreen fixed colour, per-scanline CPU/HDMA register replay, visible-frame PPU memory capture before the final HBlank and frame-start HDMA snapshots, per-line COLDATA gradients and CGRAM palette snapshots, mode-2/4/6 offset-per-tile scroll overrides, full BG/OBJ layer priority order, negative 9-bit OAM X wrapping, SLHV H/V counter latch, HVBJOY HBlank flag, SPC700 CPU + S-DSP audio (full SPC700 opcode interpreter, timers/mailbox/IPL upload including re-entry and both data/index port-write orders, 8-voice BRR/ADSR/GAIN/noise/echo DSP with full 16-bit BRR scaling and 512-entry Gaussian interpolation, 32 kHz->44.1 kHz resampling, WASAPI output and working audio settings), 8 DMA channels including reverse B-bus->CPU transfers, A1T 16-bit wrapping inside fixed A1B and DMA CPU bus-halt cycles, VBlank/NMI, two joypads with Snes9x-verified auto-joypad layout and manual `$4016/$4017` serial shift/latch state (Super Mario All-Stars input routing), separate SNES game IDs, experimental Capcom Cx4 coprocessor at `$6000-$7FFF` for cartridge type `$F3` with 8 KiB RAM, math/wireframe/sprite/OAM/scale-rotate commands and ROM loads, experimental S-DD1 DMA decompression coprocessor, experimental Super FX/GSU-2 coprocessor baseline for Yoshi's Island/Star Fox/Star Fox 2 (`$3000-$32FF` registers, 128 KiB shared GSU RAM, ROM windows, full instruction/ALT/plot/RPIX/ROM-buffer support, continuous CPU-slice stepping and IRQ), experimental DSP-1 command baseline for Super Mario Kart (`$03`/`$05` HiROM/LoROM windows, data/status protocol, math/projection/raster commands), mid-frame HDMA channel replay with preloaded A2A/NTRL and late-scanline HDMA start-point timing, HBlank-bounded CPU PPU-register replay and post-RDNMI NMI ordering, per-scanline visible-period OAM/CGRAM write replay, active SNES display-band cropping for letterboxed titles in the shared presentation path, and the optional exact-ROM-gated SFA2 **Apply Patches** set: fast pre-fight upload plus Sodom name correction), `snesretrotool`/`snestests` (121 tests), `snesgame` host (settings.ini, centered/resizable window, F2 Extras settings panel with in-game Keyboard/Xbox/PlayStation remapping for SNES actions, SNES-only control remapping, game icon, `--headless` smoke-test mode, native SRAM `.srm` saves under `saves/` and 8-slot save states) and `ReleaseSNES/` packaging. Shared graphics profiles (`docs/REMASTER.md`): Classic keeps the original D3D11 pixel-art renderer; Enhanced uses a D3D12 compute relighting path built from per-pixel `SceneMetadata`; RTX Remastered uses D3D12 DXR ray-traced shadows, ambient occlusion and reflections over a height field reconstructed from the same metadata, with optional NVIDIA DLSS Super Resolution/DLAA (NGX SDK auto-downloaded by `compile.bat` into `third_party/dlss`, with graceful fallback when unavailable). These new renderer paths are experimental and do not change the platform support status. The launcher converts SNES ROMs to self-contained `ReleaseSNES/<ROM>.exe`; Super Mario World, Chrono Trigger, Contra III, Super Castlevania IV, Super Metroid and the current batch (Mega Man X, Mortal Kombat, Mortal Kombat II, Mortal Kombat 3, Ultimate Mortal Kombat 3, F-Zero, Donkey Kong Country, Donkey Kong Country 2, Mega Man X 2, Mega Man X 3, Street Fighter II: The World Warrior, Street Fighter II Turbo: Hyper Fighting, Street Fighter II - The New, Street Fighter II - Fight Again, Street Fighter Alpha 2, Super Mario All-Stars, Super Mario World 2: Yoshi's Island, Super Mario Kart, Star Fox, Star Fox 2 (Beta), Super Mario World Hell Edition, Super Mario World Winter, and eight additional Super Street Fighter II - The New Challengers region/translation/hack variants) boot and reach a first playable stage/fight/race (see [SNES documentation](docs/SNES.md)), with JIT/interpreter differential checks and active SPC700/S-DSP audio; headless Snes9x 1.63 comparisons match static MGX/MK1/MK2/MK3/UMK3 frames within RGB565 rounding (MK3/UMK3 bottom HBlank-blanked rows match too), and MK3/UMK3 JIT-vs-interpreter title frames are pixel-identical after the APU IPL port-write fix. Still unvalidated: full S-DSP waveform/pipeline-timing accuracy and host resampler quality (post-fix RMS matches Snes9x 1.63 within ~1-2% on the current batch), modes 2-6 are incomplete and mosaic/dot-level mid-frame timing are missing, dynamic fight timing/RNG phases differ, Super Metroid has an unresolved gameplay top-strip defect, and no SNES game has completed the full compatibility evidence standard yet |
| PlayStation (PSX) | **Experimental — separate `psxcore` pipeline (planned/unsupported)** | Content-based PSX disc identification before Mega Drive `.bin` fallback (ISO9660 `PLAYSTATION` PVD, `.cue`, PS-X EXE); ISO9660/SYSTEM.CNF boot parser; MIPS R3000A interpreter + GTE subset + baseline native x64 JIT and `.psxc` persistent cache; software GPU rasterizer, DMA, timers/IRQs, CD-ROM, digital joypad and experimental ADPCM SPU; `psxgame` host with `PSXCD100`/`PSXCD200` embedded disc (multi-track CUE data + audio tracks kept in one executable), user-supplied 512 KiB BIOS requirement, F2 Extras, PlayStation 16-action controller remapping, WASAPI audio, shared graphics profiles, `--headless`, async disc loading/packaging with live percentage progress in the launcher; `ReleasePSX/` packaging, PS1 memory cards 1/2 persisted as raw 128 KiB `memory_card_1.mcd`/`memory_card_2.mcd` next to the game executable, 8-slot save states under `saves/<game>_slot1..8.state` next to the executable (F8/F9 save/load, F6/F7 slot), and `psxtests` (58 tests). Boots Crash Bandicoot through the BIOS intro/logo to the title screen with continuous SPU audio (BIOS intro and game music/SFX) and fixed CP0/GTE/GPU color paths, and boots Jackie Chan Stuntmaster through the BIOS to its intro movie and title screen (24-bit packed MPEG-style MDEC stream, CD streaming/DMA and SPU audio); Tekken 3 streams XA-ADPCM audio from its data track and decodes CD-DA tracks through the CD-ROM Play path; Yu-Gi-Oh! Forbidden Memories reaches its title and name-entry screens (with the selection cursor drawn via GPU line primitives); gameplay validation remains limited and GPU/GTE/SPU/MDEC/memory-card validation/two-player features remain incomplete - stays experimental and unsupported (see [docs/PSX.md](docs/PSX.md)) |
| Sega Master System | **Experimental - separate `smscore` pipeline (planned/unsupported)** | `.sms` ROM container with copier-header stripping and `TMR SEGA` footer parsing, own Z80 main-CPU frontend (full documented instruction set, block I/O, IM 0/1/2, NMI; validated against `zexdoc`), Sega 16 KiB bank mapper and cartridge RAM, 8 KiB work RAM, Mode 4 VDP (VRAM/CRAM, control/data ports, frame/line interrupts, sprite overflow/collision, SMS1 pattern/name-table masks, per-line background + sprite rendering, 192/224/240-line modes, NTSC/PAL timing, V counter) and SN76489 PSG; `smsgame` standalone host (window, shared graphics profiles, WASAPI PSG audio, SMS controller remapping, F2 Extras), `smsprobe`/`z80exer`/`smstests` tooling, launcher identification (`.sms` including inside archives) and `ReleaseSMS` packaging (host executable with an embedded `SMSROM01` ROM). Sonic the Hedgehog boots to its title screen and plays Green Hill Zone with graphics, HUD and PSG audio, matching a Kega Fusion capture of the title. No SMS native JIT/cache or save states yet, so it stays experimental and unsupported (see [docs/SMS.md](docs/SMS.md)) |
| Additional retro platforms | **Planned, not yet implemented** | Each new platform will need its own ROM format/handling, guest CPU decoder and state, IR lowering, reference interpreter and differential tests, native backend/JIT integration, hardware model, and compatibility evidence. Nothing beyond the Mega Drive is supported today, and no other platform is claimed here. |
| SEGA 32X | **Not supported by the current pipeline** | A genuine 32X ROM (e.g. RBI Baseball '95) fails its `MARS` mailbox check under the Genesis pipeline and is rejected; see `docs/COMPATIBILITY.md`. 32X support, if ever added, would be a separate platform effort. |

The host target today is Windows x86-64 (MSVC, Direct3D 11, WASAPI). Other host
backends are likewise future work, not current support.

---

## Screenshots

| Launcher — Play tab | Launcher — Settings tab |
|---|---|
| ![Launcher Play tab: ROM selection, recompile and start controls](docs/images/launcher-play.png) | ![Launcher Settings tab: Video settings with per-setting descriptions](docs/images/launcher-settings.png) |

![Launcher Settings Controls tab with remappable keyboard, Xbox and PlayStation bindings](docs/images/launcher-settings-controls.png)

---

## Current status (read this first)

The project contains a real, testable Mega Drive recompilation pipeline and a
working Windows launcher. It is **not yet a fully compatible Shinobi III runtime**,
and the Mega Drive is the only retro platform implemented so far. The table below
is the **Mega Drive platform's** status: it separates what is implemented and
verified from what remains. The Mega Drive games with a verified dump and
compatibility evidence are recorded in [COMPATIBILITY.md](docs/COMPATIBILITY.md);
future platforms document their own compatibility evidence once validated.

| Area | Status | Evidence |
|---|---|---|
| ROM parsing / validation | Implemented | Unit tests; Shinobi III header, SHA-256 and checksum reported |
| 68000 decoder | Broad 68000 coverage | Decoder tests; instruction histogram for Shinobi III |
| Static control-flow analysis | Implemented | 1,664 instructions / 298 blocks discovered in the ROM |
| IR + optimizer | Implemented | IR tests, constant folding, dead-flag suppression |
| x86-64 code generation | Implemented | Byte-level emitter tests; JIT vs. interpreter differential tests |
| Native execution runtime | Implemented | Shinobi III executes 40,000+ frames natively without resetting |
| Recompilation cache | Implemented | Save/load/CRC validation test; Shinobi III cache (~64 KB static) |
| VDP (VRAM/CRAM/VSRAM/DMA/planes/sprites) | Implemented, simplified timing | VDP unit tests, isolated plane-render test, correct DMA source addressing |
| Z80 | Interpreter with broad opcode coverage | Z80 unit tests; Shinobi III sound driver starts at `$0000` |
| YM2612 / PSG / WASAPI | Functional simplified core | Builds and produces a WASAPI stream; channel/key-on and envelope-rate defects fixed, timbre still not validated against the soundtrack |
| Launcher GUI | Implemented | Native dark Win32 UI, ROM selection, progress, settings, log |
| D3D11 game window | Implemented | 320×224 output, integer scaling, VSync, window modes (Window/Borderless/Fullscreen), FXAA |
| D3D12 Enhanced / RTX Remastered (DXR + DLSS) | Experimental | `SceneMetadata`-driven compute relighting (Enhanced) or per-frame height-field DXR ray-traced shadows/AO/reflections (RTX Remastered), optional NVIDIA DLSS Super Resolution/DLAA (NGX SDK v310.9.16), graceful D3D11/Enhanced fallback; verified on RTX 3060 with `rtxprobe` (`docs/REMASTER.md`) |
| Shinobi III intro / title | **Rendering correctly** | Intro story screens, title screen (`SHINOBI` logo, `PRESSIONE START`, ninja) and attract gameplay match Kega Fusion 3.64. See `docs/COMPATIBILITY.md`. |
| Interactive gameplay | **Playable through Round 1** | Title → OPTIONS → forest → lava cavern → waterfall cavern → Round 1 boss, verified in game and by replaying a recorded input movie. |
| Stable 60 FPS game presentation | Frame pacing implemented | Headless rendering runs above real time; presentation is paced to 59.92 Hz and measured at 59.8-60.0 FPS. |

No claim of full compatibility is made. The remaining compatibility work is
documented with concrete addresses and symptoms rather than hidden.

---

## Features

Current Mega Drive implementation:

- Native Win32 launcher with:
  - automatic detection of `Shinobi III.bin` in the project root
  - ROM browsing (`.bin`, `.md`, `.gen`, `.smd`, `.smc`, `.sfc`, `.swc`,
    `.fig`, `.cue`, `.iso`, plus compressed `.zip`, `.rar` and `.7z`
    archives), including multi-select, with automatic console identification
    on load (SNES internal header, Mega Drive `SEGA` signature, then
    extension) - SNES ROMs show their header but keep Recompile/Start
    disabled until the SNES pipeline exists (see
    [SNES documentation](docs/SNES.md))
  - compressed ROM archives: `.zip`/`.rar` (Windows `tar.exe`) and `.7z`
    (`7zr.exe` fetched by `compile.bat`) are extracted into the
    content-keyed `build/archive_cache/` directory; every supported ROM image
    found inside an archive is added to the conversion queue (a multi-ROM
    archive queues all of its entries), while non-ROM files such as
    `readme.txt` are skipped
  - multi-ROM conversion queue: Browse accepts several ROMs or archives at
    once (Ctrl+click); they queue with per-item status, **Recompile ROM**
    converts them sequentially, each converted ROM leaves the queue
    automatically and is packaged as its own `<ROM>.exe` in `Release/`
    (failures stay listed for retry/removal), and selecting a queued
    ROM loads its info so Start Game launches that build
  - validation, size, checksum, SHA-256, reset entry display
  - staged recompilation progress and a live log viewer
  - automatic generation of a self-contained `Release/` folder after recompilation
    (`<ROM>.exe` with the ROM embedded, `settings.ini`, native cache and runtime DLLs)
  - persistent settings (resolution, window mode, VSync, integer scaling,
    anti-aliasing, master/music/effects volume, FPS counter, six-button
    controller, debug logging); the game window cannot be resized below 960x540
  - in-game Extras panel (F2, Back+Start, Share+Options, L3+R3 or the window menu) with all launcher
    settings plus a Controls page for remapping keyboard, Xbox and PlayStation
    bindings in-game, applied live and saved to `Release\settings.ini`
  - automatic input recording (`Release\input_movie.bin`) and a hang watchdog in
    `Release\game.log`, so a misbehaving session can be replayed headlessly
  - cache clearing
  - launcher and game icons (`resources/icons`, regenerated by `tools/make_icons.py`)
- Static recursive-descent analysis of 68000 code from the reset and exception vectors
- 68000 → IR → optimized IR → x86-64 machine code pipeline
- On-demand JIT for blocks discovered at runtime (computed jumps, jump tables)
- Persistent cache keyed by ROM SHA-256, validated with CRC-32 and structural checks
- Reference IR interpreter used for differential testing and diagnostics
- Mega Drive bus, VDP, DMA, controllers, interrupts, Z80 and audio model
- Direct3D 11 renderer with nearest-neighbour scaling and optional FXAA
- WASAPI shared-mode audio output
- Keyboard, XInput and PlayStation controller input (DualShock 4 / DualSense
  via Raw Input, plus generic/parallel PlayStation-style HID pads via a
  DirectInput fallback mapped into the same PlayStation binding column)
- Headless developer tool (`retrotool`) and automated tests (`retrotests`)

---

## Requirements

- Windows 10 or Windows 11 (x64)
- Visual Studio 2022 or 2026 with the **Desktop development with C++** workload
- CMake 3.25 or newer
- A legally obtained ROM for the platform in use — today, a Sega Mega Drive ROM (Shinobi III recommended)

No third-party libraries are required for the Classic build. `compile.bat`
automatically fetches the optional NVIDIA DLSS SDK v310.9.16 (headers,
`nvsdk_ngx_s.lib`, `nvngx_dlss.dll`) into gitignored `third_party/dlss/` when
missing; an offline build still compiles without DLSS. It also fetches the
standalone public-domain `7zr.exe` console extractor into gitignored
`third_party/7zip/` for `.7z` ROM archives; `.zip` and `.rar` extraction uses
Windows' bundled `tar.exe` (Windows 10 1803+). The DXR/Enhanced shaders
are compiled with the Windows SDK `dxc.exe`. The launcher otherwise links only
against Windows system libraries (D3D11, D3D12, DXGI, D3DCompiler, WASAPI,
XInput, common controls).

---

## Build

From the project root:

```bat
compile.bat
```

The script locates Visual Studio through `vswhere`, downloads any missing
NVIDIA DLSS SDK files into `third_party/dlss/`, configures CMake, builds
Release (including `rtxprobe.exe`), and runs the tests. Other modes:

```bat
compile.bat rebuild    :: delete build/ and rebuild
compile.bat notest     :: build without running tests
```

Manual build:

```bat
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Outputs:

- `build/Release/retrolauncher.exe` - launcher and game host
- `build/Release/retrogame.exe` - standalone Mega Drive game host used in the generated `Release/` folder
- `build/Release/retrotool.exe` - Mega Drive analysis / diagnostics
- `build/Release/retrotests.exe` - Mega Drive automated tests
- `build/Release/snesretrotool.exe` - SNES container/CPU/frame diagnostics
- `build/Release/snestests.exe` - SNES automated tests
- `build/Release/snesgame.exe` - standalone SNES game host used in the generated `ReleaseSNES/` folder
- `build/Release/psxprobe.exe` - headless PlayStation disc/BIOS/audio diagnostic probe
- `build/Release/psxtests.exe` - PlayStation core automated tests
- `build/Release/psxgame.exe` - standalone PlayStation game host used in the generated `ReleasePSX/` folder

There are exactly two icons, in `resources/icons`: `launcher.ico` (the
launcher window/Explorer icon) and `game.ico` (a generic retro gamepad used
for every game window and for the standalone Mega Drive, SNES and PlayStation
game executables; there is no per-game artwork). Run `python tools/make_icons.py`
to regenerate them.

---

## Running

1. Place `Shinobi III.bin` in the project root (recommended), or use **Browse**.
2. Click **Recompile ROM**. The launcher validates the ROM, analyses code,
   generates native blocks, validates them and writes the cache.
3. When the status shows **Release build ready**, click **Start Game**.
4. Press `Esc` or close the game window to return to the launcher (closing
   exits immediately without a confirmation prompt).

Recompilation creates the playable folder:

```text
Release/
  Shinobi III.exe        standalone game host with the ROM embedded
  settings.ini           graphics/audio settings (game options only)
  cache/<sha256>.mdc     native code cache
  saves/<game>.srm       native cartridge save (SRAM/FRAM/EEPROM)
  saves/<game>_slotN.state  save-state slots (N = 1..8)
  d3dcompiler_47.dll     copied from Windows when available
  README.txt
```

Double-click **`Release\Shinobi III.exe`** to play directly, without opening the
launcher. The executable embeds the user's ROM after the PE image, so it runs
with or without the original ROM file and does not need any metadata file.
Reopening the launcher also enables **Start Game** immediately; a new
recompilation is only needed when the user wants to rebuild or the ROM changes.
`Release\settings.ini` is created on the first conversion and then preserved on
later recompiles, so in-game changes are not overwritten. It can be edited from
the in-game **Extras** panel. The launcher remembers the last ROM separately in
`last_rom.txt` (gitignored); `settings.ini` contains only game options.

Press **F2** (or **Back+Start** / **L3+R3** on an Xbox controller,
**Share+Options** / **L3+R3** on a PlayStation controller, or the window system
menu's **Extras...** item) while playing to open the in-game settings panel.
It contains all launcher options. **Tab**/**Shift+Tab** move between controls; **F2** applies,
saves and closes; **Cancel** discards. Emulation pauses while the panel is open.
The game's title menu itself is 68000 ROM code; Extras is a host panel, so the
ROM is never patched. The standalone SNES host (`snesgame`) has the same F2 /
Back+Start / Share+Options / L3+R3 Extras panel and saves its own `settings.ini`;
SNES controller bindings (`snesKey*`, `snesPad*`) are remapped from the
launcher's Settings > Controls tab when a SNES ROM is loaded and from the
in-game F2 Extras Controls page, and stay separate from the Mega Drive
bindings. The in-game Controls page follows the loaded game platform (Mega
Drive actions for Mega Drive games, SNES actions for SNES games) while always
listing keyboard, Xbox and PlayStation remapping; the Mega Drive six-button
switch is not shown for SNES games. SNES gamepad defaults follow the physical
controller positions: B (bottom: jump) = Cross/Xbox A, A (right: dash/spin) =
Circle/Xbox B, Y (left: run/shoot) = Square/Xbox X, X (top) = Triangle/Xbox Y.
Older `settings.ini` files containing the previous label-based defaults
(SNES A=Cross, B=Circle, X=Square, Y=Triangle) are migrated automatically at
load; customized bindings are left untouched. Generic DirectInput pads keep
the standard Square/Cross/Circle/Triangle order; with the physical-position
SNES defaults this puts SNES B/A on physical bottom/right (Mega Man X jump B /
dash A, MK2 low punch B / low kick A) without a device-specific quirk.

Inside the **F2 Extras** dialog, a controller can navigate without the keyboard:
the D-pad or left stick moves focus between tabs and items, A/Cross or Circle
activates or cycles the focused control, Y/Triangle or Square cycles
backward/decrements, LB/RB or L1/R1 switch between Video & Audio and Controls,
Start/Options applies and closes, and Back/Share (or Xbox B) cancels. Keyboard
navigation (Tab/arrows, F2 apply and Esc cancel) remains unchanged.

The launcher itself remains in `build\Release`. D3D11, D3D12, DXGI, WASAPI and
XInput are Windows system components, the MSVC runtime is linked statically,
and `d3dcompiler_47.dll` / `nvngx_dlss.dll` (when fetched by `compile.bat`) are
copied next to the executables, so no Visual C++ redistributable is required.

> The generated executable contains copyrighted ROM data supplied by the user.
> Do not redistribute it. The `Release/` folder is gitignored, and the ROM is
> never committed or added to source control.

The explicit command-line form of the host is still available:

```bat
build\Release\retrolauncher.exe --play "Shinobi III.bin"
```

Cache locations: `cache/<sha256>.mdc` for conversion and
`Release/cache/<sha256>.mdc` for the playable folder.

### Game controls

| Mega Drive | Keyboard | Xbox controller | PlayStation controller (DS4/DS5 or generic PS-style) |
|---|---|---|---|
| D-pad | Arrow keys | D-pad or left stick | D-pad or left stick |
| A | Z | A | Cross (✕) |
| B | X | B | Circle (○) |
| C | C | X | Square (□) |
| X / Y / Z (6-button) | — | — | Triangle (△) / L1 / R1 |
| Mode (6-button) | — | — | L2 / R2 (digital click) |
| Start | Enter | Start / Back | Options / Share (Create) |
| Quit | Esc (confirmation) | — | — |
| Window mode cycle | F11 | — | — |
| Screenshot (BMP) | F12 | — | — |
| Reset machine | F5 | — | — |
| Save state (current slot) | F8 | — | — |
| Load state (current slot) | F9 | — | — |
| Previous / next save-state slot | F6 / F7 | — | — |
| Extras / in-game settings | F2 | Back + Start or L3 + R3 | Share + Options or L3 + R3 |

PlayStation controllers connect over USB or Bluetooth (Raw Input for
DualShock 4 / DualSense). Generic/parallel PlayStation-style HID pads (for
example PS3-style clones that do not use a Sony DS4/DualSense VID/PID) are
detected through a DirectInput fallback and feed the same PlayStation binding
column, including their POV hat and left stick. Generic pad button order
matches SDL/DirectInput (Square, Cross, Circle, Triangle, ...); with the
physical-position SNES defaults bottom/right produce SNES B/A (Mega Man X jump
B / dash A, MK2 low punch B / low kick A) without a device-specific swap. Real
DualShock/DualSense mapping stays unchanged. The
PS button and touchpad click are not mapped by default; right-stick input is ignored.

Two players are supported. Every device has independent bindings for
Player 1 and Player 2 in the launcher's **Settings > Controls** tab
(see the **PLAYER 1** and **PLAYER 2** sections): the keyboard defaults
above are Player 1's, while Player 2 uses WASD for the D-pad, F/G/H
for A/B/C and Space for Start, so both players can share one keyboard.
Gamepads are assigned by connection order — the first connected Xbox
or PlayStation pad drives Player 1 and the second drives Player 2
(when capturing a Player 2 pad binding, press the button on the second
pad). The in-game Extras chords (Back+Start / Share+Options or L3+R3 on any
controller) work from either player's pad, and keyboard F2 always remains active.

All bindings are remappable in the launcher's **Settings > Controls** tab
(click a binding and press a key/button; Esc cancels, Backspace/Delete
unbinds a keyboard key) and persist in `settings.ini` (Player 1 keys are
the original `key*`/`padXbox*`/`padSony*` names; Player 2 uses the
`p2` prefix). The launcher's
Settings view is a tab inside the launcher window (Video/Audio/Controls,
with per-setting descriptions); the separate in-game Extras dialog
(F2) also has Video & Audio and Controls pages, with in-game Keyboard, Xbox
and PlayStation remapping for the loaded platform's action labels.

Screenshots are written to `screenshots/`. The SNES host uses the same save
layout and hotkeys (`saves/<game>.srm`, `saves/<game>_slot1..8.state`, F8/F9
save/load, F6/F7 slot, F5 reset); soft resets preserve cartridge SRAM. Mega Drive cartridge saves are
written automatically to `saves/<game>.srm` next to the game executable (and
reloaded on the next launch; a legacy `<game>.srm` beside the executable is
still read when the new location is absent). This path covers battery-backed
SRAM, Sonic 3's FRAM (mapped as non-volatile byte-addressable RAM through the
same header `RA` block) and the serial EEPROM protocol. Save states use eight
slots in `saves/<game>_slot1.state` … `_slot8.state`; the current slot is shown
in the title bar and the state includes CPU, RAM, SRAM, VDP, Z80, YM2612, PSG
and timing state.

The standalone PlayStation host (`psxgame`) keeps PS1 memory cards 1 and 2
next to the game executable as raw 128 KiB images named `memory_card_1.mcd`
and `memory_card_2.mcd` (not inside `saves/`), so moving the executable or its
folder keeps the cards with the game. Blank preformatted cards are created on
first launch, existing images are loaded on startup, and guest writes are
saved atomically. PS1 save states use `saves/<game>_slot1.state` ...
`_slot8.state` next to the executable with the same F8/F9 save/load and
F6/F7 slot hotkeys and include the PS1
CPU/GTE, RAM, scratchpad, GPU VRAM, MDEC, SPU, CD-ROM drive, DMA, timers,
interrupts, joypad and both memory cards, validated against the disc SHA-256.
Memory cards and save states remain experimental/unsupported like the rest of
the PSX core.

---

## Architecture at a glance

Current (Mega Drive) pipeline — the reference implementation future platforms
are expected to follow:

```
ROM (read-only)
  │
  ├─ RomHeader / validation ──► launcher ROM information
  │
  ├─ m68k::analyzeRom ──► code map, basic blocks, coverage report
  │
  ├─ ir::buildBlock ──► ir::optimize ──► x64::generate ──► executable memory
  │                                                        (Jit + cache)
  │
  └─ Machine (60 Hz)
        ├─ 68000 state ◄── recompiled x86-64 blocks / IR interpreter
        ├─ Bus ──► RAM / ROM / IO / Z80 RAM / YM2612 / PSG / VDP
        ├─ VDP ──► per-scanline framebuffer (320×224 ARGB)
        ├─ Z80 ──► sound driver
        └─ AudioMixer ──► WASAPI ──► speakers
                       └─ D3D11 renderer ──► window
```

See `docs/ARCHITECTURE.md` for the detailed design.

---

## Project layout

```
CMakeLists.txt             Build configuration
compile.bat                One-step Windows build
src/
  common/                  Platform-neutral helpers: types, logging, paths, SHA-256,
                           CRC-32, AudioMixer ring, Sony HID parser, controller bindings,
                           ROM console identification
  megadrive/               Mega Drive core (first, only implemented platform)
    rom.*, embedded_rom.*, game_release.*, game_id.*
    recompiler/m68k/       68000 decoder, disassembler, analysis, CPU state
    recompiler/ir/         IR, builder, interpreter, optimizer
    recompiler/x64/        x86-64 emitter and backend
    recompiler/            JIT, cache, recompilation workflow
    hardware/memory/       Mega Drive bus
    hardware/vdp/          Mega Drive VDP and rendering
    hardware/dma/          DMA component boundary
    hardware/controllers/  Mega Drive controller protocol
    hardware/audio/        YM2612, PSG
    hardware/z80/          Z80 core (Mega Drive sound subsystem)
    runtime/               Machine loop, framebuffer, input
  snes/                    SNES core (separate `snescore` library, experimental)
    rom.*, cache.*         ROM container, .snc cache keying
    game_id.*              separate SNES game identity (never Mega Drive GameId)
    input.h, settings.h    SNES controller actions/bindings and host settings
    embedded_rom.*         SNESROM1 trailer
    release.*              ReleaseSNES packaging
    bus.*, ppu.*, apu.*, machine.*   SNES hardware baseline
    apu/spc700.*, apu/dsp.*          SPC700 CPU and S-DSP audio core
    cpu/                   65C816 decoder, disassembler, state, analysis, interpreter
    recompiler/            SNES IR, native x64 JIT, .snc cache, conversion workflow
  snesgame/                Standalone SNES game host (embedded ROM + .snc)
  renderer/                Direct3D 11, WASAPI, input device
  launcher/                Win32 launcher and game host
  game/                    Standalone game executable entry point
tools/                     retrotool (Mega Drive diagnostics), snesretrotool (SNES),
                           analysis scripts
tests/                     Automated tests (retrotests, snestests)
docs/                      Technical documentation
```

Each platform core lives under `src/core/<platform>/`; `src/common/` holds only
platform-neutral code, so Mega Drive and SNES never share platform files. The
Mega Drive is the only platform validated end to end; the SNES directory holds
an experimental end-to-end pipeline (container, 65C816 + JIT, experimental
PPU/APU/machine with HDMA window lines, `snesgame` host) that the launcher can
convert to `ReleaseSNES/<ROM>.exe` (`docs/SNES_ARCHITECTURE.md`).

---

## Testing

```bat
build\Release\retrotests.exe
```

The suite covers the current Mega Drive pipeline (future platforms must bring
equivalent decoder, interpreter and JIT-versus-interpreter differential tests
of their own before any support is claimed):

- ROM validation and the actual Shinobi III header (when the ROM is present)
- 68000 decoding, control flow, MOVEM and indexed addressing
- IR construction, optimization and flag suppression
- IR interpreter arithmetic, flags, branches, DBcc, bit operations, MOVEM
  (including post-increment with the stack pointer inside the mask)
- JIT vs. IR-interpreter differential execution
- x86-64 emitter byte encodings
- VDP VRAM/CRAM access, status bits, plane rendering, sprite layout,
  shadow/highlight operators, palette-3 colours without S/H, VSRAM and DMA
- Z80 arithmetic, flags, LDIR, CALL/RET
- Persistent cache round-trip and corruption rejection

Developer diagnostics:

```bat
build\Release\retrotool.exe analyze
build\Release\retrotool.exe disasm "Shinobi III.bin" 320 40
build\Release\retrotool.exe steps "Shinobi III.bin" 5000
build\Release\retrotool.exe diff "Shinobi III.bin" 200000
build\Release\retrotool.exe diffboot "Shinobi III.bin" 700
build\Release\retrotool.exe boot "Shinobi III.bin" 600 screenshot.ppm
build\Release\retrotool.exe dumpmem "Shinobi III.bin" 6000 build\mem
```

Set `MD_MOVIE=Release\input_movie.bin` to replay a recorded session, and see
`docs/TESTING.md` for the PC/block/exception traces used to hunt guest derails.

---

## Documentation

Project-wide documents describe Retro Recomp as a whole; platform documents
describe one platform each (the Mega Drive implementation that exists today,
and the SNES core that is under development). A future platform gets its own
hardware/CPU/compatibility documents rather than inheriting the Mega Drive
ones.

- [Architecture](docs/ARCHITECTURE.md)
- [Recompiler pipeline](docs/RECOMPILER.md)
- [68000 core - Mega Drive guest CPU](docs/M68K.md)
- [Z80 core - Mega Drive sound subsystem](docs/Z80.md)
- [Mega Drive hardware](docs/MEGA_DRIVE_HARDWARE.md)
- [VDP - Mega Drive](docs/VDP.md)
- [Audio - Mega Drive (YM2612/PSG)](docs/AUDIO.md)
- [SNES platform - Super Nintendo (experimental)](docs/SNES.md)
- [SNES F-Zero validation notes](docs/SNES_F_ZERO.md)
- [SNES Donkey Kong Country validation notes](docs/SNES_DKC1_NOTES.md)
- [SNES Donkey Kong Country 2 validation notes](docs/SNES_DKC2_NOTES.md)
- [SNES Street Fighter II: The World Warrior validation notes](docs/SNES_SF2WW_NOTES.md)
- [SNES Street Fighter II Turbo validation notes](docs/SNES_SF2T_NOTES.md)
- [SNES Street Fighter II - The New validation notes](docs/SNES_SSF2NEW_NOTES.md)
- [SNES Street Fighter II - Fight Again validation notes](docs/SNES_SF2FA_NOTES.md)
- [SNES Street Fighter Alpha 2 validation notes](docs/SNES_SFA2_NOTES.md)
- [SNES Street Fighter black-bar/presentation notes](docs/SNES_SF_BARS_NOTES.md)
- [SNES core architecture - Super Nintendo (experimental)](docs/SNES_ARCHITECTURE.md)
- [SNES CPU - 65C816 + JIT](docs/SNES_CPU.md)
- [SNES PPU (baseline)](docs/SNES_PPU.md)
- [SNES APU - SPC700/S-DSP (experimental working audio)](docs/SNES_AUDIO.md)
- [Native code generation - Windows x86-64 backend](docs/NATIVE_CODE_GENERATION.md)
- [Performance - Mega Drive measurements](docs/PERFORMANCE.md)
- [Testing](docs/TESTING.md)
- [Compatibility report - Mega Drive evidence](docs/COMPATIBILITY.md)
- [Build guide](docs/BUILD.md)
- [Roadmap - including the multi-platform expansion](docs/ROADMAP.md)
