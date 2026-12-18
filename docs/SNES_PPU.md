# SNES PPU (baseline implemented, accuracy planned)

**Status: experimental baseline.** `src/snes/ppu.*` implements the register
file, memories and a scanline software renderer sufficient to boot Super Mario
World to its title screen. HDMA, windows, colour math, mosaic and modes 2-6
are not implemented and the output is approximate; the platform is not
validated (`docs/SNES.md`, `docs/SNES_GAMES.md`).

## Implemented

- **Registers `$2100-$213F`**: INIDISP, OBSEL, OAMADDL/H/DATA, BGMODE, MOSAIC
  (stored), BGnSC, BG12NBA/BG34NBA, scroll registers (write-twice latches,
  shared `Prev1/Prev2` like hardware), VMAIN, VMADDL/H, VMDATAL/H, M7SEL,
  M7A-D/X/Y (write-twice), CGADD/CGDATA, window registers (stored), TM/TS/TMW/
  TSW, CGWSEL/CGADSUB/COLDATA/SETINI (stored), MPYL/M/H, SLHV, OAMDATA read,
  VMDATA read, CGDATA read, H/V counters, STAT77 (version 1), STAT78 (NTSC,
  version 2).
- **VRAM 64 KiB**: word-addressed `$2116/$2117`, VMAIN increment timing
  (bit 7 high/low), increment steps 1/32/128 (bits 1-0) and 8/9/10-bit address
  rotation remapping (bits 3-2) per the Fullsnes register documentation.
- **CGRAM** 256 x 15-bit BGR with write-twice latch and auto-increment;
  **OAM** 544 bytes (128 sprites x 4 bytes + 32-byte high table) with the
  word-addressed write-twice behaviour of `$2104` and immediate high-table
  writes.
- **Rendering** (`SnesPpu::render`, 256x224):
  - Backdrop from CGRAM[0] and INIDISP brightness scaling.
  - Backgrounds: Mode 0 (2bpp x4), Mode 1 (BG1/BG2 4bpp, BG3 2bpp), Mode 3
    (BG1 8bpp, BG2 4bpp), Mode 7 (8bpp affine transform with M7 matrix/scroll/
    centre and flip bits). Tilemaps: 32x32/64x32/32x64/64x64 four-screen layout
    with tile flips, palettes and priority bit; 4bpp/2bpp/8bpp planar tile
    decode; character base in 4K-word steps, tilemap base in 1K-word steps.
  - Sprites: OAM decode (X 9-bit, Y+1, 9-bit tile number, palette, priority,
    H/V flip, small/large sizes from OBSEL), 4bpp tile decode, 32-sprite line
    cap, priority ordering approximated for Mode 1.
  - Force blank (`$2100` bit 7) and brightness 0 produce a black frame.

## Not implemented yet (planned)

- **HDMA** (`$420C` is stored only): per-scanline register writes used for
  palette gradients and raster effects are missing, so screens relying on it
  show flat colours.
- **Colour math** (CGWSEL/CGADSUB/COLDATA are stored only): add/subtract/
  half maths and fixed-colour gradients.
- **Windows** (W12SEL/W34SEL/WOBJSEL/WH0-3/WBGLOG/WOBJLOG/TMW/TSW stored only).
- **Mosaic** (stored only), pseudo-hires/interlace, modes 2/4/5/6, EXTBG,
  Mode 7 exact fixed-point clipping formula and `M7SEL` outside behavior.
- Sprite tile arrangement for sizes larger than 16x16 and OBSEL name-select
  gap; sprite overflow/time-over status flags; sprite priority rotation.
- Exact VRAM read prefetch semantics (`$2139/$213A` dummy read), open-bus
  behaviour of unreadable registers, HV-count IRQ (`$4207-$4211` stored only).
- Timing: rendering happens once per frame with the end-of-frame register
  state rather than line-by-line with mid-frame writes.

## Evidence today

Super Mario World reaches its title screen through the native JIT
(`snesretrotool frames ... 360 --shot build\smw.ppm`); the JIT/interpreter
300-frame differential is pixel-identical. Visual structure matches the
layout of a Snes9x title-screen capture (frame, logo area, menu), but colours
and detail differ because HDMA/colour math are not modelled. A pixel-level
Snes9x comparison is pending.
