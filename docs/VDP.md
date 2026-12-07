# VDP

## Implemented

- 64 KB VRAM, 64×9-bit CRAM, 40×11-bit VSRAM
- VDP registers 0–23 (stored; relevant ones interpreted)
- Data port reads/writes with auto-increment from register 15
- Control port command words and register writes
- CRAM packing/unpacking (BGR 9-bit)
- Status register: PAL, DMA busy, HBlank, VBlank, VInt flag
- VInt and HInt lines, line counter reload
- 68k→VDP DMA (VRAM, CRAM, VSRAM), VRAM fill, VRAM copy
- Plane A, plane B, window plane
- Horizontal scrolling (full-screen / per-line / cell modes partially)
- Vertical scrolling (full and 2-cell column modes)
- 32/64-cell plane sizes
- Sprites: linked list, sizes up to 4×4 cells, flips, palette, priority,
  per-line limits and priority composition
- Backdrop color
- Per-scanline rendering with 320×224 output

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
- Copy reads VRAM and writes the destination space.

DMA timing is immediate. This is sufficient for static screens; it can differ from
hardware during active display and is a known compatibility risk.

## Rendering

For each scanline:

1. Fill with backdrop.
2. Compute plane A/B cells using horizontal/vertical scroll.
3. Apply the window plane in its configured region.
4. Sample 4bpp tiles with flips and palette selection.
5. Parse the sprite list, apply 20/16 sprite and per-line limits, and composite
   using sprite/plane priority.
6. Write 320 ARGB pixels (32-pixel horizontal offset in H32 mode).

Priority ordering is approximated as: backdrop < low B < low A < low sprite <
high B < high A < high sprite, with per-tile/sprite priority bits.

## Status and interrupts

- VBlank status is set from line 224 to the end of the frame.
- VInt is requested at line 224 when register 1 bit 5 is set.
- HInt decrements the line counter; when it expires and register 0 bit 4 is set,
  a level-4 interrupt is requested.
- Reading the control port returns the status and clears pending VInt/HInt flags.
- HV counter is line-based with a fixed horizontal approximation.

## Tests

- VRAM write + auto-increment byte order
- CRAM write and backdrop packing
- VBlank/VInt status behavior
- Plane A tile rendering to a single pixel using CRAM
- 68k→VRAM DMA from work RAM

## Limitations

- Shadow/highlight mode is not implemented.
- Interlace modes are not rendered correctly.
- VDP FIFO, exact status bit 8/9 timing, and write stalls are not modeled.
- Sprite collision and overflow flags are not maintained.
- Horizontal scroll mode selection and per-column VSRAM are simplified.
- 128-cell playfields are not fully supported.
- HV counter is approximate.
