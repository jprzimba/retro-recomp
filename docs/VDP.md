# VDP

**Scope.** This document describes the Sega Mega Drive VDP as implemented for
Retro Recomp's Mega Drive platform. It is not a generic tile/sprite engine
description: a future platform's video hardware gets its own document and
its own evidence.

## Implemented

- 64 KB VRAM, 64×9-bit CRAM, 40×11-bit VSRAM
- VDP registers 0–23 (stored; relevant ones interpreted)
- Data port reads/writes with auto-increment from register 15
- Control port command words and register writes
- CRAM packing/unpacking (BGR 9-bit)
- Status register: PAL, DMA busy, FIFO empty, VBlank, VInt flag; the hardwired
  d13/d12/d10 bits read as 1 (see "Status register" below)
- VInt and HInt lines, line counter reload
- 68k→VDP DMA (VRAM, CRAM, VSRAM), VRAM fill, VRAM copy
- Plane A, plane B, window plane (fixed 32x32-cell nametable in H32 mode,
  64x32 in H40; register 17/18 RIGHT/DOWN boundaries in 16px/8-line units,
  either-axis window test, window plane replaces plane A inside its region;
  transparent window pixels fall through to plane B, sprites and the
  backdrop rather than revealing the scrolled plane-A cell underneath)
- Horizontal scrolling (full-screen / per-line / cell modes partially)
- Vertical scrolling (full and 2-cell column modes)
- 32/64-cell plane sizes
- Sprites: linked list, sizes up to 4×4 cells, flips, palette, priority,
  per-line limits and priority composition
- Shadow/highlight mode (S/TE): half-intensity tiles/sprites, `3Eh`/`3Fh`
  operator pixels, backdrop dimming, high-priority block lifting
- Backdrop color
- Per-scanline rendering with 320×224 output
- Interlace double-resolution mode (register $0C LSM = 11, Sonic 2
  two-player/attract split screen): 8×16 tiles, logical line =
  2 × output line (single field rendered), sprite Y is a 10-bit field
  offset by +256 logical pixels. Register $10 VSZ/HSZ are shared by
  both planes (no per-plane size fields)

## Control port

Register write: `1 0 RRRRR DDDDDDDD`.

32-bit command:

```
CD1 CD0 A13..A08     (first word)
A07..A00             (first word)
?  ?  ?  ? ? ? ? ?   (second word high byte)
CD5 CD4 CD3 CD2 ? ? A15 A14
```

The second word's bits 7–4 extend the code register. `CD5` triggers DMA when
register 1 bit 4 is set. DMA destination space is selected by `CD2-CD0`
(001 VRAM, 011 CRAM, 101 VSRAM). The implementation follows this layout and
executes data-port writes according to the low code nibble, including commands
with `CD5` set while DMA is disabled (used by Shinobi III for VSRAM writes).

## DMA

- Length in words for 68k→VDP; 68k bus is read and written to the selected space.
- RAM-region sources use `$FF0000 | low16`; ROM-region sources use the 23-bit
  address.
- Fill writes alternating bytes from the last data-port value.
- Copy is byte-granular: the length registers count bytes, the source
  increments by one byte per step and the destination advances by register 15
  (games set increment 1 for contiguous copy-DMA blocks; defect 69 in
  `COMPATIBILITY.md`).

DMA data is applied immediately, but the timing is modelled where guests can
observe it: 68k-to-VDP DMA (types 0/1) halts the 68000 for ~4 cycles per word
(charged to the CPU clock), fill DMA asserts the busy bit for ~12 cycles per
word and copy DMA for ~16. Kega Fusion 3.64 charges effectively nothing for
68k DMA and applies fill instantly (measured with HInt-counting and
status-polling test ROMs); the rates here are the hardware bus/VDP rates the
Golden Axe loaders' phases converge to. Exact FIFO timing is still not
modelled; see defect 36 in `COMPATIBILITY.md` for why the DMA phase matters
(Golden Axe I's stage-load chunk racing the VBlank palette DMA, Golden Axe
III's title handler gating the display-enable write).

## Rendering

For each scanline:

1. Fill with backdrop.
2. Compute plane A/B cells using horizontal/vertical scroll.
3. Replace plane A with the window plane in its configured region
   (transparent window pixels fall through to plane B/sprites/backdrop).
4. Sample 4bpp tiles with flips and palette selection.
5. Parse the sprite list, apply 20/16 sprite and per-line limits, and composite
   using sprite/plane priority.
6. Apply shadow/highlight intensity when register `$0C` bit 3 is set.
7. Write 320 ARGB pixels (32-pixel horizontal offset in H32 mode).

Priority ordering is: backdrop < low B < low A < low sprite < low window <
high B < high A < high sprite < high window, with per-tile/sprite priority
bits. Palette-3 colours `3Eh`/`3Fh`
are only intensity operators while shadow/highlight is enabled; otherwise they
are ordinary colours (sprites that use them as white/yellow would otherwise
disappear).

## Status and interrupts

- The status word always returns `0x3600 | flags`: d13, d12 and d10 are hardwired
  to 1, d9 (FIFO empty) stays asserted because the FIFO is not simulated, and
  d1 reflects an in-progress fill/copy DMA (see "DMA"). Code that polls the
  port for "VDP ready" therefore makes progress instead of spinning with the
  display already blanked.
- VBlank status is set from line 224 to the end of the frame.
- VInt is requested at line 224 when register 1 bit 5 is set.
- The Z80 /INT line is asserted at every VBlank for one scanline,
  independently of register 1 bit 5 (which only gates the 68000 IRQ6): no
  VDP register setting can disable it, and the Z80's own IFF1 gates delivery
  (defect 65; Chiki Chiki Boys and Championship Pro-Am rely on it).
- HInt decrements the line counter on active lines; when it expires and
  register 0 bit 4 is set, a level-4 interrupt is requested. The counter is
  loaded from register 10 at line zero, at every expiry, and on every
  inactive line (held at the reload value through VBlank); writing register
  10 does not load it, so the new period applies at the next expiry.
- Reading the control port returns the status and clears pending VInt/HInt flags.
- HV counter is line-based with a fixed horizontal approximation.

## Tests

- VRAM write + unsigned auto-increment byte order ($80 = +128 row stride)
- CRAM write and backdrop packing, including palettes 2/3 (`A6` address bit)
- VBlank/VInt status behavior and the hardwired status bits / FIFO-empty flag
- Plane A tile rendering to a single pixel using CRAM
- Sprite column-major tile order, Y offset, palette/priority/flip flags
- Shadow/highlight operator sense (`3Eh` highlight, `3Fh` shadow) and palette-3
  `3Eh`/`3Fh` drawn as plain colours when S/TE is clear
- VSRAM A/B interleaving and per-column vertical scroll
- Interlace double-resolution tile height/line mapping and sprite Y offset
- 68k→VRAM DMA from work RAM

## Limitations

- Standard interlace (LSM = 01) is rendered progressively (fields are
  not alternated); double-resolution interlace (LSM = 11) renders the
  even field only.
- Exact FIFO timing and write stalls are not modeled (the FIFO reports empty).
- Sprite collision and overflow flags are not maintained.
- 128-cell playfields are not fully supported.
- HV counter is approximate.
