# SNES PPU (experimental baseline, accuracy in progress)

**Status: experimental baseline.** `src/snes/ppu.*` implements the register
file, memories and a scanline-oriented software renderer sufficient to boot and
render the Super Mario World title screen. Windows, colour math and per-line
HDMA window updates (`WH0-WH3`) are implemented; general HDMA destinations,
mosaic, modes 2/4/5/6 and exact mid-frame raster timing are still planned, so
the platform is not validated (`docs/SNES.md`, `docs/SNES_GAMES.md`).

## Implemented

- **Registers `$2100-$213F`**: INIDISP, OBSEL, OAMADDL/H/DATA, BGMODE, MOSAIC
  (stored), BGnSC, BG12NBA/BG34NBA, scroll registers (write-twice latches,
  shared `Prev1/Prev2` like hardware), VMAIN, VMADDL/H, VMDATAL/H, M7SEL,
  M7A-D/X/Y (write-twice), CGADD/CGDATA, window registers, TM/TS/TMW/TSW,
  CGWSEL/CGADSUB/COLDATA/SETINI, MPYL/M/H, SLHV, OAMDATA read, VMDATA read,
  CGDATA read, H/V counters, STAT77 (version 1), STAT78 (NTSC, version 2).
- **VRAM 64 KiB**: word-addressed `$2116/$2117`, VMAIN increment timing
  (bit 7 high/low), increment steps 1/32/128 (bits 1-0) and 8/9/10-bit address
  rotation remapping (bits 3-2) per the Fullsnes register documentation.
- **CGRAM** 256 x 15-bit BGR with write-twice latch and auto-increment; 5-bit
  to 8-bit colour expansion replicates the top bits like Snes9x; **OAM** 544
  bytes (128 sprites x 4 bytes + 32-byte high table) with the word-addressed
  write-twice behaviour of `$2104` and immediate high-table writes.
- **Rendering** (`SnesPpu::render`, 256x224):
  - **Visible scanlines**: SNES scanline 0 is hidden; output rows 0..223 map
    to PPU V-counter lines 1..224 (vertical sampling uses `y + 1`).
  - Backdrop from CGRAM[0] and INIDISP brightness scaling.
  - Backgrounds: Mode 0 (2bpp x4), Mode 1 (BG1/BG2 4bpp, BG3 2bpp), Mode 3
    (BG1 8bpp, BG2 4bpp), Mode 7 (8bpp affine transform with M7 matrix/scroll/
    centre and flip bits). Tilemaps: 32x32/64x32/32x64/64x64 four-screen layout
    with tile flips, palettes and priority bit; 4bpp/2bpp/8bpp planar tile
    decode (2bpp interleaved plane pairs, 8bpp four plane pairs, 64 bytes per
    tile); character base in 4K-word steps, tilemap base in 1K-word steps;
    16x16 background tiles via BGMODE bits 4-7.
  - Mode 1 layer priority order including `BGMODE` bit 3 (BG3 high priority).
  - Sprites: OAM decode once per frame (hoisted out of the pixel loop, with a
    per-scanline active list), X 9-bit, Y+1, 9-bit tile number, palette,
    priority, H/V flip, small/large sizes from OBSEL, 4bpp tile decode, 16x32
    OBJ subtile grid addressing (no carry across the two 16-tile halves).
    Tile index 0x100-0x1FF selects the second OBJ pattern table: the 0x100 bit
    contributes `0x100 * 32 = 0x2000` bytes through the tile index and OBSEL
    bits 4-3 add the configured 8 KiB gap on top of that. 32-sprite line cap,
    priority ordering approximated for Mode 1.
  - **Windows**: W12SEL/W34SEL/WOBJSEL per-layer 2-bit fields (bit 1 enable,
    bit 0 inverted/outside), WH0-WH3 inclusive horizontal boundaries (empty
    when left > right), WBGLOG/WOBJLOG OR/AND/XOR/XNOR combination when both
    windows are enabled, TMW/TSW gating; window masking is applied to BG1-4
    and OBJ on both main and subscreen. `SnesMachine::runHdmaWindows()` parses
    direct/indirect HDMA tables and supplies per-scanline WH0-WH3 window
    values to the renderer for `$2126-$2129` destinations.
  - **Colour math**: CGWSEL math window/always/never gating, CGADSUB
    add/subtract and half math per layer/backdrop, subscreen evaluation or
    COLDATA fixed colour, main-screen clip-to-black conditions. OBJ palettes
    0-3 ignore CGADSUB bit 4 and always show raw main-screen colours; only
    OBJ palettes 4-7 receive colour math.
  - Force blank (`$2100` bit 7) and brightness 0 produce a black frame.
  - **Frame timing**: `SnesMachine::runFrame` executes the visible CPU slice
    and renders before VBlank/NMI, so the framebuffer reflects the completed
    HDMA table/frame state rather than a partial next-frame update (Super
    Mario World updates its window table during the frame; rendering at an
    arbitrary end-of-frame cycle cut produced torn window edges).

## Not implemented yet (planned)

- **General HDMA** (`$420C` only simulates window-register destinations
  `$2126-$2129` per scanline): HDMA writes to palettes, colour math, scroll,
  mode-7 matrix and other PPU registers are not applied.
- **Mid-frame raster timing**: rendering happens once per visible frame with
  the completed register/HDMA-window state, not dot/scanline-accurately with
  mid-frame CPU writes (the last ~0.15% of one captured intro-iris frame
  differs from Snes9x because its CPU/HDMA write frontier crossed the raster
  during that frame).
- **Mosaic** (stored only), pseudo-hires/interlace, modes 2/4/5/6, EXTBG,
  Mode 7 exact fixed-point clipping formula and `M7SEL` outside behavior.
- Sprite overflow/time-over status flags; sprite priority rotation; exact
  OAM/VRAM read prefetch semantics and open-bus behaviour; HV-count IRQ
  (`$4207-$4211` stored only).

## Evidence today

- `tests/test_snes_ppu.cpp` (4 tests): colour-math window gating, W12SEL/TMW
  layer window masking, hidden scanline-0 sampling, OBJ tile high-bit second
  pattern table addressing and OBJ palette 0-3 colour-math bypass.
- Super Mario World reaches its title screen through the native JIT and the
  reference JIT/interpreter differential is pixel-identical over 400 frames
  (framebuffer, WRAM and APU upload bytes).
- Against Snes9x 1.63 (256x224 screenshots captured during development):
  - Stable title screen is **pixel-identical** to the Snes9x capture at the
    same animation frame (57,344/57,344 pixels, mean absolute difference 0.0;
    originally captured at our frame 380 before the SPC700 boot upload shifted
    the title animation frame index).
  - Intro iris-opening frame matches 99.85% of pixels
    (57,256/57,344); the remaining 88 px are 4-pixel edge strips on rows
    101-113 where Snes9x's raster crossed the in-progress window-table update
    before the final radius was written (mid-frame CPU/HDMA timing, not window
    logic).
- Super Mario World overworld map and Yoshi's Island 1 are reached headlessly
  with an input script (`snesretrotool frames --input`); Mario map sprites
  (OBJ palette 0-3) render with raw palette colours after the OBJ colour-math
  fix, and Yoshi's Island 1's large Bullet Bill object renders with the
  correct OBJ second-pattern-table tiles after the tile-high-bit fix. Hoisting
  OAM decode out of the pixel loop brought headless 400-frame title runs to
  ~0.7 s (~420 fps). Formal control, gameplay and broader Snes9x comparison
  evidence remains pending.
- Still approximate/unvalidated overall: general HDMA, modes 2/4/5/6, mosaic,
  audio and gameplay/control evidence remain pending (`docs/SNES_GAMES.md`).
