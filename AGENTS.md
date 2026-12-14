# AGENTS.md — Development Instructions

This file is mandatory reading for any AI agent or developer modifying the
project. It describes the architecture, standards, and rules that keep the
recompiler genuine and testable.

## 1. Mission

Build a real Sega Mega Drive → Windows x86-64 native recompilation system.
Shinobi III is the primary compatibility target. Native execution means
translating 68000 instructions into host machine code; an interpreter must not be
substituted for the recompiled main CPU path.

## 2. Before modifying code

1. Inspect the existing implementation and tests first.
2. Read the relevant document under `docs/`.
3. Reproduce the current behaviour with `mdtool` or `mdtests`.
4. Identify whether a change affects the generated-code ABI, cache format, or
   `M68KState` layout.
5. Make the smallest coherent change; compile and test immediately.

Do not delete or rewrite files you do not understand. The ROM is user data and
must never be modified, moved into the repository, or committed.

## 3. Build and test requirements

- Windows x64, MSVC C++20, CMake 3.25+.
- Build with `compile.bat` or:
  ```bat
  cmake --build build --config Release
  ```
- Run `build\Release\mdtests.exe` after every major change.
- A change to semantics requires a test. Prefer differential tests against the
  IR interpreter for new JIT behaviour.
- Keep the build warning-free under `/W4`. Do not silence warnings that indicate
  real bugs.
- Never commit without explicit authorization from the user.

## 4. C++ conventions

- Standard: C++20. No compiler-specific extensions except Win32 APIs.
- Namespace `md`; submodules `md::m68k`, `md::ir`, `md::x64`.
- Types: `u8/u16/u32/u64/s8/...` from `common/types.h`.
- Classes: `PascalCase`; functions/variables: `camelCase`; members end with `_`.
- Prefer `const`, `constexpr`, and `[[nodiscard]]` where meaningful.
- Do not use exceptions for emulation control flow. Use explicit status values.
- Avoid hidden allocations in hot paths. The emulation loop and rendering path
  should not allocate per frame.
- Comments must be in English and explain hardware/ABI decisions, not trivial code.

## 5. Recompiler rules

- The decoder is the single source of truth for instruction encodings.
- Never silently ignore an unsupported instruction. Either implement it, or
  report it in the analysis/coverage report and raise the correct exception at
  runtime.
- IR must stay architecture-independent. Do not leak x86 register numbers into
  the IR.
- Flags are architectural state. Any change to flag semantics must be tested for
  8/16/32-bit operands, including X, Z-on-clear rules for ADDX/SUBX/NEGX and BCD.
- Effective addresses, especially `(d8,An,Xn)` and `(d8,PC,Xn)`, must respect the
  68000 index-size bit: `.W` sign-extends the low 16 bits; `.L` uses all 32 bits.
- Postincrement/predecrement must use the correct byte/word/long increment and
  A7 byte alignment (2 bytes).
- MOVEM uses contiguous slots for set mask bits, not `bitIndex * size` offsets.
  Predecrement uses the reversed mask layout.
- JIT blocks may be entered only at valid instruction boundaries.
- The generated-code ABI is:
  - Microsoft x64 calling convention
  - `void block(M68KState*)`
  - state pointer passed in RCX and retained in R15
  - R12/R13 preserved by generated code
  - helper calls use the standard Windows x64 ABI
- Any change to the state layout, helper ABI, or code generation must bump
  `kRecompilerCacheVersion` in `src/recompiler/jit.h`.

## 6. Cache rules

- Cache entries are keyed by ROM SHA-256 and validated by version, state size,
  ROM size, entry CRC-32, and a RET structural check.
- Never execute a cache entry that fails validation.
- Cache failures must fall back to compilation, not crash.
- When changing generated code, invalidate older caches by bumping the version.

## 7. Hardware rules

- Bus accesses must mask to the 24-bit 68000 address space.
- ROM is read-only; writes are ignored.
- Work RAM is 64 KB at `0xFF0000`, mirrored through `0xE00000-0xFFFFFF`.
- Z80 RAM is 8 KB at `0x0000-0x1FFF` in Z80 space.
- The Z80 must be reset when the 68k asserts the reset line, and must start at
  `$0000` when reset is released.
- VDP DMA source region selection uses register 23. RAM-region DMA uses the low
  16 bits with the appropriate RAM base.
- Interrupts: vector 28 = HInt (level 4), vector 30 = VInt (level 6), priority
  follows the 68000 interrupt mask.
- Timing may be approximate only where documented. Do not change timing without
  updating the performance/compatibility docs.

## 8. Documentation rules

- All documentation, comments, commit messages, and reports must be in English.
- Update `docs/COMPATIBILITY.md` whenever an instruction, hardware feature, or
  known limitation changes.
- Do not claim support without implementation and evidence (test, trace, or
  measured output).
- Keep `README.md`, `AGENTS.md`, and `docs/` synchronized with code.

## 9. Performance rules

- Target 59.92 Hz presentation; do not speed up game logic to fake 60 FPS.
- Measure before optimizing. `mdtool boot` reports frames/second and
  `mdtool steps/diff` report JIT statistics.
- Do not allocate in the frame loop. Reuse buffers.
- Multithreading is allowed only with a clear benefit and correct synchronization
  (audio thread, launcher worker, game thread). The 68000 and VDP timeline must
  stay deterministic.
- VSync presentation is optional; frame pacing must be independent of the host
  refresh rate.

## 10. Current status

Shinobi III boots, initializes the VDP and Z80, loads assets, renders its intro
story screens, the title screen and attract-mode gameplay, and runs for 40,000+
frames without resetting. The earlier reboot was caused by decoder bugs, not a
game/sound-driver dependency: MOVEM had its mask and EA extension words reversed,
ADDA/SUBA/CMPA.L were decoded as ADDX/SUBX/CMPM, register-indexed bit operations
were undecodable, and ORI/ANDI/EORI to SR were not lowered to IR.

The garbled artwork was finally traced to the **IR optimizer**: its constant
tracker did not invalidate a register written by a shift/rotate, so it folded
`SUBQ #1,D2` after `LSL.W D1,D2` into `MOVE #0,D2` and destroyed the tile
decompressor's mask. Keep that invariant in mind when touching the optimizer.

The game is playable from the title screen through Round 1 (forest, lava cavern,
waterfall cavern) to the Round 1 boss. Three late defects were found by replaying
a human-recorded input movie (`Release\input_movie.bin`, `mdtool MD_MOVIE=`):

- **JIT `MOVEM.L (An)+` with An inside the mask** added the post-increment to the
  value loaded from memory instead of using the incremented base, which walked
  `A7` to `$00000030`. The following `RTS` read `$00000320` and jumped to the boot
  code, so attacking the Round 1 boss blanked the screen. The interpreter was
  already correct; the x64 generator is now fixed and `kRecompilerCacheVersion`
  was bumped. Differential JIT/interpreter tests guard it.
- **Palette-3 colours `3Eh`/`3Fh`** were treated as shadow/highlight operators even
  with S/TE disabled, which erased the stage-end `GO` marker and hit effects.
- **VDP status register** did not return the hardwired d13/d12/d10 bits or the
  FIFO-empty flag, so code polling "VDP ready" could spin forever with the display
  blanked.

Five more titles are validated to their first stage/area against Kega Fusion
3.64 captures: Contra Hard Corps (Stage 1; a self-modifying RAM HInt handler
required content-keyed JIT block variants, defect 40), Gunstar Heroes (Stage 1),
and Phantasy Star II/III/IV (first town/interiors), which needed real
battery-backed SRAM decoded from the ROM header with `.srm` persistence
(defect 39). Two Phantasy Star III text defects remain open (font space tile
and legend-scroll smear; see `docs/COMPATIBILITY.md`).

The Mortal Kombat trilogy is validated to its first fight (MK1's
GAME OVER→title return derails after the post-game-over RAM clear — known
issue). MK1/MKII needed odd-byte VDP port lanes in the bus (defect 41):
byte accesses to `$C00005` and friends returned zero, hanging their
VBlank-wait loops at boot.

Revenge of Shinobi (Stage 1), Shining Force I/II (town control; SRAM
verified end-to-end in II), and Street Fighter II Turbo (first fight) are
validated; SFII' CE and Super Street Fighter II boot to their
menus/title logo but derail in the Super-engine scene-load dispatcher
before the first fight (known issues). Super Street Fighter II's 5 MiB
image needed cartridge bankswitching in the bus (defect 42), the pad
needed its 6-button third phase (defect 43), and exception logging is
rate-limited after a fault-storm log flood (defect 44).

The misc batch (16 Ton, 16-Bit Rhythm Land, 6-Pak, 688 Attack Sub,
777 Casino) is validated to first gameplay/town/stations: 16 Ton
needed a serial EEPROM model in the bus (defect 45, microwire port
at `$200001`), and Rhythm Land needed even IO lanes to read zero
(defect 46) so its boot stub takes the handler-install path.
16 Ton's help pages also rolled on their own in the hosted build,
and 6-Pak's Sonic trembled in place at walking pace: the 6-button
pad TH counter never timed out (defect 47), so every third poll
reached the third phase and read as phantom Up+Down.

The next batch (Disney's Aladdin Final Cut hack dump, Alex Kidd in
the Enchanted Castle, Alien 3, Castlevania: Bloodlines, Side
Pocket) is validated to first stage/fight/table headlessly and
against Fusion captures with no new defects found; Aladdin is a
4 MiB hacked dump keyed by its own SHA-256.

Caesar's Palace then exposed a decoder ordering bug (defect 48):
TAS was shadowed by the CLR/NEG/NOT/TST catch-all, so its
unconditional early-init `TAS.B (A0)` raised vector 4 into a
permanent black reboot loop; the TAS check now runs first (cache
version 16). The eight games after that (original Aladdin,
Caesar's Palace, Cal Ripken Jr. Baseball, Caliber .50,
California Games, Cannon Fodder, Captain America and the
Avengers, Captain Planet) are validated to first stage/table
headlessly and against Fusion captures.

The following batch (V.R. Troopers, Warrior of Rome II, Wiz 'n'
Liz, Wonder Boy VI: Monster World IV, World Cup Soccer, World
Series Baseball '96, WWF Super WrestleMania, Ys III, Zool and
Zoop) is validated to first stage/fight/table headlessly and
against Fusion captures. Line-A/Line-F exceptions are now
implemented (defect 49), and self-loop blocks build
single-instruction-stepped so interrupts can land between their
instructions (defect 50, V.R. Troopers' SEGA-logo wait).

The sixteen-game batch (NHLPA Hockey '93, Ninja Burai Densetsu,
Populous II, Power Monger, RBI Baseball '95, RBI Baseball 3,
Spider-Man and Venom: Maximum Carnage, MLBPA Sports Talk
Baseball, Super Thunder Blade, Sylvester & Tweety in Cagey
Capers, ToeJam & Earl II, Toy Story, Uncharted Waters: New
Horizons, Vixen 357, X-Men 2: Clone Wars and X-Men) is validated
headlessly to first stage/fight/table/map for fourteen titles.
RBI Baseball '95 is a genuine SEGA 32X ROM and stays unsupported
(it fails its `MARS` check and jumps outside ROM/RAM). Vixen 357
boots to its title menu but loops the opening attract after
Beginning instead of reaching Scene 1 (known issue, unregistered).
Three defects were fixed (cache version 18): 68020 index scaling
was wrongly applied to 68000 effective addresses (defect 51,
X-Men 2 froze at boot), the Z80 interrupt was coupled to 68k
VInt acceptance so masked sound waits deadlocked (defect 52,
Uncharted Waters), and the IR optimizer's constant tracker
crossed mid-block loop heads (defect 53, Power Monger name
entry). Maximum Carnage needs the 3-button pad (6-button mode
breaks its title script).

The December batch (Aerobiz Supersonic, Art of Fighting, Bill
Walsh College Football 96, Crue Ball, Nakajima Satoru F1 Grand
Prix, Jelly Boy, Math Blaster: Episode One, Nakajima S.K. F1
Super License, Pacific Theater of Operations, Rent A Hero) is
validated headlessly to first stage/fight/table/map/activity
for the games that reach controllable play. Two emulator
defects were fixed: the USP/SSP stack-pointer swap on mode
changes (defect 54, cache version 19 — the Nakajima F1 games'
user-mode TRAP #0 task scheduler derailed at boot), and the
sprite renderer excluding tables at `$FC00` (defect 55 — Art
of Fighting's fighters were invisible). Bill Walsh stalls in
its gameplay-load DMA queue before kickoff (known issue).

The next six dumps (A Ressha de Gyoukou MD, Castle of Illusion,
Dragon's Revenge, From TV Animation Slam Dunk, Nakajima S.K.
F1 Grand Prix, Nakajima S.K. F1 Hero MD) are validated to first
level/fight/table/map/activity/race for the five new registrations.
The F1 Grand Prix file is the same dump as the previously
registered Nakajima Satoru F1 Grand Prix; re-investigation there
solved its open issue — the race is player-controlled once the
accelerator (A, default scheme) is held and a fresh shift-up tap
is given after the start lights go out. Slam Dunk needed a
per-game Japan version-register override (defect 56: its
non-standard region string `"1"` mapped to USA and tripped the
game's NTSC-only halt).

Remaining work is compatibility evidence for the later rounds, audio timbre
accuracy (the `$28` key-on channel field, the hardware envelope-generator rate
tables, the algorithm topologies, operator feedback and the timer rate were all
fixed and the band balance now matches a Kega Fusion capture within ~1 dB up to
9 kHz, but LFO, SSG-EG and native-rate decimation are still missing), and
optional visual accuracy features (interlace, exact FIFO timing). Do not paper
over issues by skipping code, faking success, or hard-coding game state. See
`docs/COMPATIBILITY.md`.
