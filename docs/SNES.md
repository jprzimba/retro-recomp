# Super Nintendo (SNES) platform

**Status: experimental / in development — not validated.** The SNES core is
implemented and the launcher can convert a SNES ROM into a self-contained
`ReleaseSNES/<ROM>.exe` (embedded `SNESROM1` ROM, persistent `.snc` native
cache, native 65C816 JIT). Super Mario World converts and boots to its title
screen in the standalone host, but the platform is not "supported" yet: the
SPC700/S-DSP audio baseline is functional (music/SFX and all host audio
options work, but accuracy/echo/interpolation are not yet Snes9x-validated),
the PPU model is an experimental baseline (windows, colour math and per-line
HDMA WH0-WH3 window updates are implemented; general HDMA destinations, modes
2-6 and mosaic are missing), and there is no formal gameplay/control evidence. See `docs/SNES_GAMES.md`.

This document describes the SNES core only. The Mega Drive platform has its
own documents (`docs/MEGA_DRIVE_HARDWARE.md`, `docs/M68K.md`, `docs/VDP.md`,
`docs/Z80.md`, `docs/AUDIO.md`, `docs/COMPATIBILITY.md`, `GAMES.md`); they are
never re-scoped to SNES.

## ROM format and validation

- Supported images: raw `.sfc` dumps and `.smc`/`.swc` copier dumps. A 512-byte
  copier header is detected by `size % 1024 == 512` and stripped before
  hashing and header parsing; the original file on disk is never modified.
- The internal header lives at `$007FC0` (LoROM) or `$00FFC0` (HiROM).
  ExLoROM/ExHiROM (header past the 4 MiB window) are recognised by the
  container but not yet supported and are reported as planned.
- Header fields parsed by `RetroRecomp::snes::SnesRom` (`src/snes/rom.h`):
  title, map mode, cartridge type, ROM/SRAM size codes, region, developer,
  version, checksum/complement pair, native and emulation reset vectors.
- Checksum rule: 16-bit byte sum over the image as if it were the declared
  power-of-two size; the four checksum/complement bytes add `0x1FE`; the pair
  must XOR to `$FFFF`; a mismatch with the computed sum is a warning, not a
  rejection.
- Validation: image >= 32 KiB, LoROM/HiROM map mode, even in-range emulation
  reset vector. Super Mario World: 512-byte SMC header stripped to 512 KiB
  LoROM, title `SUPER MARIOWORLD`, USA, 2 KiB SRAM, checksum `A0DA`
  matching, emulation reset `$8000`.

## Diagnostics tool (`snesretrotool`)

`snesretrotool` (target `snesretrotool`) is the SNES platform's headless
diagnostic; it never reuses the Mega Drive `retrotool` commands or `MD_*`
variables.

```bat
build\Release\snesretrotool.exe info    "roms\Super Mario World (U) [!].smc"
build\Release\snesretrotool.exe validate "roms\Super Mario World (U) [!].smc"
build\Release\snesretrotool.exe analyze "roms\Super Mario World (U) [!].smc"
build\Release\snesretrotool.exe disasm  "roms\Super Mario World (U) [!].smc" 00:8000 40
build\Release\snesretrotool.exe frames  "roms\Super Mario World (U) [!].smc" 300 --shot build\smw.ppm
build\Release\snesretrotool.exe run     "roms\Super Mario World (U) [!].smc" 2000
```

- `info` / `validate`: container report and VALID/INVALID verdict.
- `analyze`: recursive-descent static analysis from reset/exception vectors
  with M/X width tracking (instructions, block entries, code bytes, indirect
  sites, issues, coverage). Super Mario World: 1369 instructions, 172 block
  entries, 1 indirect site (`$00:86F7`), 0 issues (COMPLETE).
- `disasm`: disassembles from `[bank:pc]` (default reset vector), tracking
  `REP`/`SEP` widths.
- `frames`: runs the full SNES machine (`SnesMachine`) for N frames with the
  JIT (default) or the reference interpreter (`--interp`), prints CPU/APU/PPU/
  JIT/framebuffer diagnostics and optionally writes a PPM screenshot and PPU
  dumps.
- `run`: runs the reference 65C816 interpreter for a bounded instruction count
  with a placeholder MMIO region (useful for CPU diagnostics).

## CPU, PPU, APU and machine (implemented baseline)

- `src/snes/cpu/` — full 256-opcode 65C816 decoder, disassembler, state,
  recursive-descent static analysis and reference interpreter
  (`docs/SNES_CPU.md`).
- `src/snes/recompiler/` — SNES IR (`ir.*`), baseline native x64 JIT (`jit.*`:
  native blocks with native PC/branch code, helper calls for instruction
  semantics, relocatable via `SnesCpuState::execHelper`, width variants) and
  the conversion workflow (`recompiler.*`: analysis → compile → persistent
  `.snc` cache). `snes_cache/<snes-cpu65c816-v1-x64-v2-sha256>.snc`.
- `src/snes/bus.*` — LoROM/HiROM ROM map with mirroring, 128 KiB WRAM and
  cartridge SRAM; hardware registers routed through `SnesIo`.
- `src/snes/ppu.*` — 64 KiB VRAM, CGRAM (256 colours), OAM (544 bytes),
  register file, DMA-writable ports and a scanline software renderer for modes
  0, 1, 3, 7, 4bpp sprites, 16x16 BG tiles, layer windows, colour math and
  HDMA updates of the window positions (`docs/SNES_PPU.md`). General HDMA
  destinations, mosaic, modes 2/4/5/6 and exact mid-frame raster timing are
  not implemented yet; PPU output is still described as experimental.
- `src/snes/apu.*`, `src/snes/apu/spc700.*`, `src/snes/apu/dsp.*` - the
  SPC700 CPU executes uploaded sound drivers from 64 KiB ARAM with hardware
  timers, the 4-byte mailbox and the IPL boot/upload protocol (ready
  `$AA/$BB`, `$CC` blocks, byte echo, entry point and re-entry at `$FFC0`). The
  8-voice S-DSP decodes BRR samples with pitch/PMON, ADSR/GAIN, noise and
  echo/FIR, producing stereo 32 kHz audio resampled to 44.1 kHz and pushed to
  the shared `AudioMixer`/WASAPI output. Experimental accuracy notes are in
  `docs/SNES_AUDIO.md`.
- `src/snes/machine.*` — owns the CPU, JIT, bus, PPU and APU; runs one NTSC
  frame at a time (visible period, VBlank + NMI), renders the visible frame
  before VBlank/NMI so the completed frame state is shown, simulates HDMA
  window-register transfers (`$2126-$2129`) per scanline, handles CPU hardware
  registers (`$4200-$421F`: NMI enable, multiply/divide, VBlank/NMI flags,
  HVBJOY, auto-joypad), 8 DMA channels (`$420B`, modes 0-7, source step
  fixed/inc/dec), WRAM ports and the serial joypad.

## Launcher and game executable (`snesgame`)

`retrolauncher` accepts SNES images (`.smc/.sfc/.swc/.fig`, combined or
per-console filters in the Browse dialog), identifies the console on load
(`src/common/platform_id.*`: SNES internal-header probe first, then the
`SEGA` signature, then extension) and displays the SNES container header.

- **Recompile ROM** for a SNES image runs the SNES pipeline on a worker
  thread: validates the ROM, analyzes it, precompiles 342 blocks for the
  Super Mario World dump (native/emulation 8-bit entry variants; the persistent
  cache is loaded when valid so reconversion reports cache hits), writes the
  `.snc` cache under `snes_cache/`, then packages
  `ReleaseSNES/<ROM>.exe` by appending the raw ROM image as a `SNESROM1`
  trailer to `snesgame.exe` and copying the cache to
  `ReleaseSNES/snes_cache/`. A README is written and an initial
  `settings.ini` is created if missing; no metadata file is needed.
- **Start Game** launches `ReleaseSNES/<ROM>.exe` and persists the launcher's
  current presentation options and SNES controller bindings into
  `ReleaseSNES/settings.ini` before launching. `snesgame.exe`
  (`src/snesgame/main.cpp`, icon id 2 from `resources/snesgame.rc`) reads its
  embedded SNES ROM, logs the separate SNES game identity
  (`snes/game_id.*`: raw SHA-256 -> `SnesGameId::SuperMarioWorld` for Super
  Mario World, never sharing Mega Drive `GameId`/`megadrive/game_id`), loads
  the matching `.snc` cache, runs the machine at 59.92 Hz (frame pacing
  `1/59.92 s`; the earlier `262*341/21477272` expression was 4x too fast),
  hoists PPU sprite decode once per frame so gameplay frame time stays below
  the 16.69 ms budget, centres its initial
  window on the monitor work area and presents the 256x224 framebuffer through
  D3D11. It reads `settings.ini` next to the executable:
  - `windowWidth` / `windowHeight`, `windowMode` (Window/Borderless/
    Fullscreen), `vsync`, `integerScale`, `wideScreen`, `fillWindow`,
    `antiAliasing`, `showFps`;
  - **SNES controls remapping**: `snesKey<Action>`,
    `snesPadXbox<Action>`, `snesPadSony<Action>` (and `snesP2*` for Player 2)
    with SNES actions D-Pad, A/B/X/Y, L/R, Start, Select (`snes/input.h`,
    `snes/settings.h`). The launcher's Settings > Controls tab switches to
    these SNES labels/bindings when a SNES ROM is loaded, supports keyboard,
    Xbox and PlayStation capture and Reset to Default, and keeps them separate
    from the Mega Drive `key*`/`p2*` keys. `snesgame` polls both players
    through `renderer/input_device.cpp` (keyboard, XInput, Sony Raw Input for
  DualShock 4/DualSense, and a DirectInput fallback for generic/parallel
  PlayStation-style HID pads mapped into the same abstract button bits) and
    passes both auto-joypad masks to `SnesMachine::runFrame`;
  - **F2 Extras panel**: F2, Xbox Back+Start / L3+R3, PlayStation Share+Options /
    L3+R3 or the
    window system menu's **Extras...** entry opens the modal settings dialog
    (`launcher/settings_dialog.cpp` over shared `PresentationSettings`),
    pauses emulation, applies presentation options live (resolution, window
    mode, VSync, integer scale, wide screen, fill window, anti-aliasing, Show
    FPS, debug logging) and saves the full SNES `settings.ini` including the
    SNES bindings. Its Controls page is platform-aware
    (`common/controller_bindings.h`): SNES games show the SNES action set
    (D-Pad, A/B/X/Y/L/R, Start, Select) with Keyboard, Xbox and PlayStation
    columns and no Mega Drive six-button switch, and each binding can be
    clicked and reassigned in-game (Esc cancels, Backspace/Delete clears a
    keyboard binding) for Player 1 or Player 2. The dialog itself is navigable
    with a controller: D-pad/left stick moves focus spatially, A/Cross/Circle
    activates or cycles controls, shoulders switch pages, Start/Options applies
    and Back/Share cancels. F11 cycles
    Window/Borderless/Fullscreen. All shared audio options work: Enable audio,
    master/music/effects volumes, High quality audio (cubic resampler) and Bass
    boost (+12 dB low shelf), applied live and saved to `settings.ini`;
  - handles `WM_SIZE` (`D3D11Renderer::resize`), minimum window size
    960x540, borderless/fullscreen styles, stages the 256x224 image centred in
    the renderer's 320x224 texture with matching side borders so integer
    scaling, wide screen and fill-window modes frame correctly, and updates
    the title bar with FPS/frame count when Show FPS is enabled. Runtime-
    discovered blocks (including bank 1 and WRAM code) are saved back into the
    `.snc` cache on close;
  - Esc closes the window.
- The launcher logs `[ROM] Console identified: Super Nintendo (SNES)`, the
  SNES game id, the SNES release path and the queue result; SNES ROMs are no
  longer parked or rejected.

## Embedded ROM and cache identity (kept separate from Mega Drive)

| | Mega Drive | SNES |
|---|---|---|
| Trailer magic | `MDROM1` (8 bytes) | `SNESROM1` (8 bytes) |
| Reader/writer | `megadrive/embedded_rom.*` | `snes/embedded_rom.*` |
| Release folder | `Release/` | `ReleaseSNES/` |
| Release README / packaging | `megadrive/game_release.*` | `snes/release.*` |
| Native cache extension | `.mdc` | `.snc` |
| Cache directory | `cache/` | `snes_cache/` |
| Cache key | ROM SHA-256 | `snes-<guestStateLayout>-<hostBackend>-v<version>-<sha256>` (`snes/cache.h`) |

A Mega Drive release reports "no embedded ROM" when read with the SNES reader
and vice versa (tests in both directions).

## Reference emulator

Comparisons use **Snes9x** at `C:\Games\Emuladores\snes9x` (the Mega Drive
pipeline uses Kega Fusion 3.64). Super Mario World title-screen captures were
compared pixel-for-pixel during development: the stable title frame is
identical to Snes9x 1.63 (57,344/57,344 pixels) and an intro iris-opening frame
matches 99.85% of pixels, with the remaining 88 edge pixels attributable to
mid-frame CPU/HDMA write timing rather than window logic (`docs/SNES_PPU.md`).
The PPU still lacks general HDMA destinations, modes 2-6 and mosaic, and
gameplay/control comparisons remain pending.

## Game list

`docs/SNES_GAMES.md` lists every SNES dump known to the project with its
validation status. Super Mario World converts, boots to its title screen with
the native JIT, reaches the overworld map and enters Yoshi's Island 1 with its
large Bullet Bill sprite rendered from the correct OBJ pattern table, and
matches the reference interpreter pixel-for-pixel over 400 frames, plays
active stereo music/SFX through the SPC700/S-DSP baseline, but it stays
**Planned** until audio accuracy, PPU accuracy, controls and Snes9x evidence
are complete.

## Remaining work

1. SPC700/S-DSP audio accuracy: Gaussian interpolation, exact DSP pipeline
   timing, echo/FIR and KON quirks, and Snes9x audio waveform comparison
   (`docs/SNES_AUDIO.md`).
2. PPU accuracy: general HDMA destinations, mosaic, modes 2-6, sprite
   limits/status flags and exact mid-frame raster timing; extend Snes9x
   comparisons beyond the title screen (`docs/SNES_PPU.md`).
3. JIT optimization: inline hot operations natively (the baseline backend
   currently calls semantic helpers per instruction from native blocks).
4. Controls/input validation and SRAM persistence (`ReleaseSNES` `.srm`).
5. SNES compatibility evidence in `docs/SNES_GAMES.md` (headless frames,
   control diffs, audio probes, JIT/interpreter checks, Snes9x captures) before
   any SNES game or the platform is described as supported.
