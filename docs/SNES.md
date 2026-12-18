# Super Nintendo (SNES) platform

**Status: planned / in development — not supported.** No SNES game has been
recompiled, executed through the native pipeline, or gameplay-validated yet.
What exists today is the SNES platform's *container layer* (ROM loading and
header validation), its own embedded-ROM and cache identity, its diagnostics
tool and this documentation set. The 65C816 decoder, IR lowering, reference
interpreter, JIT, PPU/APU hardware model, host integration and compatibility
evidence are all future work (`docs/ROADMAP.md` Phase 9).

This document describes the SNES core only. The Mega Drive platform has its
own documents (`docs/MEGA_DRIVE_HARDWARE.md`, `docs/M68K.md`, `docs/VDP.md`,
`docs/Z80.md`, `docs/AUDIO.md`, `docs/COMPATIBILITY.md`, `GAMES.md`); they are
never re-scoped to SNES.

## ROM format and validation

- Supported images: raw `.sfc` dumps and `.smc`/`.swc` copier dumps. A 512-byte
  copier header is detected by `size % 1024 == 512` and stripped before
  hashing and header parsing; the original file on disk is never modified.
- The internal header lives at `$007FC0` (LoROM) or `$00FFC0` (HiROM).
  ExLoROM/ExHiROM (header past the 4 MiB window) are recognised by the
  container but not yet supported and are reported as planned.
- Header fields parsed by `RetroRecomp::snes::SnesRom` (`src/snes/rom.h`):

  | Offset (header-relative) | Field | Notes |
  |---|---|---|
  | `$00-$14` | Title | 21 bytes, trailing spaces trimmed, bytes kept verbatim |
  | `$15` | Map mode | Bit5 marks a valid value; low nibble Lo(0)/Hi(1)/ExLo(2)/ExHi(3); bit4 = FastROM |
  | `$16` | Cartridge type | e.g. `$02` = ROM + RAM + battery |
  | `$17` | ROM size code | declared size `1 << (code + 10)` bytes (SMW `$09` = 512 KiB) |
  | `$18` | SRAM size code | `0` = none, else `1 << (code + 10)` bytes (SMW `$01` = 2 KiB) |
  | `$19` | Region | `$00` Japan, `$01` USA, `$02` Europe, … |
  | `$1A` / `$1B` | Developer / version | informational |
  | `$1C-$1D` | Checksum complement | little-endian; XORs with the checksum to `$FFFF` |
  | `$1E-$1F` | Checksum | little-endian byte sum (see below) |
  | `$30-$31` | Native-mode reset vector | little-endian (often `$FFFF` when unused) |
  | `$3C-$3D` | Emulation-mode reset vector | little-endian; the boot entry point |

- Checksum rule (SNES header spec): the checksum is the 16-bit sum of all
  bytes of the ROM *as if it were the power-of-two size declared in the
  header* (smaller images are mirrored; larger images contribute the declared
  prefix). The four checksum/complement bytes always add `0x1FE` to that byte
  sum, because a byte and its one's complement sum to `0xFF`. The stored
  checksum/complement pair must XOR to `$FFFF`; a mismatch with the computed
  sum is a warning (`validationMessage`), not a rejection — the same policy
  the Mega Drive container uses for header checksums.
- Validation rules: image >= 32 KiB, a recognised LoROM/HiROM map mode
  (bit5 set, low nibble 0/1), and an even emulation reset vector inside
  bank 0. `RetroRecomp::snes::SnesRom::info.valid` is false otherwise.
- The reset vector is little-endian: Super Mario World stores bytes `00 80`
  at `$007FFC`, i.e. PC = `$8000`; in LoROM, `$8000` in bank 0 mirrors file
  offset `$000000`, where the reset stub (`SEI`, …) lives.

## Diagnostics tool

`snesretrotool` (target `snesretrotool`) is the SNES platform's headless
diagnostic; it is separate from the Mega Drive `retrotool` and never reuses
its commands or `MD_*` variables.

```bat
build\Release\snesretrotool.exe info    "roms\Super Mario World (U) [!].smc"
build\Release\snesretrotool.exe validate "roms\Super Mario World (U) [!].smc"
build\Release\snesretrotool.exe analyze "roms\Super Mario World (U) [!].smc"
build\Release\snesretrotool.exe disasm  "roms\Super Mario World (U) [!].smc" 00:8000 40
```

`info` prints size (and whether a copier header was stripped), SHA-256 of the
raw image, map mode, title, ROM/SRAM sizes, region, checksum pair/computed
values, both reset vectors and the validation verdict. `validate` prints
`VALID`/`INVALID` and exits non-zero on invalid images. `analyze` runs the
65C816 recursive-descent static analysis (instructions, block entries, code
bytes, indirect sites, issues, coverage); for Super Mario World it reports
1368 instructions, 171 block entries, 1 indirect site and 0 issues
(COMPLETE). `disasm` disassembles from `[bank:pc]` (default: the reset vector)
for a given instruction count and tracks `REP`/`SEP` widths.

## CPU frontend and memory map (implemented, not yet recompiled)

The 65C816 decoder, disassembler, static analysis and reference interpreter
live in `src/snes/cpu/`; the LoROM/HiROM/WRAM/SRAM memory map is
`src/snes/bus.*`. See `docs/SNES_CPU.md` for the covered instruction set,
documented approximations (approximate base cycles, decimal V, `WDM` as NOP,
analysis width heuristics), the test inventory (35 tests in `snestests`) and
the Super Mario World boot-slice/analysis evidence. The PPU/APU/CPU/DMA
register ranges (`$2000-$5FFF`) are placeholders in the bus today (reads
return 0, writes ignored); no native code is generated yet, so the launcher
still keeps **Recompile/Start disabled** for SNES images and the game list
stays "Planned".

## Launcher integration (identification only)

`retrolauncher` accepts SNES images alongside Mega Drive ones:

- Browse offers `*.smc`, `*.sfc`, `*.swc` and `*.fig` next to the Mega Drive
  extensions (a combined "Retro ROMs" filter plus per-console filters), and
  the dialog starts in the project's `roms/` folder.
- On load, `RetroRecomp::identifyRomPlatform` (`src/common/platform_id.h`) identifies
  the console: the SNES internal-header probe runs first (it skips a 512-byte
  copier header virtually), then the Mega Drive `SEGA` signature at `$100`,
  then the file extension as a hint. The result is logged, e.g.
  `[ROM] Console identified: Super Nintendo (SNES) - LoROM internal header at $007FC0`.
- The info panel then shows the SNES container header parsed by
  `RetroRecomp::snes::SnesRom`: title, map mode, region, SRAM size, checksum
  stored/computed and the reset entry.
- **Recompile ROM and Start Game stay disabled** for SNES images, and queued
  SNES items are parked with the status `SNES planned`: there is no SNES
  pipeline to run yet. Loading an SNES ROM claims no support; it only
  identifies and displays it.

Two integration defects were fixed along the way and are guarded by tests:

1. The Mega Drive loader's SMD deinterleave is triggered by the `$AABB`
   marker at offset 8, which copier `.smc` headers can also contain (Super
   Mario World's dump does) - it used to shred the SNES image into garbage.
   Images with a valid SNES internal header are now never deinterleaved
   (`hasSnesInternalHeader`, `tests/test_rom.cpp`).
2. The SNES container's ExLoROM/ExHiROM recognition read `$0040FFD5` for any
   image >= 320 KiB, even though that offset only exists past the 4 MiB
   window - an out-of-bounds read that crashed the launcher on a garbage
   image (`tests/test_snes_rom.cpp`).

## Embedded ROM and cache identity (kept separate from Mega Drive)

The embedding *system* is the same shape as the Mega Drive one — a trailer
after the PE image that the Windows loader ignores — but every SNES artefact
uses its own files and magic so the two pipelines can never cross-read:

| | Mega Drive | SNES |
|---|---|---|
| Trailer magic | `MDROM1` (8 bytes) | `SNESROM1` (8 bytes) |
| Reader/writer | `megadrive/embedded_rom.*` | `snes/embedded_rom.*` |
| Release folder | `Release/` | `ReleaseSNES/` |
| Release README / packaging | `megadrive/game_release.*` | `snes/release.*` |
| Native cache extension | `.mdc` | `.snc` |
| Cache directory | `cache/` | `snes_cache/` |
| Cache key | ROM SHA-256 | `snes-<guestStateLayout>-<hostBackend>-v<version>-<sha256>` (`snes/cache.h`) |

A Mega Drive release therefore reports "no embedded ROM" when read with the
SNES reader and vice versa (covered by tests in both directions).

## Reference emulator

Comparisons use **Snes9x** at `C:\Games\Emuladores\snes9x`, following the
project convention of validating against an independent reference emulator
(the Mega Drive pipeline uses Kega Fusion 3.64). No SNES comparison has been
recorded yet because no SNES build exists to compare.

## Game list

`docs/SNES_GAMES.md` lists every SNES dump known to the project with its
validation status. Today that is Super Mario World, whose ROM container is
validated by `snesretrotool` but which is **not** recompiled or
gameplay-validated — it stays "planned" until the full pipeline runs on it.

## Remaining work (in order, per `docs/ROADMAP.md` Phase 9)

Done: ROM container; 65C816 decoder, disassembler, architectural state and
static analysis; reference interpreter; LoROM/HiROM/WRAM/SRAM memory map
(`docs/SNES_CPU.md`).

1. IR lowering for the 65C816.
2. x64 backend with the SNES cache (`.snc`, platform+guest+backend keying) and
   JIT-versus-interpreter differential tests.
3. Hardware model: PPU/APU/DMA/input/timing/persistence (the bus currently
   leaves `$2000-$5FFF` as placeholders).
4. `snesgame` host executable + launcher recompile/start wiring + `ReleaseSNES`
   packaging wired into the launcher.
5. Compatibility evidence: `docs/SNES_GAMES.md` entries with headless frames,
   control metrics, audio/JIT checks and Snes9x captures - required before any
   SNES game (or the platform itself) is described as supported.
