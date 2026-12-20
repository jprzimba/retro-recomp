# SNES PPU (experimental baseline, accuracy in progress)

**Status: experimental baseline.** `src/core/snes/ppu.*` implements the register
file, memories and a scanline-oriented software renderer sufficient to boot and
render scenes in Super Mario World, Contra III, Super Castlevania IV, Chrono
Trigger, Super Metroid, Mega Man X, Mortal Kombat, Mortal Kombat II, Mortal
Kombat 3, Ultimate Mortal Kombat 3, F-Zero, Donkey Kong Country, Donkey Kong
Country 2 and the five Street Fighter titles (see `docs/SNES_GAMES.md`).
Windows, colour math, per-line general HDMA register updates (direct/indirect
tables, 1/2/4-byte units, destinations across the PPU register file) with a
per-channel state machine (A2A/NTRL preloads, mid-frame enables,
repeat/pause/termination, mode-2 double writes), per-scanline CPU
register-write replay bounded at HBlank start (dot 274), visible-frame PPU
memory capture before the final HBlank, HDMA frame-start snapshots, per-line
COLDATA recompute,
per-scanline CGRAM snapshots for HDMA palette animation, BG3 offset-per-tile
per-column scroll overrides for modes 2/4/6, Mode 7 13-bit affine transforms,
VMAIN 8/9/10-bit address rotations and the PPU general multiply result, CGWSEL
submode-half rules, SLHV H/V counter latches, HVBJOY HBlank/VBlank flags,
real/general colour-math subtract-half clamping, OAM byte addressing with
OAMADDL/H VBlank/force-blank reload, 8-bit sprite VPos wrap across the top edge
and VRAM `$2139`/`$213A` read prefetch are implemented;
modes 2-6 remain incomplete beyond the validated paths (hires Mode 5/6,
direct colour, mosaic, HDMA to OAM/VRAM storage ports and exact dot-level
mid-frame timing are still planned or partial), and Super Metroid's gameplay
top-strip rendering defect remains unresolved, so the platform is not validated
(`docs/SNES.md`, `docs/SNES_GAMES.md`).

## Implemented

- **Registers `$2100-$213F`**: INIDISP, OBSEL, OAMADDL/H/DATA, BGMODE, MOSAIC
  (stored), BGnSC, BG12NBA/BG34NBA, scroll registers (write-twice latches,
  shared `Prev1/Prev2` like hardware), VMAIN, VMADDL/H, VMDATAL/H, M7SEL,
  M7A-D/X/Y (write-twice), CGADD/CGDATA, window registers, TM/TS/TMW/TSW,
  CGWSEL/CGADSUB/COLDATA/SETINI, MPYL/M/H, SLHV, OAMDATA read, VMDATA read,
  CGDATA read, H/V counters, STAT77 (version 1), STAT78 (PAL bit4 from the
  cartridge region, version 2).
- **VRAM 64 KiB**: word-addressed `$2116/$2117`, VMAIN increment timing
  (bit 7 high/low), increment steps 1/32/128 (bits 1-0) and exact 8/9/10-bit
  address rotation remapping (bits 3-2) per Fullsnes: the 9-bit rotation keeps
  bit0 (P) into bit3 and the 10-bit rotation keeps bits0-1 (PP) into bits3-4.
- **PPU multiply result (`MPYL/M/H`)**: outside Mode 7 drawing the general
  multiply is signed 16-bit M7A times the signed high byte of M7B (`M7A *
  (M7B >> 8)`), shared M7_old latch included. MK1's menu setup reads MPYL to
  choose its tilemap row for the selection highlight; using M7B's low byte
  moved the highlight to the hidden map half.
- **CGRAM** 256 x 15-bit BGR with write-twice latch and auto-increment; 5-bit
  to 8-bit colour expansion replicates the top bits like Snes9x; **OAM** 544
  bytes (128 sprites x 4 bytes + 32-byte high table). `$2104` follows the
  hardware 10-bit byte address: even/odd byte pairs latch/commit words below
  `$200`, addresses `$200-$21F` write high-table bytes directly (and
  `$220-$3FF` mirror them). Writing `$2102/$2103` loads the 9-bit reload value
  and reloads the internal byte address (shifted left one bit); the address
  also reloads from OAMADDL/H at the start of VBlank when not force-blanked and
  when force-blank is cleared. Donkey Kong Country and Donkey Kong Country 2
  write OAMADDL/H once at boot and rely on this per-frame reload for their
  544-byte OAM DMA streams.
- **VRAM read prefetch**: `$2116/$2117` writes prefetch the word at the new
  address into a 16-bit read buffer; `$2139/$213A` return that buffer and, on
  the incrementing byte (high with VMAIN bit7 set, low otherwise), prefetch the
  word at the current address before incrementing. This matches the dummy
  `LDA $2139` + 16-bit read loop DKC uses to copy its BG2 tilemap from VRAM to
  WRAM without a one-word shift.
- **Rendering** (`SnesPpu::render`, 256x224):
  - **Visible scanlines**: SNES scanline 0 is hidden; output rows 0..223 map
    to PPU V-counter lines 1..224 (vertical sampling uses `y + 1`).
  - Backdrop from CGRAM[0] and INIDISP brightness scaling.
  - Backgrounds: Mode 0 (2bpp x4), Mode 1 (BG1/BG2 4bpp, BG3 2bpp), Mode 3
    (BG1 8bpp, BG2 4bpp), Mode 7 (8bpp affine transform using the hardware
    decoded 16-bit M7A-D matrix, signed 13-bit M7X/M7Y centers and M7HOFS/VOFS
    offsets with the shared M7_old latch, low-6-bit truncation before matrix
    sums, M7SEL H/V flip and repeat modes 0/1 wrap, 2 transparent, 3 tile-0),
    plus basic 2/4/8-bpp tile fetch for modes 2/4/6.
    For modes 2/4/6 the BG3 tilemap is repurposed as an offset-per-tile table:
    BG1/BG2 per-column horizontal overrides replace the BGnHOFS upper bits
    (fine 3 bits retained) and vertical overrides replace the VOFS value.
    Modes 2/6 use row 0 for horizontal and row 1 (+8 pixels in BG3 space) for
    vertical entries; Mode 4 uses one row with bit 15 selecting vertical vs
    horizontal. Valid bits are bit 13 (BG1) / bit 14 (BG2), the leftmost
    visible tile column is exempt, and entries follow BG3's map base/size and
    scroll (low 3 scroll bits ignored). This renders Mortal Kombat II's
    Kintaro-crushing-the-Acclaim-logo secret intro; hires Mode 5/6, direct
    colour and 16x16 BG3 offset corner cases remain approximate.
    Tilemaps: 32x32/64x32/32x64/64x64 four-screen layout
    with tile flips, palettes and priority bit; 4bpp/2bpp/8bpp planar tile
    decode (2bpp interleaved plane pairs, 8bpp four plane pairs, 64 bytes per
    tile); character base in 4K-word steps, tilemap base in 1K-word steps;
    16x16 background tiles via BGMODE bits 4-7.
  - Full SNES layer priority order is used for all modes: Mode 1 includes the
    `BGMODE` bit 3 (BG3 high priority) order, while modes 0/2-7 interleave
    OBJ3 > BG1.1 > BG2.1 > OBJ2 > BG1.0 > BG2.0 > OBJ1 > BG3.1 > BG4.1 >
    OBJ0 > BG3.0 > BG4.0 > backdrop. OBJ priority 0 therefore stays behind
    every BG layer on the main screen (Mortal Kombat II's select-screen fade
    relies on its grey mask sprites being behind the BG1 portrait on the main
    screen while still contributing to the subscreen colour-math subtraction).
  - Sprites: OAM decode once per frame (hoisted out of the pixel loop, with a
    per-scanline active list), 9-bit two's-complement X (values 0x100..0x1FF
    are negative positions such as -4 and wrap partially onto the left edge;
    Mortal Kombat II's secret-intro Shao Kahn walk-in), 8-bit VPos wrapping
    across the top edge ((VPos+1)&0xFF with modulo-256 row selection; Donkey
    Kong Country 2's top-row banana sprites), 9-bit tile number,
    palette, priority, H/V flip, small/large sizes from OBSEL, 4bpp tile
    decode, 16x32 OBJ subtile grid addressing (no carry across the two 16-tile
    halves).
    Tile index 0x100-0x1FF selects the second OBJ pattern table: the 0x100 bit
    contributes `0x100 * 32 = 0x2000` bytes through the tile index and OBSEL
    bits 4-3 add the configured 8 KiB gap on top of that. Equal-priority
    sprite ties keep the lower OAM index on top (hardware/Snes9x order; needed
    for Mega Man X's layered HUD gauge). 32-sprite line cap; per-line OBSEL /
    OBJ tile-size changes are not modelled.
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
    HDMA. CPU PPU-register replay uses the HBlank-to-HBlank output-row interval
    (dot 274 boundary): a write in active line V affects output row V-1, while
    a write in HBlank of line V affects the next row. Timed writes made from an
    H/V-IRQ handler also depend on the CPU's 7/8-cycle hardware interrupt-entry
    accounting (`snesCpuNmi`/`snesCpuIrq`); fixing that removed the intermittent
    black bottom letterbox row on Super Street Fighter II - The New Challengers
    fight frames (`docs/SNES_SSF2NC_NOTES.md`). HDMA channels follow the
    hardware/Snes9x per-channel model: channels disabled at frame start retain
    CPU-preloaded A2A (`$43x8/$43x9`) and NTRL (`$43xA`) state, and a mid-frame
    `$420C` enable resumes that state (consuming the preloaded line count and
    reading the table header, with direct/indirect cursors, pause/repeat
    cadence and `00h` termination) instead of staying inactive. Header
    semantics follow Fullsnes: `00h` terminates, `01h..80h`
    transfers one unit on the first line then pauses for count-1 lines (`80h`
    is non-repeat 128, used by Contra III title), and `81h..FFh` repeats one
    unit per line for `hdr-80h` lines. PPU storage ports `$2104` (OAMDATA) and
    `$2118/$2119` (VMDATA) are excluded because those memories are not part of
    the per-line register snapshot. CGRAM data `$2122` is supported: HDMA
    writes to CGRAM (e.g. Mortal Kombat II's channel-4 `DMAP=$43` /
    `BBAD=$21` four-byte pattern writing `$2121,$2121,$2122,$2122` per line)
    are replayed and a 256-entry CGRAM snapshot is captured for every visible
    row in `SnesMachine::hdmaLineCgram_`; `SnesPpu::render` consumes the
    per-line palette and restores the live CGRAM afterwards, so tower/Battle
    Plan OBJ palette animation renders per scanline.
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
    next-frame update. PPU VRAM/CGRAM/OAM are captured after the last rendered
    row's active pixels (V=224) and before the final HBlank, then the live
    end-of-visible memories are restored after rendering. Midway titles
    (MK3/UMK3) run their next-frame OAM DMA during that final HBlank while
    VBlank uploads the matching VRAM/CGRAM; pairing next-frame OAM with
    current tile data broke UMK3's menu icon animation, mode-selector border
    transition and character-select preview. Writes in the final HBlank and
    VBlank stay in the live state for the next frame. The CPU H/V timer IRQ
    (`$4200` bits 5-4, `$4207-$420A`, `$4211` TIMEUP/ack cleared on read or
    IRQ-mode disable) fires on mapped scanline/dot cycles once per frame, wakes
    `WAI` and is used by Midway titles (MK2/MK3/UMK3) in place of NMI. Reading
    SLHV (`$2137`) latches the current V/H counters (V=225/240 at the visible
    split) for OPVCT (`$213D`) and OPHCT (`$213C`), enabling VBlank-window
    polling such as MK1's sound queue. HVBJOY (`$4212`) returns bit7 VBlank
    and bit6 HBlank (dots ~274..340 of each scanline); Midway V-IRQ handlers
    wait for HBlank to force blank the last visible lines before VBlank
    (MK3/UMK3 bottom rows 215-223 match Snes9x black). RDNMI and VBlank flags
    auto-clear at frame end.

## Not implemented yet (planned)

- **HDMA to OAM/VRAM storage ports / per-line OAM decode**: HDMA writes to
  `$2104` and `$2118/$2119` remain ignored. Visible-period CPU/VRAM/OAM/CGRAM
  writes before the final HBlank are sampled once per frame rather than per
  scanline; the final HBlank is excluded from the current frame and persists
  to the next frame. Sprite decode is hoisted once per frame and uses the
  first line's OBSEL; per-line OBSEL/OBJ tile-size changes are not modelled.
  Per-line CGRAM palette snapshots are implemented.
- **Mid-frame raster timing**: scanline-level replay of CPU PPU register writes
  and HDMA is implemented, but it is not dot/HBlank-accurate and frame timing
  maps CPU cycles linearly onto 262/312 scanlines; the last ~0.15% of one
  captured SMW intro-iris frame still differs from Snes9x because its CPU/HDMA
  write frontier crossed the raster during that frame.

- **Mosaic** (stored only), pseudo-hires/interlace, hires Mode 5/6, complete
  mode 2-6 features (direct colour, exact priority/palette behaviour in every
  mode, 16x16 BG3 offset-table corner cases), EXTBG (Mode 7 BG2 per-pixel
  priority) and Mode 7 mosaic.
- Sprite overflow/time-over status flags; sprite priority rotation; exact
  OAM read/write latch timing edge cases beyond the byte-addressed model and
  open-bus behaviour; exact H/V timer edge
  timing (line/dot approximation is implemented and sufficient for the
  validated Midway V-IRQ/VBlank gates), and exact H-counter wrap/open-bus
  behaviour.


## Evidence today

- `tests/test_snes_ppu.cpp` (43 tests): colour-math window gating, W12SEL/TMW
  layer window masking, hidden scanline-0 sampling, OBJ equal-priority OAM
  tie-break order, full mode-0/2-7 priority interleaving (OBJ priority 0
  behind BG1), mode-2 BG3 offset-per-tile horizontal/vertical overrides,
  VMAIN 9/10-bit rotation masks, MPYL signed-high-byte general multiply,
  Mode 7 centered/scrolled affine sampling, negative 9-bit OAM X wrapping at
  the left edge, OBJ palette
  0-3 colour-math bypass, general HDMA non-window destination updates
  (including the `80h` non-repeat header) and late-disable frame-start
  snapshot, per-scanline HDMA CGRAM palette updates, reverse B-bus->CPU DMA
  zero-fill from MPYL, STAT78 PAL bit4, CGWSEL submode-half transparent
  rule, per-line COLDATA fixed colour, H/V timer IRQ once per frame, CPU PPU
  register-write replay on its scanline, last-HBlank OAM update deferred to
  the next frame, DMA A1T/A1B bank wrap and CPU DMA stall cycles, Snes9x-verified
  auto-joypad register layout and manual `$4016/$4017` serial shift/latch
  state (Super Mario All-Stars input routing), HVBJOY HBlank/VBlank flags, SLHV H/V VBlank
  latch, OAM byte-address model with VBlank/force-blank OAMADDL/H reload and
  544-byte DMA stream, top-edge sprite VPos wrap, subtract-half
  negative-channel clamping, `$2139`/`$213A` VRAM read prefetch sequence,
  mid-frame HDMA enables resuming preloaded A2A/NTRL, direct mode-2 scroll
  writes, HDMA setup writes after the scanline's HDMA start point (H-counter
  ~1106) applying to the following scanline (Yoshi's Island late enable),
  HBlank-bounded CPU PPU-write replay, post-RDNMI NMI ordering,
  visible-period OAM/CGRAM per-scanline replay and active SNES display-band row
  tracking.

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
  CGWSEL.1 half fix) are pixel-identical; MK1 title/menu frames match Snes9x
  within RGB565 rounding (0 px >16, max delta 2) after the per-line COLDATA
  fix, MPYL signed-high-byte general multiply fix (TOURNAMENT/OPTIONS selection
  highlight) and VMAIN 9/10-bit rotation masks; Goro's Acclaim-logo Mode7
  warp/fling frames match Snes9x at aligned animation states (logo region
  0 px >16), and the Round 1->FIGHT/ROUND 2 transition now runs after SLHV
  V-counter latching; MK2 story frames 2400/3000
  match within the reference RGB565 rounding (0 px >4), the first fight is
  reached, the select-screen fade's OBJ0 grey-mask portrait (after the full
  priority interleaving fix) matches Snes9x within RGB565 rounding (0 px >16,
  max delta 2), tower/Battle Plan portrait palettes animate through per-line
  HDMA CGRAM snapshots, and the mode-2 BG3 offset-per-tile path that bends the
  Acclaim logo during Kintaro's secret-intro crush (aligned frames match Snes9x
  within RGB565 rounding: 0 px >16, max delta 2). MK3/UMK3 title and story frames match after
  RGB565 quantisation; UMK3's menu icon animation, mode-selector border move
  and character-select cursor-move/large-preview frames also match Snes9x
  (0 px >16 at aligned frames) after capturing PPU memories before the final
  HBlank, instead of pairing next-frame OAM with current VRAM/CGRAM; F-Zero
  (PAL) Mode 7 title/race rendering and audio match Snes9x on aligned frames
  after the machine DMA fixes (see `docs/SNES_F_ZERO.md`);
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
- Donkey Kong Country (U) (V1.2): title frame 2400 and Kongo Jungle map
  frame 4900 match Snes9x 1.63 within RGB565 rounding (0 px >16, max delta 2);
  Jungle Hijinxs frames 5900 and 6800 aligned to Snes9x frames 5907 and
  6805/6807 match with 0 px >16 and 0 px >4 (max delta 4 on BG2 subtract-half
  green channel from Snes9x's expanded-channel math rounding), VRAM is
  byte-identical (65,536/65,536) at frame 6800/6805 and WRAM differs by 45
  bytes; JIT vs interpreter at frame 6800 is pixel-identical; 7,600-frame
  audio RMS 2,119.87 vs Snes9x 2,121.18 (0.999x, 0 dropped). The three PPU
  fixes and controls evidence are in `docs/SNES_DKC1_NOTES.md`.
- Street Fighter follow-up: visible-period CPU/DMA writes to $2104 OAMDATA and
  $2122 CGDATA (the Street Fighter titles upload OAM/CGRAM in the bottom
  forced-blank border) are replayed per output scanline instead of being
  sampled once at end-of-visible; frame N's earlier rows keep old OAM/CGRAM and
  frame N+1 shows the upload (regression
  `snes_machine_visible_period_oam_cgram_writes_replay_per_scanline`).
  `SnesFramebuffer` also records the active display rows; the host crops those
  forced-blank bars for presentation (active bands 22..213 / 22..214 / 24..214
  for the Street Fighter batch, all 224 rows for SMW/DKC/F-Zero/Mega Man X/MK1;
  see `docs/SNES_SF_BARS_NOTES.md`).
- Donkey Kong Country 2 (U) [!]: the Pirate Panic deck frame 3600 aligned to
  Snes9x 1.63 frame 3662 matches Snes9x within RGB565 rounding outside Diddy's
  idle-pose box x=28..67, y=131..167 (0 px >4, max delta 2); 519 px >4 remain
  inside that box (idle-pose phase). OAM matches the game's WRAM shadow
  byte-for-byte; VRAM differs only in the dynamic OBJ tile area `$3400-$36BF`
  (463 bytes). The 4,500-frame audio RMS is 1,962.03 vs Snes9x 1,960.72
  (1.0007x, 0 dropped). Fixes and controls evidence are in
  `docs/SNES_DKC2_NOTES.md`.
- Street Fighter batch (World Warrior, Turbo, The New, Fight Again, Alpha 2):
  all reach their first fights with controls/audio; aligned title/menu/VS/select
  and fight frames match Snes9x 1.63 within RGB565 rounding (0 px >4, max delta
  2; VRAM identical at checked frames). Fight Again's reported in-fight glitch
  was BG2 vertical scroll 0 instead of 240 because mid-frame-enabled HDMA
  channels were not replayed; World Warrior, Turbo and The New likewise rely on
  mid-visible HDMA enables, while Alpha 2 adds S-DD1 and HBlank-bounded raster
  replay. Fixes, scripts and measurements are in `docs/SNES_SF2WW_NOTES.md`,
  `docs/SNES_SF2T_NOTES.md`, `docs/SNES_SSF2NEW_NOTES.md`,
  `docs/SNES_SF2FA_NOTES.md` and `docs/SNES_SFA2_NOTES.md`.
