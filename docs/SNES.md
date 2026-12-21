# Super Nintendo (SNES) platform

**Status: experimental / in development - not validated.** The SNES core is
implemented and the launcher can convert a SNES ROM into a self-contained
`ReleaseSNES/<ROM>.exe` (embedded `SNESROM1` ROM, persistent `.snc` native
cache, native 65C816 JIT). Twenty-eight SNES titles (36 validated ROM variants,
including eight additional Super Street Fighter II - The New Challengers dumps)
are listed with experimental evidence in `docs/SNES.md`: Super Mario
World, Contra III, Super
Castlevania IV, Chrono Trigger, Super Metroid, Mega Man X, Mortal Kombat,
Mortal Kombat II, Mortal Kombat 3, Ultimate Mortal Kombat 3, F-Zero,
Donkey Kong Country, Donkey Kong Country 2, Donkey Kong Country 3, Mega Man X2,
Mega Man X3, Street Fighter II: The World Warrior, Street Fighter II Turbo:
Hyper Fighting, Street Fighter II - The New, Street Fighter II - Fight Again,
Street Fighter Alpha 2, Super Mario All-Stars, Super Mario World 2:
Yoshi's Island, Super Mario Kart, Star Fox, Star Fox 2 (Beta), Super Mario
World Hell Edition and Super Mario World Winter (Donkey Kong Country 3 and
Mega Man X2/X3 were compiled and validated separately by the maintainer; Mega
Man X2/X3 use the experimental Capcom Cx4 coprocessor, Street Fighter Alpha 2
uses the experimental S-DD1 coprocessor, Yoshi's Island uses the experimental
Super FX/GSU-2 coprocessor baseline, Super Mario Kart uses the experimental
DSP-1 baseline, Star Fox/Star Fox 2 run on the experimental Super FX/GSU
baseline, and the Super Mario World hacks reuse the SMW pipeline; the
maintainer personally validated all dumps currently in `roms/`). The
Yoshi's Island baseline boots through the title, file menu, intro pages and
input to controllable Level 1-1, with the title logo/island and menus matching
Snes9x 1.63 within RGB565 rounding and residual cloud/particle animation phase
differences (`docs/SNES_YOSHIS_ISLAND_NOTES.md`). Super Mario Kart's DSP-1
baseline boots through the Nintendo logo, title, 1P/2P menu, GP/Time Trial
menus, character select and 50cc class into the Mushroom Cup race with active
audio (`docs/SNES_MARIO_KART_NOTES.md`). The
current validation batch (Mega Man X, Mortal Kombat 1/2/3, Ultimate MK3,
F-Zero, Donkey Kong Country, Donkey Kong Country 2 and the five Street Fighter
titles plus Super Mario World regression) converted headlessly and reached first stages/fights
with active SPC700/S-DSP audio, 0 JIT failures and Snes9x 1.63 headless
comparisons, but the platform is not "supported" yet: audio now uses
full-scale BRR samples and hardware Gaussian interpolation (headless whole-run
RMS within ~1-2% of Snes9x 1.63 on the current batch; resampler/pipeline
timing and waveform-level accuracy remain open), the PPU is an experimental baseline (windows, colour math including the
CGWSEL.1 half transparent-subscreen rule, per-line general HDMA plus
frame-start snapshot and CPU register-write replay, visible-frame PPU memory
capture before the final HBlank, per-line COLDATA, H/V timer
IRQ, SLHV H/V counter latch, HVBJOY HBlank flag and APU IPL port-write
handshake timing are implemented; modes 2-6 are incomplete,
mosaic and dot-level raster timing are missing, and Super Metroid's gameplay
top-strip defect is unresolved), and no SNES game has completed the formal
compatibility evidence standard.

This document describes the SNES core only. The Mega Drive platform has its
own documents (`docs/MEGA_DRIVE_HARDWARE.md`, `docs/M68K.md`, `docs/VDP.md`,
`docs/Z80.md`, `docs/AUDIO.md`, `docs/COMPATIBILITY.md`); they are
never re-scoped to SNES.

## ROM format and validation

- Supported images: raw `.sfc` dumps and `.smc`/`.swc` copier dumps. A 512-byte
  copier header is detected by `size % 1024 == 512` and stripped before
  hashing and header parsing; the original file on disk is never modified.
- The internal header lives at `$007FC0` (LoROM), `$00FFC0` (HiROM) or
  `$40FFC0` (ExHiROM, map-mode nibble 5, used by Tales of Phantasia and
  Daikaijuu Monogatari 2). ExHiROM images are 4 MiB of fast HiROM followed by
  a 1-2 MiB slow HiROM region; banks `$C0-$FF` and the upper 32 KiB of
  `$80-$BF` map the fast region, banks `$40-$7F` and the upper 32 KiB of
  `$00-$3F` map the slow region mirrored across its actual size, and SRAM
  lives at `$20-$3F`/`$A0-$BF`, `$6000-$7FFF`. ExLoROM is not a real SNES
  layout (the ExHiROM map byte is 5, not 2/3) and is not supported.
- Header fields parsed by `RetroRecomp::snes::SnesRom` (`src/core/snes/rom.h`):
  title, map mode, cartridge type, ROM/SRAM size codes, region, developer,
  version, checksum/complement pair, native and emulation reset vectors.
- Checksum rule: 16-bit byte sum over the image as if it were the declared
  power-of-two size; the four checksum/complement bytes add `0x1FE`; the pair
  must XOR to `$FFFF`; a mismatch with the computed sum is a warning, not a
  rejection. For ExHiROM the declared 8 MiB sum mirrors the slow region
  (5 MiB -> 4 MiB + 4x last 1 MiB; 6 MiB -> 4 MiB + 2x last 2 MiB).
- Validation: image >= 32 KiB, LoROM/HiROM/ExHiROM map mode, in-range emulation reset
  vector (odd vectors are valid 65C816 instruction addresses; Mortal Kombat 3
  and Ultimate Mortal Kombat 3 reset to `$83D7`). A corrupt map-mode byte is accepted when the header's
  checksum/complement pair and computed checksum match the image at that
  header offset; the layout is inferred from the offset and reported as a
  warning. Contra III's 22-character title overwrites `$7FD5` with `S` (`$53`),
  so this real-cartridge header defect must remain valid. Super Mario World:
  512-byte SMC header stripped to 512 KiB LoROM, title `SUPER MARIOWORLD`,
  USA, 2 KiB SRAM, checksum `A0DA` matching, emulation reset `$8000`.
- **ExHiROM evidence:** Tales of Phantasia (Japan) boots through the opening
  credits/scenes to the title menu and New Game name entry under headless Start
  input; both Daikaijuu Monogatari 2 dumps convert and run with 0 JIT failures.
  The APU upload handshake timing and JIT per-instruction cycle accounting are
  covered by `snestests`.
- **Region timing**: header region codes 02h-0Ch and 11h are recognised as
  PAL/SECAM 50 Hz (`SnesRomInfo::pal`). The machine configures PPU STAT78 bit
  4 (PAL frame-rate strap) and uses PAL frame/visible cycle budgets plus a
  50 Hz host pacing interval; NTSC USA/Japan titles keep the NTSC 59.92 Hz
  budget unchanged.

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
snesretrotool.exe convert "roms\Super Mario World (U) [!].smc"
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
  dumps. `--input "frame:duration:padMask,..."` drives controller input and
  `--wav file.wav` captures stereo 44.1 kHz audio.
- `convert`: runs the same SNES pipeline as the launcher (`snesRecompileRom` +
  `writeSnesReleaseBuild`), producing the `.snc` cache and a self-contained
  `ReleaseSNES/<ROM>.exe` with the embedded `SNESROM1` ROM.
- `run`: runs the reference 65C816 interpreter for a bounded instruction count
  with a placeholder MMIO region (useful for CPU diagnostics).

## CPU, PPU, APU and machine (implemented baseline)

- `src/core/snes/cpu/` — full 256-opcode 65C816 decoder, disassembler, state,
  recursive-descent static analysis and reference interpreter
  (`docs/SNES_CPU.md`).
- `src/core/snes/recompiler/` — SNES IR (`ir.*`), baseline native x64 JIT (`jit.*`:
  native blocks with native PC/branch code, helper calls for instruction
  semantics, relocatable via `SnesCpuState::execHelper`, width variants) and
  the conversion workflow (`recompiler.*`: analysis → compile → persistent
  `.snc` cache). `snes_cache/<snes-cpu65c816-v1-x64-v4-sha256>.snc`
  (`kSnesCacheVersion = 4`). Base instruction cycles are charged after each
  helper call so APU/bus accesses observe the instruction's start cycle (same
  convention as the reference interpreter), while taken-branch penalties are
  added inside the helper.
- `src/core/snes/bus.*` - LoROM/HiROM/ExHiROM ROM map with mirroring (ExHiROM
  fast 4 MiB region plus the mirrored 1-2 MiB slow region), 128 KiB WRAM and
  cartridge SRAM; hardware registers routed through `SnesIo`. LoROM cartridges
  with header cartridge type `$F3` route `$6000-$7FFF` in the system banks to
  the Cx4 coprocessor. Super FX cartridges expose the GSU RAM/ROM windows, and
  DSP-1 cartridges type `$03`/`$05` route their HiROM (`$00-$1F`/`$80-$9F`
  `$6000-$7FFF`, `$7000` boundary) or LoROM DSP windows to the DSP-1 layer.
- `src/core/snes/cx4.*` - Capcom Cx4 coprocessor used by Mega Man X2/X3: 8 KiB
  internal RAM, `$7F4F` command dispatch (including the `$0E` test-command
  family), `$7F47` ROM-to-RAM load, 24-bit LoROM pointer resolution, math
  (polar/atan/Pythagorean/trapezoid/multiply/square/sum), wireframe and line
  transforms, sprite OAM conversion, scale/rotate bitplane output and
  disintegrate/wave effects.
- `src/core/snes/gsu.*` - experimental Super FX / GSU-2 coprocessor baseline used
  by Yoshi's Island and Star Fox/Star Fox 2 (LoROM cart types
  `$13/$14/$15/$1A`): `$3000-$32FF`
  register/cache window, 128 KiB shared GSU RAM (`$00:6000-$7FFF`,
  `$70/$71` CPU windows and GSU `$70-$73` banks), ROM bank windows
  (`$40-$5F` and GSU-2 `$C0-$FF`), full instruction/flag/ALT coverage,
  cache/ROM buffer, MULT/UMULT/BCD/plot/RPIX screen modes, STOP IRQ and
  CLSR/CFGR clock costs. `SnesMachine` steps the GSU continuously in CPU
  cycle slices (six master clocks per 65C816 cycle, including WAI) and
  delivers its IRQ through the 65C816 vector
  (`docs/SNES_YOSHIS_ISLAND_NOTES.md`, `docs/SNES.md`).
- `src/core/snes/dsp1.*` - experimental DSP-1 coprocessor command layer used by
  Super Mario Kart (cartridge type `$05`; type `$03` baseline): data/status
  handshake, command/parameter protocol, output draining and repeating
  raster streaming, command set for multiply/inverse/sin-cos/radius/range/
  length/rotate/polar/project/target/attitude matrices/objective & subjective
  transforms/dot products/rotate vector/RAM & size probes, with the DSP-1
  numeric lookup tables in `src/core/snes/dsp1_tables.h`
  (`docs/SNES_MARIO_KART_NOTES.md`). DSP-2/3/4 variants remain planned.
- `src/core/snes/sdd1.*` - S-DD1 coprocessor used by Street Fighter Alpha 2:
  header-pair detection (`$4332`), `$4800-$4807` control/address registers,
  `$43x2-$43x6` DMA shadow registers, MMC bank windows in `$C0-$FF`, mirror
  flags and on-the-fly DMA decompression from ROM to WRAM (SFA2 previously
  hung at `$00:FFAC` on a black screen without it). S-DD1 volatile MMC/mirror
  banks (`$20-$3F`, `$A0-$BF`, `$C0-$FF`) are excluded from the PC-keyed native
  cache and compiled on demand under the live mapping, since SFA2 executes
  code from `$C0` after remapping the MMC registers.
- `src/core/snes/patches.*` - optional exact-hash in-memory game fixes; currently
  the Street Fighter Alpha 2 (USA) **Apply Patches** set: the selective
  fast-upload patch in bank `$C7` (bulk uploader at `$C7:0452` sends three
  bytes per handshake, 17 H/V-blank throttle gates are NOPed, and the SPC700
  byte receiver at `$0EC9` is faster; the other six uploaders and IPL keep the
  stock one-byte protocol) plus the four Sodom name corrections (life bar,
  select, VS and VS results screens, KATANA -> SODOM). The ROM file and `.snc`
  cache are untouched because only volatile S-DD1 bank `$C7` and fixed game
  data tables are rewritten in the runtime copy.
- `src/core/snes/ppu.*` — 64 KiB VRAM, CGRAM (256 colours), OAM (544 bytes),
  register file, DMA-writable ports and a scanline software renderer for modes
  0, 1, 3, 7, 4bpp sprites, 16x16 BG tiles, layer windows, colour math
  (including CGWSEL.1 half transparent-subscreen fixed colour), general
  per-line HDMA register updates with frame-start snapshots, a per-channel HDMA
  state machine (A2A/NTRL preloads, mid-frame enables, repeat/pause/termination,
  direct/indirect cursors and mode-2 double writes), per-scanline CPU
  register-write replay bounded at HBlank start (dot 274), per-scanline
  visible-period OAM/CGRAM memory-port replay (bottom forced-blank OAM/palette
  uploads stay out of earlier rows; active display-band row tracking is exposed
  to the host for cropping letterbox bars), visible-frame PPU memory capture
  before the final HBlank, per-line COLDATA gradients, H/V timer IRQ and
  SLHV/OPVCT H/V counter latch (`docs/SNES_PPU.md`). HDMA setup writes are
  applied relative to the real HDMA start point at H-counter ~1106 (dot ~276)
  of each scanline, so a late `$420C` enable affects the next scanline rather
  than the current one. The PPU also models the
  hardware 10-bit OAM byte address with OAMADDL/H VBlank and force-blank-clear
  reload, the `$2139`/`$213A` VRAM read prefetch register, 8-bit sprite VPos
  wrapping across the top edge, and clamps subtract-half colour-math channels
  at 0 (Donkey Kong Country/Country 2 BG2 map/sprite/colour-math regressions). Mosaic, modes 2/4/5/6 and
  exact dot-level mid-frame raster timing are not implemented yet; PPU output
  is still described as experimental.
- `src/core/snes/apu.*`, `src/core/snes/apu/spc700.*`, `src/core/snes/apu/dsp.*` - the
  SPC700 CPU executes uploaded sound drivers from 64 KiB ARAM with hardware
  timers, the 4-byte mailbox and the IPL boot/upload protocol (ready
  `$AA/$BB`, `$CC` blocks, byte echo, entry point and re-entry at `$FFC0`). The
  8-voice S-DSP decodes BRR samples at full 16-bit DAC scale with Gaussian
  interpolation and 12-sample ring look-ahead, pitch/PMON, ADSR/GAIN, noise and
  echo/FIR, producing stereo 32 kHz audio resampled to 44.1 kHz and pushed to
  the shared `AudioMixer`/WASAPI output. APU output-port writes made while the
  SPC700 instruction has not yet been budgeted by the CPU clock are held until
  the CPU/APU clock reaches the write cycle, preserving the hardware handshake
  ordering used by Tales of Phantasia's three-byte upload loop. Experimental
  accuracy notes are in `docs/SNES_AUDIO.md`.
- `src/core/snes/machine.*` ? owns the CPU, JIT, bus, PPU, GSU and APU; runs one
  video frame at a time (NTSC 59.92 Hz or PAL 50 Hz per header region; visible
  period, VBlank + NMI), captures VRAM/CGRAM/OAM after the last visible row's
  active pixels and renders the visible frame before VBlank/NMI so the
  completed frame state is shown (Midway's final-HBlank next-frame OAM DMA
  stays out of the current frame), steps the experimental GSU in CPU-cycle
  slices while the CPU runs or waits for WAI and delivers its IRQ, replays
  general HDMA register transfers per
  scanline with a hardware-style per-channel state machine (including channels
  enabled mid-visible-frame from preloaded A2A/NTRL), handles CPU hardware
  registers (`$4200-$421F`: NMI enable, multiply/divide, VBlank/NMI flags
  with a short post-flag NMI assertion delay so an in-flight RDNMI poll can
  observe VBlank before an acknowledging handler clears it,
  HVBJOY including VBlank bit7/HBlank bit6, auto-joypad layout verified
  against Snes9x, H/V timer IRQ modes), 8 DMA channels (`$420B`, modes 0-7,
  source/destination step fixed/inc/dec, A1T 16-bit wrapping inside the fixed
  A1B bank, DMA CPU bus-halt cycles at 8 master clocks per byte, and DMAP bit7
  direction B-bus->CPU memory for reverse fills such as Chrono Trigger's
  Dma_ZeroFill from MPYL), WRAM ports and the manual serial controller ports
  `$4016/$4017` (latched shift registers, auto-joypad leaving both shifters at
  bit 16 until a manual high->low strobe, and per-port read indices matching
  Snes9x; this is required by Super Mario All-Stars' game-start controller
  routing). PAL-region cartridges select PAL STAT78 bit4 and a 50 Hz
  frame/visible cycle budget.
- `src/core/snes/recompiler/jit.*` ? compiles basic blocks on demand and validates
  RAM-resident blocks against their current WRAM bytes before reuse, so
  self-modifying trampolines (e.g. Chrono Trigger's NMI jump table) are
  recompiled instead of executing stale native code; RAM blocks are not
  persisted to `.snc`.

## Launcher and game executable (`snesgame`)

`retrolauncher` accepts SNES images (`.smc/.sfc/.swc/.fig`, combined or
per-console filters in the Browse dialog), identifies the console on load
(`src/common/platform_id.*`: SNES internal-header probe first, then the
`SEGA` signature, then extension) and displays the SNES container header.
Compressed ROM archives (`.zip`, `.rar`, `.7z`) are also accepted: the
launcher extracts them into the content-keyed `build/archive_cache/` directory
and queues every supported ROM image inside, so a multi-ROM archive adds all
of its entries to the conversion queue.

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
  the 16.69 ms budget, fits Window mode inside the monitor work area (including
  the caption/borders and preserving aspect ratio, so a 1920x1080 request on a
  1080p monitor still shows a real window) and centres its initial window there
  before presenting the 256x224 framebuffer through D3D11. It reads
  `settings.ini` next to the executable:
  - `windowWidth` / `windowHeight`, `windowMode` (Window/Borderless/
    Fullscreen), `vsync`, `integerScale`, `wideScreen`, `fillWindow`,
    `antiAliasing`, `showFps`;
  - **SNES controls remapping**: `snesKey<Action>`,
    `snesPadXbox<Action>`, `snesPadSony<Action>` (and `snesP2*` for Player 2)
    with SNES actions D-Pad, A/B/X/Y, L/R, Start, Select (`snes/input.h`,
    `snes/settings.h`). Default gamepad masks follow physical SNES positions:
    B (bottom, jump) = PlayStation Cross / Xbox A, A (right, dash/spin) =
    Circle / Xbox B, Y (left, run/shoot, e.g. Super Mario World run and
    Mega Man X X-Buster) = Square / Xbox X, X (top) = Triangle / Xbox Y.
    Existing settings that still contain the old label-based factory masks
    (A=Cross, B=Circle, X=Square, Y=Triangle) are migrated on load while
    customized bindings are preserved. The launcher's Settings > Controls tab
    switches to these SNES labels/bindings when a SNES ROM is loaded,
    supports keyboard, Xbox and PlayStation capture and Reset to Default, and
    keeps them separate from the Mega Drive `key*`/`p2*` keys. `snesgame` polls
    both players
    through `renderer/input_device.cpp` (keyboard, XInput, Sony Raw Input for
    DualShock 4/DualSense, and a DirectInput fallback for generic/parallel
    PlayStation-style HID pads mapped into the same abstract button bits). The
    DirectInput fallback keeps the standard Square/Cross/Circle/Triangle order
    for generic pads, so with the physical-position defaults the bottom/right
    buttons produce SNES B/A (Mega Man X jump B / dash A, Mortal Kombat II low
    punch B / low kick A) without any device-specific swap. It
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
    for the exact Street Fighter Alpha 2 (USA) dump only, a **SNES fixes**
    group box exposes **Apply Patches** (`applySfa2Patches`, default off),
    which reloads/resets the game with the selective in-memory SPC700
    fast-upload patch and the Sodom (KATANA -> SODOM) name corrections enabled;
    the launcher's Audio category shows the same option only for that ROM;
  - handles `WM_SIZE` (`D3D11Renderer::resize`), minimum window size
    960x540, borderless/fullscreen styles, stages the 256x224 image centred in
    the renderer's 320x224 texture with matching side borders so integer
    scaling, wide screen and fill-window modes frame correctly, and updates
    the title bar with FPS/frame count when Show FPS is enabled. Runtime-
    discovered blocks (including bank 1 and WRAM code) are saved back into the
    `.snc` cache on close;
  - `snesgame.exe --headless <frames>` runs the embedded ROM and `.snc` cache
    without opening a window or audio device and logs the resulting
    framebuffer/JIT/audio counters (used to smoke-test packaged release builds
    without touching the desktop);
  - Esc closes the window;
  - **Native cartridge saves and save states**: SRAM declared by the ROM header
    (`sramSize` code) is persisted atomically in
    `ReleaseSNES/saves/<game>.srm` (exact-size validation, periodic autosave
    while dirty, save on reset/exit; a legacy `<game>.srm` beside the executable
    is still read; `snesretrotool frames --sram <file>` does the same for
    diagnostics). Soft resets preserve SRAM. Eight save-state slots live in
    `saves/<game>_slot1..8.state` (F8 save, F9 load, F6/F7 previous/next slot,
    current slot shown in the title bar; F5 remains reset); snapshots include
    the 65C816, WRAM/SRAM, PPU, APU/SPC700/S-DSP, DMA/HDMA/timers, coprocessors
    and timing, keyed to ROM SHA-256 and validated by CRC-32. Super Mario World
    and Donkey Kong Country 3 real-ROM differential tests confirm byte-identical
    continuation after load.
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

Comparisons use **Snes9x 1.63**. Earlier captures used the installed GUI at
`C:\Games\Emuladores\snes9x`; the current validation batch uses the official
Snes9x 1.63 libretro core (`1.63 af870e0`) headlessly through
`build/val_snes/s9x_headless.py` (no window, desktop input or audio device) so
reference frames, WRAM/VRAM and 32,040 Hz WAVs are deterministic. Super Mario
World's stable title frame is pixel-identical to Snes9x 1.63 (57,344/57,344
pixels) and an intro iris-opening frame matches 99.85% (the remaining 88 edge
pixels are mid-frame CPU/HDMA write-timing, `docs/SNES_PPU.md`). Current-batch
comparisons: Mega Man X static boot/spec/title pages match within Snes9x's
RGB565 rounding (frame 2700 pixel-identical after the CGWSEL.1 half fix);
Mortal Kombat's title/menu frames match within RGB565 rounding (0 px >16,
max delta 2) after the per-line COLDATA fix, the MPYL signed-high-byte general
multiply fix (TOURNAMENT/OPTIONS highlight) and VMAIN 9/10-bit rotation masks;
Goro's Acclaim-logo Mode 7 warp/fling frames match Snes9x at aligned animation
states (logo region 0 px >16), and Round 1 now progresses to Round 2 with
sound; Mortal Kombat II story frames 2400 and
3000 match within RGB565 rounding (0 pixels differ by >4), the select-screen
fade's first portrait matches after the full layer-priority fix, tower/Battle
Plan portraits render through per-line HDMA CGRAM snapshots, secret-intro Shao
Kahn's negative-X sprite is visible at the left edge, Kintaro bends/crushes the
Acclaim logo through the mode-2 offset-per-tile path (aligned frames within
RGB565 rounding), and the first fight is reached. F-Zero (E, PAL) boots through
the title/car/league select screens to the first Grand Prix race (Mute City)
with Mode 7 track rendering, controls and active audio; aligned race frames
match Snes9x after fixing DMA A1T/A1B bank wrapping and missing DMA CPU-halt
cycle accounting (`docs/SNES_F_ZERO.md`). Donkey Kong Country 2 (USA) reaches
the first playable Pirate Panic deck scene with controls and active audio;
aligned Snes9x 1.63 frames match outside Diddy's idle-pose box (0 px >4, max
delta 2 outside the box; 519 px >4 confined to that box), OAM equals its WRAM
shadow and the 4,500-frame audio RMS ratio is 1.0007 after fixing
start-of-VBlank/force-blank OAM address reload and 8-bit sprite VPos wrap
(`docs/SNES_DKC2_NOTES.md`). The Street Fighter batch (five dumps) reached the
first fights with controls and active audio: SF2 World Warrior aligned
title/menu/select/VS/ROUND 1 frames match Snes9x 1.63 within RGB565 rounding
(0 px >4, max delta 2; VRAM identical; audio RMS 0.977x) after mid-frame HDMA
enable replay; SF2 Turbo static screens are pixel-identical and its fight
frame matches outside the animated elephant sprites (audio 1.019x); SF2 The New
(Europe, PAL 50 Hz) aligned fight frame 4320 matches Snes9x with 0 px >4 and
identical VRAM (audio 0.992x); SF2 Fight Again's reported in-fight glitch
(BG2 vertical scroll 0 instead of 240 from mid-frame-enabled HDMA) is fixed,
with aligned fight frames 3450/3500/3600 at 0 px >4 and identical VRAM (audio
0.988x); Street Fighter Alpha 2 gained S-DD1, NMI/DMA/raster fixes, matches
Snes9x at title/VS/empty stage 4300 with 0 px >4 and identical VRAM (audio
0.998x), leaving only a one-scanline HDMA window-boundary difference in
character select (`docs/SNES_SF2WW_NOTES.md`, `SNES_SF2FA_NOTES.md`,
`SNES_SF2T_NOTES.md`, `SNES_SSF2NEW_NOTES.md`, `SNES_SFA2_NOTES.md`).
Follow-up validation fixed visible-period OAM/CGRAM writes being sampled once
per frame (bottom forced-blank uploads from the Street Fighter engine appeared
one frame early / caused sprite frame jitter and are now replayed per scanline)
and added active display-band cropping in the shared renderer so Fill Window
stretches the active 192/193-line Street Fighter band without the games'
forced-blank top/bottom bars; unrelated full-height titles keep all 224 rows
(`docs/SNES_SF_BARS_NOTES.md`). The optional **Apply Patches** setting (exact
USA SHA only, default off) applies the selective fast-upload patch to bank
`$C7` (bulk uploader at `$C7:0452` three bytes per handshake, 17 blank gates
retired, faster SPC receiver; the other six uploaders and IPL keep the stock
one-byte protocol), cutting the post-FIGHT SPC700 sample upload from 181 to 49
frames (about 3.0 s to 0.82 s), and restores Sodom's name on the life bar,
character select, VS and VS results screens (KATANA -> SODOM), while keeping
the ROM file, `SNESROM1` trailer and `.snc` cache unchanged; packaged SFA2 with
the option logs `SFA2 patches: applied`, exits 0 at `--headless 3000` with
`nonblack=48640` and `jit_failures=0`, and the exact-hash gate/overlay and patch
spans are covered by a `snestests` regression (`docs/SNES_SFA2_NOTES.md`).
The Super Street Fighter II - The New Challengers variant batch adds eight
working ROMs (Europe `[f1]`, Italian, Spanish v0.95/v1.00, Japan, clean USA,
French and the `(U) [h1]` hack) through their first fights with controls,
Snes9x parity and active audio; the malformed `(E) [b1]` overdump is
documented as invalid and unsupported. The batch also fixed hardware NMI/IRQ
entry cycle accounting (7 cycles in emulation mode, 8 in native mode), which
eliminated an intermittent black bottom letterbox scanline (`y=214`) on those
fight frames (`docs/SNES_SSF2NC_NOTES.md`). Super Mario All-Stars (U) [!]
converted (896 instructions, 164 native blocks), reached World 1-1 in all four
compilation games with working controls, matched Snes9x 1.63 static screens
within RGB565 rounding and produced active audio (RMS ratio 1.0008); its
gameplay input bug was fixed by modelling `$4016/$4017` serial shift indices
after auto-joypad and on manual latch strobes (`docs/SNES_SMAS_NOTES.md`).
Dynamic fight AI/RNG/fade phases, detailed audio waveform/resampler validation,
modes 2-6, mosaic and exact dot-level mid-frame timing remain open
(`docs/SNES.md`).
## Validation evidence

The current SNES validation batch covers thirty-six SNES dumps. Donkey Kong Country 3 and
Mega Man X2/X3 were validated separately by the maintainer on the current
experimental core; Mega Man X2/X3 run on the Capcom Cx4 coprocessor
(cartridge type `$F3` mapped at `$6000-$7FFF`, 8 KiB RAM, math/wireframe/
sprite/OAM/scale-rotate commands and `$7F47` ROM loads), Street Fighter
Alpha 2 uses the S-DD1 coprocessor, and Yoshi's Island uses the experimental
Super FX/GSU-2 baseline (`docs/SNES_YOSHIS_ISLAND_NOTES.md`). The nineteen
titles with in-repo evidence recorded here are:
Super Mario World (title, overworld map and Yoshi's Island 1, pixel-identical
JIT/interpreter over 400 frames; title matches Snes9x 1.63), Contra III
(Stage 1 reachable, title matches Snes9x apart from the selected-row blink),
Super Castlevania IV (Stage 1 reachable, menu pixel-identical to Snes9x),
Chrono Trigger (boots through the intro to the controllable opening bedroom
with movement in all four directions), Super Metroid (PAL boot to controllable
Ceres station), Mega Man X (boot/spec/title pixel-identical within RGB565
rounding, highway intro stage reached with menu controls/movement/jump/shoot),
Mortal Kombat (Round 1 and ROUND 2 reached with controls and draining sound
queue), Mortal Kombat II (story/title and Round 1 fight reached, select fade,
tower palette animation and secret-intro edge sprite fixed, movement control
diff verified), Mortal Kombat 3 and Ultimate Mortal Kombat 3 (both
converted and driven headlessly to first fight). UMK3's
menu icon animation, mode-selector border transition and character-select
large-sprite preview now match Snes9x after the visible-frame PPU memory
capture fix. F-Zero (PAL) reached the first Grand Prix race at Mute City with
Mode 7 rendering, controls, aligned race comparisons and matching audio RMS;
the two DMA defects found and fixed for this title are documented in
`docs/SNES_F_ZERO.md`. Donkey Kong Country reached the Kongo Jungle map and
the first playable Jungle Hijinxs scene with controls and active audio;
aligned title/map/level frames match Snes9x 1.63 with 0 pixels >16 (VRAM
identical at the stable scene, audio RMS 0.999x) after fixing OAM byte-address
VBlank reload, subtract-half colour-math clamping and VRAM read-prefetch
semantics (`docs/SNES_DKC1_NOTES.md`). Donkey Kong Country 2 reached the first
playable Pirate Panic deck scene with aligned Snes9x frames matching outside
Diddy's idle-pose box (OAM equals its WRAM shadow, audio RMS 1.0007x) after the
OAM VBlank/force-blank reload and top-edge sprite-wrap fixes
(`docs/SNES_DKC2_NOTES.md`). The five Street Fighter titles reach their first
fights with controls and active audio; aligned comparisons match Snes9x 1.63 at
0 px >4 / max delta 2 on title, menus, VS, select and fight frames (Fight Again
3450/3500/3600, The New 4320, Turbo static/select, World Warrior 2323-2325,
Alpha 2 title/VS/stage 4300) with VRAM identical at the checked frames, after
per-channel mid-frame HDMA replay, HBlank-bounded CPU PPU write replay,
post-RDNMI NMI ordering and S-DD1 support (`docs/SNES_SF2*_NOTES.md`,
`docs/SNES_SFA2_NOTES.md`). The additional Super Street Fighter II - The New
Challengers variants reach their first fights with controls and audio and
aligned Snes9x 1.63 static/fight parity within RGB565 rounding, after the
hardware interrupt-entry cycle fix that removed the intermittent bottom
letterbox row (`docs/SNES_SSF2NC_NOTES.md`). Super Mario All-Stars reaches
World 1-1 in all four compilation games with live controls and aligned Snes9x
static parity after the `$4016/$4017` serial-shift fix
(`docs/SNES_SMAS_NOTES.md`). Super Mario World 2: Yoshi's Island adds the
experimental Super FX/GSU-2 baseline (`src/core/snes/gsu.*`), boots through title,
file menu and intro pages to controllable Level 1-1, and matches the title
logo/island and menus to Snes9x 1.63 within RGB565 rounding after correcting
GSU SMS PC advancement and late scanline HDMA enable timing
(`docs/SNES_YOSHIS_ISLAND_NOTES.md`). Super Mario Kart adds the experimental
DSP-1 baseline (`src/core/snes/dsp1.*`), reaches the title, menus,
character select, 50cc class and Mushroom Cup race with active audio
(`docs/SNES_MARIO_KART_NOTES.md`); Star Fox and Star Fox 2 (Beta) are
maintainer-validated on the GSU baseline, and the Super Mario World Hell
Edition/Winter hacks are maintainer-validated on the SMW pipeline
(`docs/SNES.md`). SPC700/S-DSP audio is active in these
runs with full-scale BRR/Gaussian DSP and
headless RMS now within ~1-2% of Snes9x 1.63 on the current batch (including
the Mega Man X charged-shot effect), but complete gameplay/control evidence,
exact pipeline/resampler timing and waveform-level audio validation are still
pending, so every title stays **Planned** and no SNES game or the platform is
claimed supported.
## Remaining work

1. SPC700/S-DSP audio accuracy: exact 32-clock DSP pipeline timing, KON/KOFF
   and echo/FIR overflow quirks, host resampler quality, and Snes9x audio
   waveform-level comparison across the wider library (`docs/SNES_AUDIO.md`).
2. PPU accuracy: modes 2-6 completeness, mosaic, sprite limits/status flags
   and dot-level mid-frame raster timing; resolve Super Metroid's gameplay
   top-strip defect and extend Snes9x comparisons beyond static/story/title
   scenes (`docs/SNES_PPU.md`).
3. JIT optimization: inline hot operations natively (the baseline backend
   currently calls semantic helpers per instruction from native blocks).
4. Controls/input validation and broader SRAM edge-case coverage (native
   `.srm` persistence is implemented for header-declared SRAM; non-standard
   mappings may still need per-game handling).
5. SNES compatibility evidence in this document (headless frames,
   control diffs, audio probes, JIT/interpreter checks, Snes9x captures) before
   any SNES game or the platform is described as supported.
