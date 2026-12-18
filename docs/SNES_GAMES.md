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
| 1 | Super Mario World (U) | `roms/Super Mario World (U) [!].smc` | `0838e531fe22c077528febe14cb3ff7c492f1f5fa8de354192bdff7137c27f5b` | **Planned** (in development) | Container valid (SMC strip → 512 KiB LoROM, `SUPER MARIOWORLD`, USA, 2 KiB SRAM, checksum `A0DA`, reset `$8000`). 65C816 analysis: 1369 instructions / 172 block entries / 1 indirect site (`$00:86F7`) / 0 issues. Launcher converts it to `ReleaseSNES/Super Mario World (U) [!].exe` (embedded `SNESROM1` ROM + `.snc` cache, 342 precompiled blocks; reconversion uses cache hits); the standalone host runs it at ~60 fps and reaches the title screen. 400-frame JIT vs reference interpreter differential: pixel-identical framebuffer, identical WRAM, 11,974 stage-1 IPL upload bytes, 53,641 non-black pixels, audio peak 3,981 / RMS 429.52, 0 JIT compile failures. Title-screen rendering now matches Snes9x 1.63: the stable title frame is pixel-identical (57,344/57,344 px) and an intro iris-opening frame matches 99.85% (88 edge px differ from mid-frame CPU/HDMA write timing); 48 `snestests` pass. The overworld map (Yoshi's House) is reached headlessly with a diagnostic input script; Mario map sprites (OBJ palette 0-3) now render with raw palette colours instead of being washed out by colour math. Yoshi's Island 1 is also entered headlessly with the diagnostic input script: its large Bullet Bill/Banzai Bill object renders after fixing the OBJ tile high-bit address (the 0x100 name-select bit contributes its own 0x2000 bytes before OBSEL's gap), and PPU sprite decode was hoisted to once per frame so the host now paces at the 59.92 Hz SNES frame interval (live title bar 60.0 FPS). The SPC700 CPU and S-DSP execute the uploaded sound driver and produce active stereo music/SFX (1,200-frame headless WAV: peak 6,854, RMS 728.86, 653,375/883,274 non-zero frames, no dropped frames when drained; packaged snesgame WASAPI output started at 44.1 kHz with 0 underruns); all shared host audio options (enable, master/music/effects volumes, high-quality cubic resampler, bass boost) were measured to affect output. Audio accuracy (Gaussian interpolation, exact DSP pipelining/echo) is not yet compared against Snes9x, general HDMA/modes 2-6/mosaic remain planned, and there is no formal control-input or gameplay validation yet. |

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
