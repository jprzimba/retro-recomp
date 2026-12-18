# SNES core architecture (container and 65C816 frontend implemented; execution pipeline planned)

This document describes how the Super Nintendo core is structured and where it
is going. It covers the SNES core only; the Mega Drive core's architecture is
`docs/ARCHITECTURE.md`.

**Status:** the container layer, 65C816 CPU frontend (decoder, disassembler,
static analysis, reference interpreter), memory map, embedded-ROM/cache
identity, diagnostics tool and tests are implemented and building. The
execution pipeline (IR → native JIT → hardware model → `snesgame` host) is
planned and must follow the Mega Drive pattern (`AGENTS.md` §5) before any
SNES support is claimed.

## Core separation

The SNES core is a **separate library from the Mega Drive core** so the two
platforms can be maintained independently and a Mega Drive change can never
alter SNES behaviour (or vice versa):

| Target | Kind | Contents |
|---|---|---|
| `snescore` | static library (`src/snes/`) | whole SNES core: ROM container (`rom.*`), cache identity (`cache.*`), `embedded_rom.*` (SNESROM1 trailer), `release.*` (`ReleaseSNES/` packaging), `bus.*` (LoROM/HiROM/WRAM/SRAM map) and `cpu/` (65C816 decoder, disassembler, analysis, state, reference interpreter) |
| `snesretrotool` | console tool (`tools/snesretrotool.cpp`) | `info`/`validate` (container), `analyze` and `disasm` (65C816 frontend) |
| `snestests` | test runner (`tests/test_snes_*.cpp`) | container, 65C816 frontend, embed-trailer, release-packaging and cache-key tests |

`retrocore`, `retrotool`, `retrotests` and `retrogame` keep their Mega Drive
behaviour, caches, `MDROM1` trailer and `Release/` folder untouched;
`retrolauncher` additionally links `snescore` for ROM console identification
and header display. Each platform core has its own directory: the Mega Drive
core lives in `src/megadrive/` and the SNES core in `src/snes/`. Shared code
is limited to genuinely generic helpers (`common/sha256.*`, `common/paths.*`,
`common/types.h`, `common/log.*`), which are compiled into both libraries.

Conventions: namespace `RetroRecomp`; the SNES core (including its embed and
release helpers) lives in `RetroRecomp::snes` under `src/snes/`, separate
from the Mega Drive core under `src/megadrive/`.

## File layout

```
src/snes/rom.h|.cpp            SNES ROM container (SMC strip, header, checksum)
src/snes/cache.h|.cpp          SNES cache keying/version (.snc)
src/snes/embedded_rom.h|.cpp   SNESROM1 trailer reader/writer
src/snes/release.h|.cpp        ReleaseSNES packaging (embed + cache)
src/snes/bus.h|.cpp            LoROM/HiROM/WRAM/SRAM map (MMIO placeholders)
src/snes/cpu/state.h           SnesCpuState + flags (ABI field order)
src/snes/cpu/decoder.h|.cpp    65C816 decoder (all 256 opcodes)
src/snes/cpu/disasm.h|.cpp     65C816 disassembler
src/snes/cpu/interp.h|.cpp     reference interpreter + interrupt delivery
src/snes/cpu/analysis.h|.cpp   recursive-descent static analysis
tools/snesretrotool.cpp        info / validate / analyze / disasm
tests/test_snes_rom.cpp        container tests (incl. the real SMW dump)
tests/test_snes_cpu.cpp        65C816 decoder/interpreter/analysis tests
tests/test_snes_platform.cpp   embed + release + cache-key tests
docs/SNES*.md                  platform documentation (this set)
docs/SNES_GAMES.md             game list / validation status
```

## Planned execution pipeline (Phase 9 step 3)

The SNES pipeline must mirror the Mega Drive order; skipping the interpreter
or differential tests is not allowed (`AGENTS.md` §5):

1. **ROM validation** (done): `RetroRecomp::snes::SnesRom` — SMC strip, header,
   checksum, reset vectors.
2. **Guest decoder/disassembler/analysis** (done): 65C816 under
   `src/snes/cpu/` — single source of truth for encodings, recursive static
   analysis with a coverage/issue report (`snesretrotool analyze/disasm`);
   no second guest CPU is encoded into the Mega Drive's `m68k` modules.
3. **IR lowering** (planned): architecture-independent IR. Today's IR
   implementation lives under `src/megadrive/recompiler/ir/` and is coupled to
   the 68000 builder, so SNES lowering will either generalise it into a shared
   layer or provide its own under `src/snes/`.
4. **Reference interpreter** (done): `snes/cpu/interp.*` executes the full
   65C816 instruction set through `SnesBus`; it is the differential oracle for
   the future JIT (`docs/SNES_CPU.md`).
5. **Differential tests** (planned): JIT vs interpreter on real ROM frames.
6. **Native backend** (planned): x64 codegen with an SNES-specific ABI/state
   (`SnesCpuState`), persistent cache in `.snc` files.
7. **Hardware model** (planned): 65C816 bus + WRAM/registers, PPU, APU
   (SPC700 + S-DSP), DMA channels, controllers, timing and SRAM persistence.
8. **Host integration** (planned): `snesgame` executable, launcher ROM
   platform selection, `ReleaseSNES/` packaging via `snes/release.*`.
9. **Compatibility evidence** (planned): headless frames, control diffs,
   audio/JIT checks and Snes9x captures per game in `docs/SNES_GAMES.md`.

## Cache identity (Phase 9 step 1, implemented)

`src/snes/cache.h` defines the SNES cache contract ahead of the JIT:

- `kSnesCacheVersion` (currently 1) — bumped whenever the SNES state layout,
  helper ABI or code generation changes (the Mega Drive's
  `kRecompilerCacheVersion` is independent).
- `kSnesCacheDirName` = `snes_cache`, `kSnesCacheExtension` = `.snc`.
- `snesCacheKey(romSha256, guestStateLayout, hostBackend)` returns
  `snes-<guestStateLayout>-<hostBackend>-v<version>-<romSha256>`, so an entry
  can never be served to another platform, another guest CPU state layout or
  another host backend — the rule from `AGENTS.md` §5/§6, satisfied before the
  first SNES block is generated.

## Embedded ROM and release packaging (implemented)

- `snes/embedded_rom.*`: same trailer shape as Mega Drive
  (`[ROM][u64 size][64-byte sha256 hex][8-byte magic]`) with the distinct
  `SNESROM1` magic; `readEmbeddedSnesRom`/`readEmbeddedSnesRomHash` never
  accept an `MDROM1` trailer and the Mega Drive reader never accepts
  `SNESROM1` (tests in both directions).
- `snes/release.*`: packages `<projectRoot>/ReleaseSNES/<ROM>.exe`
  (host + embedded SNES ROM) with the native cache under
  `ReleaseSNES/snes_cache/`, writes the release README and removes legacy
  `snes_game.ini` metadata. The future `snesgame` host links the SNES core;
  until it exists, packaging is exercised by `snestests` with a synthetic
  host binary.
