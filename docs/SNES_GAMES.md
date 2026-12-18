# SNES games — validation list

**Scope:** this is the Super Nintendo platform's game list, mirroring the
evidence standard of the Mega Drive's `GAMES.md` (`AGENTS.md` §8). Every
entry states what is actually implemented and measured; "planned" means the
game has not completed the evidence standard (native pipeline run, headless
frames, control metrics, audio/JIT checks and Snes9x comparison). No SNES game
is supported today — see `docs/SNES.md`.

## Status legend

| Status | Meaning |
|---|---|
| **Planned** | ROM known to the project and still in development; container/CPU/JIT evidence may exist, but the game has no complete gameplay, audio and Snes9x evidence |
| **Validated** | Recompiled and gameplay-validated with headless frames, control diffs, audio/JIT checks and Snes9x pixel comparison |

## Games

| # | Game | ROM file | SHA-256 (raw image) | Status | Notes |
|---|---|---|---|---|---|
| 1 | Super Mario World (U) | `roms/Super Mario World (U) [!].smc` | `0838e531fe22c077528febe14cb3ff7c492f1f5fa8de354192bdff7137c27f5b` | **Planned** (in development) | Container valid (SMC strip → 512 KiB LoROM, `SUPER MARIOWORLD`, USA, 2 KiB SRAM, checksum `A0DA`, reset `$8000`). 65C816 analysis: 1368 instructions / 171 block entries / 1 indirect site (`$00:86F7`) / 0 issues. Launcher converts it to `ReleaseSNES/Super Mario World (U) [!].exe` (embedded `SNESROM1` ROM + `.snc` cache, 342 precompiled blocks; reconversion uses cache hits); the standalone host runs it at ~60 fps and reaches the title screen. 300-frame JIT vs reference interpreter differential: pixel-identical framebuffer, identical WRAM, 46,163 APU upload bytes, 55,202 non-black pixels, 0 JIT compile failures. Title-screen layout matches a Snes9x reference capture but colours/detail differ (no HDMA/colour math/windows). Audio is silent (SPC700/S-DSP not executed); no control-input or gameplay validation yet. |

## Evidence expected before an entry becomes "Validated"

For each game, once the SNES pipeline is complete, the entry must record:

1. Static analysis status (complete/incomplete, unsupported sites) and
   recompile result (blocks, native bytes).
2. First playable scene with an exact input script and same-frame
   baseline-vs-held-input control metrics (diff bbox/pixel count).
3. Exceptions/freezes/glitches inspected with SNES diagnostics.
4. Audio probe (channels, peak/RMS, dropped samples) and JIT-vs-interpreter
   equivalence (block/frame diff and interpreter capture).
5. Snes9x reference comparison (`C:\Games\Emuladores\snes9x`) with captures
   under `build/`.

Entries are added to this table (and only this table) as that evidence is
collected; `docs/COMPATIBILITY.md` and `GAMES.md` remain Mega Drive-only.
