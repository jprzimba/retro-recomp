# SNES games — validation list

**Scope:** this is the Super Nintendo platform's game list, mirroring the
evidence standard of the Mega Drive's `GAMES.md` (`AGENTS.md` §8). Every
entry states what is actually implemented and measured; "planned" means the
ROM is only known/loaded, not recompiled or gameplay-validated. No SNES game
is supported today — see `docs/SNES.md`.

## Status legend

| Status | Meaning |
|---|---|
| **Planned** | ROM known to the project; container may be validated, but no native pipeline run, no gameplay evidence |
| **Validated** | Recompiled and gameplay-validated with headless frames, control diffs, audio/JIT checks and Snes9x comparison (to be used once the pipeline exists) |

## Games

| # | Game | ROM file | SHA-256 (raw image) | Status | Notes |
|---|---|---|---|---|---|
| 1 | Super Mario World (U) | `roms/Super Mario World (U) [!].smc` | `0838e531fe22c077528febe14cb3ff7c492f1f5fa8de354192bdff7137c27f5b` | **Planned** | Container validated: 512-byte SMC copier header stripped to 512 KiB LoROM, title `SUPER MARIOWORLD`, USA, SRAM 2 KiB, checksum pair OK and computed match (`A0DA`), emulation reset `$8000` (reset stub at file offset 0 via the LoROM bank-0 mirror). 65C816 frontend evidence: the decoder/analysis reaches 1368 instructions in 171 block entries (1 indirect site at `$00:86F7`, 0 issues, COMPLETE), the reset stub disassembles cleanly (`SEI; STZ $4200; ...; XCE; REP #$38; TCD; TCS; ...`), and a 2000-instruction boot slice executes in the reference interpreter with the placeholder MMIO region. Not recompiled; no native code, no PPU/APU model, no gameplay, audio or Snes9x evidence yet. |

## Evidence expected before an entry becomes "Validated"

For each game, once the SNES pipeline exists, the entry must record:

1. Static analysis status (complete/incomplete, unsupported sites) and
   recompile result (blocks, native bytes).
2. First playable scene with an exact input script and same-frame
   baseline-vs-held-input control metrics (diff bbox/pixel count).
3. Exceptions/freezes/glitches inspected with `MD`-style diagnostics (SNES
   equivalents will use `SNES_*` variables when they exist).
4. Audio probe (channels, peak/RMS, dropped samples) and JIT-vs-interpreter
   equivalence (blockdiff/frame-diff/interpreter capture).
5. Kega-style reference comparison — for SNES, **Snes9x** at
   `C:\Games\Emuladores\snes9x` — with capture paths under `build/`.

Entries are added to this table (and only this table) as that evidence is
collected; `docs/COMPATIBILITY.md` and `GAMES.md` remain Mega Drive-only.
