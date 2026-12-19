# SNES PPU (experimental baseline, accuracy in progress)

**Status: experimental baseline.** `src/snes/ppu.*` implements the register
file, memories and a scanline-oriented software renderer sufficient to boot and
render scenes in Super Mario World, Contra III, Super Castlevania IV, Chrono
Trigger, Super Metroid, Mega Man X, Mortal Kombat, Mortal Kombat II, Mortal
Kombat 3 and Ultimate Mortal Kombat 3 (see `docs/SNES_GAMES.md`). Windows,
colour math, per-line general HDMA register updates (direct/indirect tables,
1/2/4-byte units, destinations across the PPU register file), per-scanline CPU
register-write replay, HDMA frame-start snapshots, per-line COLDATA recompute,
CGWSEL submode-half rules, SLHV H/V counter latches and HVBJOY HBlank/VBlank
flags are implemented; modes
2-6 are incomplete, mosaic, HDMA to storage ports and exact dot-level mid-frame
timing are still planned, and Super Metroid's gameplay top-strip rendering
defect remains unresolved, so the platform is not validated (`docs/SNES.md`,
`docs/SNES_GAMES.md`).

## Implemented

- **Registers `$2100-$213F`**: INIDISP, OBSEL, OAMADDL/H/DATA, BGMODE, MOSAIC
  (stored), BGnSC, BG12NBA/BG34NBA, scroll registers (write-twice latches,
  shared `Prev1/Prev2` like hardware), VMAIN, VMADDL/H, VMDATAL/H, M7SEL,
  M7A-D/X/Y (write-twice), CGADD/CGDATA, window registers, TM/TS/TMW/TSW,
  CGWSEL/CGADSUB/COLDATA/SETINI, MPYL/M/H, SLHV, OAMDATA read, VMDATA read,
  CGDATA read, H/V counters, STAT77 (version 1), STAT78 (PAL bit4 from the
  cartridge region, version 2).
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
    centre and flip bits), plus basic 2/4/8-bpp tile fetch for modes 2-6 with
    approximate generic priority (offset-per-tile and exact mode quirks are
    not implemented; Chrono Trigger's mode-2 logo is only partially rendered).
    Tilemaps: 32x32/64x32/32x64/64x64 four-screen layout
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
    bits 4-3 add the configured 8 KiB gap on top of that. Equal-priority
    sprite ties keep the lower OAM index on top (hardware/Snes9x order; needed
    for Mega Man X's layered HUD gauge). 32-sprite line cap, priority ordering
    approximated for Mode 1.
  - **Windows**: W12SEL/W34SEL/WOBJSEL per-layer 2-bit fields (bit 1 enable,
    bit 0 inverted/outside), WH0-WH3 inclusive horizontal boundaries (empty
    when left > right), WBGLOG/WOBJLOG OR/AND/XOR/XNOR combination when both
    windows are enabled, TMW/TSW gating; window masking is applied to BG1-4
    and OBJ on both main and subscreen. `SnesMachine::prepareHdmaLineStates()`
    captures the HDMA enable mask and channel registers at frame start
    (configured during the previous VBlank), parses direct/indirect HDMA
    tables, replays each enabled channel's writes through the PPU register file
    per visible scanline and stores one `SnesPpuRegSnapshot` per row; the
    renderer consumes those snapshots, so destinations such as `$212C` (TM),
    `$2105` (BGMODE), scroll, window, colour-math and Mode 7 registers update
    per line. CPU writes to snapshot PPU registers during the visible slice are
    replayed on their scanline; `$420C`/`$43xx` HDMA control writes are replayed
    by cycle so a late frame-start enable/disable does not drop the frame's
    HDMA. Header semantics follow Fullsnes: `00h` terminates, `01h..80h`
    transfers one unit on the first line then pauses for count-1 lines (`80h`
    is non-repeat 128, used by Contra III title), and `81h..FFh` repeats one
    unit per line for `hdr-80h` lines. PPU storage ports (`$2104`,
    `$2118/$2119`, `$2122`) are excluded because PPU memories are not part of
    the per-line register snapshot.
  - **Colour math**: CGWSEL math window/always/never gating, CGADSUB
    add/subtract and half math per layer/backdrop, subscreen evaluation or
    COLDATA fixed colour, main-screen clip-to-black conditions. With CGWSEL.1
    (subscreen mode) and half math, a real subscreen pixel is halved
    (`(Main +/- Sub) >> 1`) while a transparent subscreen falls back to
    `Main +/- FixedColour` **unhalved**; without CGWSEL.1 half math always
    halves `Main +/- FixedColour` (matches Snes9x MATHS1_2/MATHF1_2). The fixed
    colour (`fixedBgr`) is recomputed from each restored per-line snapshot so
    HDMA COLDATA gradients (`$2132`) render per scanline. OBJ palettes 0-3
    ignore CGADSUB bit 4 and always show raw main-screen colours; only OBJ
    palettes 4-7 receive colour math.
  - Force blank (`$2100` bit 7) and brightness 0 produce a black frame.
  - **Frame timing / H-V counters**: `SnesMachine::runFrame` executes the
    visible CPU slice (VBlank starts at V=225 NTSC / 240 PAL, matching real
    VBlank length) and renders from the per-line snapshots before VBlank/NMI,
    so the framebuffer reflects the completed frame state rather than a partial
    next-frame update. The CPU H/V timer IRQ (`$4200` bits 5-4, `$4207-$420A`,
    `$4211` TIMEUP/ack cleared on read or IRQ-mode disable) fires on mapped
    scanline/dot cycles once per frame, wakes `WAI` and is used by Midway titles
    (MK2/MK3/UMK3) in place of NMI. Reading SLHV (`$2137`) latches the current
    V/H counters (V=225/240 at the visible split) for OPVCT (`$213D`) and OPHCT
    (`$213C`), enabling VBlank-window polling such as MK1's sound queue.
    HVBJOY (`$4212`) returns bit7 VBlank and bit6 HBlank (dots ~274..340 of
    each scanline); Midway V-IRQ handlers wait for HBlank to force blank the
    last visible lines before VBlank (MK3/UMK3 bottom rows 215-223 match
    Snes9x black). RDNMI and VBlank flags auto-clear at frame end.

## Not implemented yet (planned)

- **HDMA to storage ports / per-line OAM decode**: HDMA writes to `$2104`,
  `$2118/$2119` and `$2122` are ignored (PPU memories are not snapshotted per
  line). Sprite decode is hoisted once per frame and uses the first line's
  OBSEL; per-line OBSEL/OBJ tile-size changes are not modelled.
- **Mid-frame raster timing**: scanline-level replay of CPU PPU register writes
  and HDMA is implemented, but it is not dot/HBlank-accurate and frame timing
  maps CPU cycles linearly onto 262/312 scanlines; the last ~0.15% of one
  captured SMW intro-iris frame still differs from Snes9x because its CPU/HDMA
  write frontier crossed the raster during that frame.

- **Mosaic** (stored only), pseudo-hires/interlace, complete mode 2-6
  features (offset-per-tile, exact priority/palette behavior), EXTBG,
  Mode 7 exact fixed-point clipping formula and `M7SEL` outside behavior.
- Sprite overflow/time-over status flags; sprite priority rotation; exact
  OAM/VRAM read prefetch semantics and open-bus behaviour; exact H/V timer edge
  timing (line/dot approximation is implemented and sufficient for the
  validated Midway V-IRQ/VBlank gates), and exact H-counter wrap/open-bus
  behaviour.


## Evidence today

- `tests/test_snes_ppu.cpp` (17 tests): colour-math window gating, W12SEL/TMW
  layer window masking, hidden scanline-0 sampling, OBJ equal-priority OAM
  tie-break order, OBJ palette 0-3 colour-math
  bypass, general HDMA non-window destination updates (including the `80h`
  non-repeat header) and late-disable frame-start snapshot, reverse B-bus->CPU
  DMA zero-fill from MPYL, STAT78 PAL bit4, CGWSEL submode-half transparent
  rule, per-line COLDATA fixed colour, H/V timer IRQ once per frame, CPU PPU
  register-write replay on its scanline, Snes9x-verified auto-joypad register
  layout, HVBJOY HBlank/VBlank flags and SLHV H/V VBlank latch.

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
- Contra III Stage 1 and Super Castlevania IV Stage 1 are reached with the
  current JIT/interpreter; the Castlevania IV menu is pixel-identical to
  Snes9x and the Contra III title matches except for the selected-row blink.
  Chrono Trigger reaches its controllable opening bedroom (title/intro logo
  uses partial mode-2 rendering); Super Metroid reaches Ceres station with a
  persistent gameplay top-strip rendering defect (repeating pink/cyan stripe
  tiles in the top ~36 rows, identical in JIT and interpreter, root cause
  unresolved). Full Snes9x gameplay comparisons for these scenes were not
  obtained (desktop-safety constraint).
- Current-batch headless Snes9x 1.63 comparisons (official libretro core
  `1.63 af870e0`): Mega Man X static pages (including frame 2700 after the
  CGWSEL.1 half fix) are pixel-identical; MK1 title red HDMA COLDATA gradient
  matches Snes9x after the per-line fixed-colour fix (remaining 3,142 px are
  MIDWAY/TOURNAMENT highlight palette phase), and the Round 1->FIGHT/ROUND 2
  transition now runs after SLHV V-counter latching; MK2 story frames 2400/3000
  match within the reference RGB565 rounding (0 px >4) and the first fight is
  reached. MK3/UMK3 title and story frames match after RGB565 quantisation;
  their bottom rows 215-223 match Snes9x black after the HVBJOY HBlank flag
  fix, and both reach the first fight in JIT and (after the APU IPL timing
  fix) the reference interpreter. Mega Man X stage frame 8500's HUD now
  matches Snes9x after the equal-priority OAM sprite tie-break fix (lower OAM
  index wins), resolving the previous 48-px life-gauge top-half defect; the
  remaining 508 px are the walking player-pose phase (x114..143, y93..126)
  from frontend input-frame alignment. Audio/gameplay phase timing and modes
  2-6 remain open.
- Still approximate/unvalidated overall: complete modes 2-6, mosaic, dot-level
  mid-frame CPU raster timing, audio mix/gain calibration and interpolation, the
  Super Metroid top-strip defect and broader gameplay/control evidence remain
  pending (`docs/SNES_GAMES.md`).
