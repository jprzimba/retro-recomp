# Sega Master System (SMS) - experimental, unsupported

This document describes the **experimental** Sega Master System core in Retro
Recomp. It is a separate `smscore` library under `src/core/mastersystem/` with
its own ROM container, Z80 CPU frontend, Mode 4 VDP, SN76489 PSG, memory
mapper and machine. It does **not** share Mega Drive, SNES or PlayStation
formats and makes no compatibility claim beyond the evidence below.

> Status: **experimental / planned / unsupported**. No Master System title has
> completed the compatibility-evidence standard in `AGENTS.md` §8. Sonic the
> Hedgehog (SMS) boots through the cartridge entry point, reaches its title
> screen and plays Green Hill Zone with graphics, HUD, sprites and PSG audio.
> The launcher identifies `.sms` images and starts the standalone `smsgame`
> host directly; there is still no native SMS JIT/recompiler and no save
> states, so the platform is not described as supported.

## Implemented in the experimental baseline

- **ROM container** (`rom.*`): raw `.sms` images, optional 512-byte copier
  header stripping, `TMR SEGA` footer parsing at `$7FF0`/`$3FF0`/`$1FF0` or the
  end of the image (product code, region, size code), SHA-256 identity and
  Sega-header checksum validation used to distinguish the Sega mapper from the
  Codemasters mapper.
- **Z80 main CPU** (`cpu/z80.*`): the platform's own Z80 frontend (separate
  from the Mega Drive sound Z80) with the full documented instruction set,
  CB/ED/DD/FD prefixes, block memory and block I/O instructions, IM 0/1/2
  interrupt entry and NMI. Validated against Frank Cringle's `zexdoc`
  instruction exerciser: all 67 groups match the real-hardware CRCs
  (`z80exer` development tool, CP/M BDOS harness).
- **Bus and mapper** (`hardware/bus.*`): 64 KiB Z80 space, Sega 16 KiB bank
  mapper at `$FFFC-$FFFF` (including the fixed 1 KiB interrupt-vector area,
  bank-shift bits and 32 KiB cartridge RAM at `$8000-$BFFF` when enabled),
  Codemasters mapper baseline, 8 KiB work RAM mirrored at `$C000-$FFFF`,
  partial I/O decoding (ports mirror by `A7-A6`/`A5-A0`), PSG at `$40-$7F`,
  VDP at `$80-$BF`, joypads at `$DC`/`$DD` (and `$3F`) and the VDP V counter at
  `$7E` (the value Sonic's boot stub waits on).
- **VDP** (`hardware/vdp.*`): Mode 4 baseline with 16 KiB VRAM, 32-byte CRAM,
  the eleven control registers, VRAM/CRAM data and control ports with the
  buffered read path, frame (VBlank) and line interrupts sharing status bit 6
  as on hardware, sprite overflow/collision latches, NTSC 262 / PAL 313-line
  timing, documented V-counter ranges, 192/224/240-line modes, SMS1
  pattern-index mask model (registers 3/4 mask bitplanes 0-1/2-3), name-table
  address masking, background scrolling with the fixed status column options,
  sprites (8x8/8x16, zoom, 8-per-line limit, Y=208 terminator, early clock,
  priority, palette) and per-scanline rendering so HBlank raster effects work.
- **PSG** (`sound/psg.*`): SN76489 with three square channels and noise at the
  3,579,545 Hz Master System clock, 10-bit tone counters (period 0 wraps to
  1024 like hardware), 4-bit logarithmic attenuation and 44.1 kHz stereo output
  into the shared `AudioMixer`.
- **Machine** (`machine.*`): reset (PC 0, SP DFF0h, IM 1), line-stepped Z80
  execution (228 cycles per NTSC line), VDP interrupt line refresh, PSG sample
  accumulation and RGBA8888 frame output.
- **Hosts/tooling**: `smsgame` standalone host (`src/smsgame/main.cpp`:
  window, shared `GameRenderer` Classic/Enhanced/RTX/DLSS presentation,
  WASAPI PSG audio, keyboard/Xbox/PlayStation bindings for both players, F2
  Extras with a Master System Controls page, F11 window mode, F5 reset,
  Pause mapped to the Z80 NMI), `smsprobe` headless runner (ROM info,
  VDP/CRAM/SAT diagnostics, audio RMS, BMP frame dump), `z80exer` CP/M
  exerciser harness and `smstests` unit/regression suite.
- **Launcher**: identifies `.sms` images by `TMR SEGA` footer or extension
  (including `.sms` files extracted from `.zip`/`.rar`/`.7z` archives),
  displays the SMS ROM info, never hands them to the Mega Drive recompiler,
  and packages `ReleaseSMS/<ROM stem>.exe` (the `smsgame` host plus the ROM in
  an `SMSROM01` trailer) from the Recompile button. Start Game launches that
  packaged executable.

## Evidence collected so far

- `Sonic the Hedgehog.sms` (256 KiB, `TMR SEGA` footer, region Export, Sega
  mapper) runs to the Sonic title screen and into Green Hill Zone with the
  HUD, rings, flowers and active PSG audio. The title artwork matches a Kega
  Fusion 3.64 capture of the same ROM.
- `zexdoc`: all instruction groups pass (ADC/SBC HL, DAA/CPL/SCF/CCF, 8-bit
  INC/DEC, block I/O, all LD/ALU/rotate/bit groups).
- `smstests`: ROM container, Z80 flags/block I/O, VDP ports/interrupts/
  V-counter/pattern-mask/name-table mirroring/sprite priority, mapper banks,
  cartridge RAM, joypad ports, PSG port decoding and a Sonic boot smoke test.

## Known limitations (honest status)

- **No native SMS JIT/recompiler or `.smsc` cache yet**: the core runs the Z80
  reference interpreter only. The recompilation pipeline described in
  `AGENTS.md` §5 (decoder -> IR -> reference interpreter -> native backend ->
  persistent cache) is planned; the platform stays unsupported until it
  exists.
- **No SMS save states or battery-backed cartridge saves persisted by the
  host yet** (the bus exposes cartridge RAM; file persistence is planned).
  `ReleaseSMS/` contains the self-contained game executable and settings but
  no native code cache (the core is interpreter-only).
- **VDP**: only Mode 4; TMS9918 legacy modes 0-3 (SG-1000 software), mosaic,
  exact mid-frame VRAM write timing, sprite zoom SMS1 quirks and the H
  counter are approximate or missing. Sprites are rendered per line without
  the hardware's exact pipeline.
- **Peripherals**: two digital pads only; no lightgun, multitap, FM sound
  unit, 3D glasses or analog controllers.
- **Audio**: SN76489 baseline only (no YM2413 FM unit).

## Attribution

The Z80 frontend is the project's own interpreter code, adapted from the
Mega Drive sound Z80 into the platform-specific `src/core/mastersystem/cpu/`
directory with its own bus interface. The `zexdoc` exerciser is Frank D.
Cringle's GPL test program and is not distributed with this repository; the
`z80exer` harness loads a user-supplied `.com` image.
