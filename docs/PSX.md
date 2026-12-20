# PlayStation (PSX) core — experimental, unsupported

This document describes the **experimental** PlayStation 1 platform core in
Retro Recomp. It is a separate `psxcore` library under `src/core/psx/` with its
own disc container, `PSXCD100` embedded-release trailer, `.psxc` persistent
cache, host (`psxgame`) and release folder (`ReleasePSX/`). It does **not**
share Mega Drive or SNES ROM/cache/state formats or claim any compatibility
level beyond the evidence listed below.

> Status: **experimental / planned / unsupported**. No PS1 title has completed
> the compatibility-evidence standard in `AGENTS.md` §8. The core boots the
> Crash Bandicoot (USA, SCUS-94900) image through a real PS1 BIOS, loads the
> boot executable from ISO9660/CD, renders the intro logo sequence and produces
> non-zero baseline SPU audio, but it has not yet been validated through
> interactive gameplay and several hardware blocks remain incomplete. The
> platform is not described as supported.

## Implemented in the experimental baseline

- **Disc identification and container** (`src/core/psx/disc.*`,
  `src/common/platform_id.*`): content probe for ISO9660 primary volume
  descriptors declaring `PLAYSTATION` at raw MODE2/2352 (+24), ISO9660/2048 and
  raw MODE1/2352 (+16) positions, plus `PS-X EXE` headers and CUE sheets with a
  CD data track. PSX detection runs **before** the `.bin` extension fallback so
  a PlayStation `.bin` is never routed to the Mega Drive pipeline. The container
  parses the PVD, root directory, `SYSTEM.CNF`, boot executable LBA/size and
  PS-X EXE header (entry PC, GP, load address, text size, stack), and computes a
  streaming SHA-256 of the disc image.
- **CPU and GTE** (`src/core/psx/cpu/`): MIPS R3000A interpreter with delay
  slots, load delays, COP0 exceptions/interrupts, GTE register/command subset
  and branch delay-slot/EPC handling.
- **Native x64 JIT and cache** (`src/core/psx/recompiler/`): baseline native
  x64 blocks with Windows x64 ABI, executable instruction budget, PC/branch
  sequencing and helper calls for per-instruction MIPS semantics (same baseline
  model as the SNES 65C816 JIT). Blocks revalidate source words so
  self-modifying RAM code is recompiled; cache files (`psx_cache/*.psxc`) carry
  magic, cache version, CPU-state-layout hash, host-backend hash, disc size,
  disc SHA-256, entry CRC-32 and trailing `RET` validation.
- **Hardware model** (`src/core/psx/hardware/`): 2 MiB RAM, 1 KiB scratchpad,
  512 KiB BIOS at `$1FC00000`, expansion memory, DMA channels (GPU linked list,
  CD-ROM, SPU, OTC, MDEC stub), three timers, interrupt controller, digital
  joypad, GPU command parser and software triangle/rectangle rasterizer into
  VRAM (BGR555), CD-ROM drive with ISO sectors/DMA reads, and an experimental
  SPU baseline (24 ADPCM voices, key-on/off, simple ADSR, volumes, 44.1 kHz
  stereo mixing into the shared `AudioMixer`).
- **Host integration**: `psxgame` reads the embedded `PSXCD100` disc, discovers
  a user-supplied 512 KiB BIOS (`biosPath` in `settings.ini`, `PSX_BIOS`,
  `bios/SCPH1001.BIN`/`scph7502.bin` next to the executable/project root),
  loads/saves the `.psxc` cache, runs `--headless N` smoke mode, presents
  through `GameRenderer` (Classic/Enhanced/RTX/DLSS profiles; flat 2D
  `SceneMetadata`), outputs through WASAPI, and opens the F2 Extras dialog with
  Video/Audio and PlayStation Controls pages.
- **Launcher**: identifies PS1 content, displays disc info, validates discs on
  Recompile, initializes `psx_cache/`, packages `ReleasePSX/<disc stem>.exe`
  with the embedded `PSXCD100` trailer and cache, and starts `psxgame.exe`.
- **Controller bindings**: separate `psxKey*`/`psxPad*` keys and 16 PlayStation
  actions (D-Pad, Triangle/Circle/Cross/Square, L1/L2/R1/R2, L3/R3, Start,
  Select) with keyboard, Xbox (including virtual LT/RT trigger bits) and
  PlayStation controller bindings, editable from launcher Settings and the
  in-game Extras dialog. Only Player 1 is wired into the current joypad model.

## BIOS requirement

The PS1 BIOS is copyrighted and is **not** included in Retro Recomp. Users must
supply a legal 512 KiB image (for example `SCPH1001.BIN`). The host looks for it
in this order:

1. `biosPath` from `settings.ini` (absolute, or relative to the game executable),
2. the `PSX_BIOS` environment variable,
3. `bios/` next to the executable, its parent, the project root, or the
   current directory (`SCPH1001.BIN`, `scph1001.bin`, `SCPH7502.BIN`,
   `scph7502.bin`, `SCPH5501.BIN`, `OPENBIOS.BIN`).

The BIOS file is never copied into a release build or committed. The provided
ePSXe installation (`C:\Games\Emuladores\PSX`) was used only as an external
local validation dependency; no ePSXe path is hard-coded in the core or host.
At least one public OpenBIOS image was tried during development but did not
reach the game screen with the current baseline; real BIOS boot is the
validated path.

## Evidence collected so far

Commands used locally (BIOS path supplied by the user; ROM images are not
committed):

```bat
build\Release\psxprobe.exe <SCPH1001.BIN> "roms\Crash Bandicoot.bin" 600 out.bmp
build\Release\psxprobe.exe <SCPH1001.BIN> "roms\Crash Bandicoot.bin" 2400 out.bmp
build\Release\psxtests.exe
```

- Crash Bandicoot raw image: 632,083,536 bytes, MODE2/2352, PVD system id
  `PLAYSTATION`, volume `SCUS-94900`, `SYSTEM.CNF` boot
  `cdrom:\SCUS_949.00;1`, executable entry `$8003E018` at `$80010000`.
- `psxprobe` with `SCPH1001.BIN` boots the BIOS and reaches the Sony /
  PlayStation logo sequence with 0 JIT compile failures. The BIOS logo runs in
  640x480 interlaced video; fixing `get_resolution` to report the 480-line
  vertical mode (instead of cropping it to 240) shows the complete Sony
  Computer Entertainment logo centered on both axes as expected. Latest
  600-frame headless probe: ~5.9 s, `res=640x240` for the PS-logo phase,
  `audio frames=441000`, `rms=2673.22`, `peak=20948`.
- `psxgame` Classic window smoke test: opens and runs a full intro sequence
  at ~59.8-60.6 FPS (`320x240 -> 1280x720 Classic`), with full 240-line
  output (no vertical crop) via the dynamic D3D11 source texture.
- `psxtests`: 10 tests covering synthetic ISO9660 disc parsing, JIT vs
  interpreter differential execution, self-modifying RAM recompilation, cache
  round-trip, SPU key-on/silence, `PSXCD100` trailer round-trip, settings/bios
  binding round-trip, `ReleasePSX` packaging, and cache key versioning.
- `ReleasePSX` smoke test: a packaged `Crash Bandicoot.exe` with the
  `PSXCD100` trailer and a local `bios/SCPH1001.BIN` ran
  `--headless 600` with exit 0, `nonblack=153360`, `jit_failures=0`,
  `audio_frames=441000`, `size=640x240`.
- Platform identification tests verify raw MODE2/2352 `.bin` and ISO2048 `.bin`
  images are identified as PlayStation before Mega Drive `.bin` fallback, and
  `.cue` sheets with CD data tracks are identified as PlayStation.

### Not yet validated

- No PS1 title has reached controllable gameplay/first stage under our core.
- ePSXe 2.0.5 was installed locally for side-by-side validation, but an
  automated headless ePSXe capture was not completed in this pass; the checked
  frames above were compared against the adapted reference core, not against
  ePSXe frames.
- No retail-BIOS matrix, no PAL/region testing, no multi-disc/anti-piracy
  behaviour, no memory-card saves, no CD-DA/XA audio.

## Known limitations (honest status)

- **CPU/JIT**: baseline helper-backed native blocks; CPU timing is approximate
  (300-cycle system quantum, CPU budget 150 instruction slots per quantum at
  two cycles/instruction; not cycle-accurate: no cache isolation/bus timing or
  MIPS pipeline stalls). GTE `DPCS` green-channel and `MVMVA` matrix-selection
  bugs were fixed (title-screen lighting now matches Crash's expected orange
  colors), but GTE commands `OP`, `INTPL`, `CDP` and `DCPL` are still
  placeholders and full GTE accuracy is not verified against hardware.
- **GPU**: software polygons/triangles/rectangles, VMEM transfers and baseline
  ABE semi-transparency blending (all four PSX blend modes) plus texture
  wrapping; line commands, dithering, 24-bit display, mask-bit/exact
  rasterization rules and VRAM-to-CPU readback timing are incomplete. The
  `SceneMetadata` exported to Enhanced/RTX/DLSS is a flat 2D layer per pixel,
  not reconstructed depth/object metadata. Both Classic and D3D12 paths
  receive an active 320x224 stage (PS1 240/480-line output has its overscan
  cropped: 8 rows top/bottom at 240 lines, 16 top/bottom + every second row at
  480 lines) so games fill the window without black overscan borders.
- **CD-ROM**: single data track; CUE audio tracks and CD-DA/XA-ADPCM are not
  modelled. Sector timing/commands cover the BIOS boot and intro read path.
- **SPU**: experimental baseline voices only; no reverb, noise, pitch
  modulation, sweep, CD-XA streaming, SPU IRQ timing or accurate ADSR rates.
  Main/voice volume controls exist; High Quality Audio and Bass Boost are
  accepted host options but the experimental SPU path does not implement their
  DSP shaping yet.
- **Peripherals**: no memory cards, no multitap, no analog/DualShock modes, no
  Player 2 input in the machine path.
- **MDEC/other**: MDEC FMV decoding and expansion-port devices are stubs.
- **No HLE BIOS**: a user-supplied 512 KiB BIOS is mandatory.

## Attribution

Several hardware/CPU reference modules were adapted from the MIT-licensed
`VelocityRa/pctation` PlayStation emulator (Copyright (c) 2019 Nick Renieris).
The MIT notice is preserved in `src/core/psx/THIRD_PARTY_NOTICES.md`. The JIT,
cache, disc/ISO9660 container, embedded trailer, release packaging, settings,
input, audio host integration, tests and documentation were added in this
repository for Retro Recomp.
