# SNES PPU (planned)

**Status: planned — not implemented.** The SNES picture-processing unit is
the video half of the SNES hardware model. This document records the scope the
future PPU must cover; nothing here is rendered by Retro Recomp today. See
`docs/SNES.md` for platform status and `docs/ROADMAP.md` Phase 9 for order.

## Planned model scope

- **Output:** 256x224 (NTSC) / 256x239 (PAL) progressive framebuffer, with
  the per-scanline composition approach used by the Mega Drive VDP kept as a
  design reference but not shared code.
- **Backgrounds:** modes 0-7, including the affine **Mode 7** transform
  (rotation/scaling/sheet mapping), per-BG tilemap/character data in VRAM,
  2/4/8 bpp tile formats, tilemap entries (palette, priority, flip, tile
  index) and scroll registers (2 x horizontal + 1/2 vertical per BG).
- **Objects (OBJ):** up to 128 sprites with the SNES size/tile formats,
  priority ordering, flip, palette and the 32-64-128-256 px size table;
  per-line sprite limits and the OBJ-over-BG priority rules.
- **Windows:** two window windows with per-layer enable masks (BG1-4, OBJ,
  math), colour window behaviour.
- **Colour math:** add/subtract half-colour and fixed-colour modes, direct
  colour (mode 7), CGRAM 256-entry x 15-bit colour, brightness math.
- **Timing:** VBlank/HBlank flags, H/V counters, OAM/VRAM/CGRAM DMA (via the
  68k-side DMA channels, modelled separately), interlace handling.

## Registers and memory (planned)

- VRAM 64 KiB, CGRAM 512 bytes (256 x 15-bit), OAM 544 bytes (128 x 4 bytes
  + high table); the VDP/main-CPU ports at `$2100-$213F` (status, VRAM
  address, data, CGRAM/OAM ports, counters, WRAM ports).
- The 68k interface mirrors the Mega Drive's bus pattern but with SNES
  addresses; DMA channels 0-7 (MDMA/HDMA) are separate from the Mega Drive's
  VDP DMA model.

## Planned deliverables

1. `src/snes/ppu/` — register file, VRAM/CGRAM/OAM storage, scanline
   compositor, window and colour-math passes, Mode 7 transform.
2. Unit tests per feature (tile decode, sprite priority, window masking,
   colour math, Mode 7), following `docs/TESTING.md` conventions.
3. Visual comparison against Snes9x captures for each validated game.

Nothing in this file is evidence of working SNES video; see
`docs/SNES_GAMES.md` for validation status.
