# Mega Drive Hardware Model

**Scope.** This is the hardware document for Retro Recomp's first platform,
the Sega Mega Drive — currently the only implemented retro platform. Future
platforms get their own hardware documents under `docs/`; their buses,
devices, and timings are not described here and must not be inferred from
this one.

## Memory map (68000)

| Range | Contents |
|---|---|
| `$000000-$3FFFFF` | Cartridge ROM (mirrored for smaller images, read-only) |
| `$A00000-$A01FFF` | Z80 RAM (8 KB) |
| `$A04000-$A04003` | YM2612 |
| `$A10000-$A1001F` | I/O, controller ports, version register |
| `$A11100` | Z80 bus request |
| `$A11200` | Z80 reset |
| `$A13000-$A1300F` | ROM bank registers (stored; useful for >1 MB carts) |
| `$C00000-$C0000F` | VDP data/control/HV ports |
| `$C00011` | PSG (write) |
| `$E00000-$FFFFFF` | 64 KB work RAM (mirrored) |

Word and long accesses are big-endian. ROM writes are ignored. Addresses are
masked to 24 bits. VDP control word writes at both `$C00004` and `$C00006` are
handled (a missing long-write path here previously dropped the second control
word and broke DMA).

## I/O

- Version register: export/NTSC (`$80`).
- Controller ports A/B/C: TH-based 3-button and optional 6-button protocol.
- Control registers store direction bits.
- Bus request: writes to the high byte at `$A11100`; reads report grant.
- Reset: `$A11200` high releases; low resets the Z80 and holds it at `$0000`.

## Interrupts

- VInt: VDP line 224 (NTSC), vector 30, level 6.
- HInt: VDP line counter (register 10), vector 28, level 4.
- Interrupt delivery respects the 68000 SR mask. The VDP status read clears
  pending VInt/HInt flags.
- Current model delivers interrupts at scanline boundaries.

## DMA

VDP DMA supports 68k→VRAM/CRAM/VSRAM, VRAM fill and VRAM copy. Source regions are
decoded from register 23:

- type 0–1: 68k bus; region 0–3 uses ROM address bits, region 4–7 maps to work RAM
  (`$FF0000 | low16`) and region 5 to I/O space.
- type 2: VRAM fill (data-port write triggers it).
- type 3: VRAM copy.

DMA executes immediately rather than consuming VDP access slots. This is a timing
simplification and is documented as a compatibility risk.

## Timers and synchronization

- 68000: 128,006 cycles/frame, distributed over 262 scanlines.
- Z80: 59,736 cycles/frame, distributed over 262 scanlines.
- Audio: fractional 48 kHz samples generated per line.
- Presentation: paced to 59.922751 Hz independently of the host refresh rate.

## Controllers

Active-high button masks:

`Up Down Left Right B C A Start Z Y X Mode`

The data port returns active-low values in the standard TH layout. 6-button mode
is enabled by default and uses the documented TH pulse sequence; the core reports
extra buttons when enabled.

## Known hardware gaps

- VDP FIFO full/empty timing and 68k stalls
- Exact DMA access-slot stalls and display-active restrictions
- Shadow/highlight mode, interlace rendering, 128-cell playfields
- YM2612 timer/IRQ accuracy and cycle-exact envelope behavior
- Z80 wait states and bus arbitration granularity
- SRAM / mapper hardware beyond simple bank registers
