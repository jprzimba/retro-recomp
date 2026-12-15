# Roadmap

**Vision.** Retro Recomp is a multi-platform retro recompiler for PC: take a
legally obtained ROM for a retro platform, translate its guest CPU code into
native host machine code, run it on a model of the original hardware, and
present it through the native launcher/window — repeating that for more
retro platforms over time.

**Where that stands today.** Exactly one platform is implemented: the Sega
Mega Drive (68000 → IR → Windows x86-64), built and validated game by game
(see `COMPATIBILITY.md` and `GAMES.md`). Phases 1–8 below are that first
platform's history and remaining Mega Drive work. No other retro platform
has a decoder, JIT path, or hardware model yet; Phase 9 is the
platform-expansion programme, and nothing in it is supported until its own
evidence exists.

## Phase 9 — Additional retro platforms (planned, not started)

This is the project's forward goal, recorded here as intent — not as
support. A platform enters the "supported" column only after completing
every step below on real ROMs, with the same evidence standard the Mega
Drive pipeline was held to (`AGENTS.md` §1, §5, §8).

1. **Define the platform boundary.** Generalise what is Mega Drive-shaped
   today without breaking its evidence: ROM format/identification per
   platform, a guest-frontend interface (decoder/disassembler/analysis/
   state), cache keying by platform + guest state + host backend (in
   addition to ROM SHA-256), per-platform machine/hardware composition,
   and launcher ROM/platform selection. (The executables/library were
   already renamed from the legacy `md*` names to `retro*`; the `.mdc`
   cache extension, `MDROM1` trailer, and `MD_*` diagnostic variables stay
   as compatibility identifiers — see `BUILD.md`.)
2. **Choose the next platform by criteria, recorded here when chosen:**
   documented guest CPU and hardware; legally obtainable test ROMs and a
   reference emulator/captures for comparison; deterministic testability
   (decoder tests, interpreter, differential JIT testing); and a hardware
   model scope that fits the existing host services (D3D11/WASAPI/input/
   launcher). Until a platform is chosen and started, this roadmap names
   none as upcoming.
3. **Bring the platform through the Mega Drive pattern, in order:**
   ROM validation → guest decoder/disassembler → static analysis → IR
   lowering → reference interpreter → differential tests → native backend
   integration (JIT + persistent cache, cache-version rules honoured) →
   hardware model (bus, video, audio, input, timing, persistence) →
   launcher/host integration → compatibility evidence.
4. **Document per platform:** its own hardware and CPU documents under
   `docs/`, its own labelled compatibility/games evidence, and updates to
   `README.md`/`AGENTS.md` platform tables. Platform documents for the
   Mega Drive are never silently re-scoped to the new platform.
5. **Repeat** for each further platform. Host-backend additions (beyond
   Windows x86-64) follow the same rule: a new backend is planned until it
   passes the differential tests on real ROMs.

## Mega Drive platform (first platform) — Phases 1–8

The phases below describe the Sega Mega Drive implementation only.

## Phase 1 — Foundation (complete)

- Project structure, CMake, build script
- ROM inspection and header parsing
- Initial architecture documentation
- Launcher skeleton

## Phase 2 — ROM Analysis (complete for static subset)

- Header validation
- 68000 decoder and disassembler
- Recursive control-flow analysis
- Instruction coverage report
- Static limitation: computed jumps require runtime discovery

## Phase 3 — Recompiler (complete, iterating)

- IR, builder, optimizer
- x86-64 emitter and backend
- Native runtime and dispatcher
- Differential JIT/interpreter tests
- Persistent cache with validation
- Known work: performance-oriented register/flag allocation, RAM fast paths

## Phase 4 — Hardware (substantial, not complete)

- Bus, work RAM, bank registers
- VDP registers, VRAM/CRAM/VSRAM, DMA, planes, window, sprites, shadow/highlight
- Interrupts, controllers
- Z80 interpreter and reset/bus behavior
- YM2612/PSG/WASAPI
- Remaining: exact VDP timing/FIFO, interlace, accurate FM, Z80 bus timing,
  I/O edge cases

## Launcher GUI

- Native dark Win32 launcher and matching dark settings dialog
- ROM browse/validation/info
- Staged recompilation + progress + log
- Settings persistence (including region-sensitive hardware behaviour documented
  in `COMPATIBILITY.md`)
- Cache clear
- D3D11 game window, integer scaling, VSync, window modes
- WASAPI audio and XInput

## Phase 6 — Compatibility (in progress)

- Shinobi III boots, initializes the VDP/Z80, decompresses assets and renders the
  intro story, title screen and attract-mode gameplay; it runs for 40,000+ frames
  without resetting.
- The title/OPTIONS screens, the Round 1-1 forest, the lava cavern, the Round 1-2
  waterfall cavern and the Round 1 boss are playable with keyboard/controller.
- Fixed: the Round 1 boss black screen caused by a JIT `MOVEM.L (An)+` defect that
  corrupted the stack pointer and jumped to the boot code
  (`docs/COMPATIBILITY.md`, defect 13).
- Next: scripted/bot traversal of the remaining rounds, audio validation against a
  reference recording, interlace and optional visual accuracy features.

## Phase 7 — Performance (partially addressed)

- 60 FPS presentation pacing implemented
- Headless emulation far above real time
- Profiling counters exposed
- Remaining: VDP sprite caching, flag/register allocation in JIT, audio optimization

## Phase 8 — Finalization (partial)

- Automated tests: passing (see `TESTING.md` for the suite and how to run it)
- Documentation set: complete for the Mega Drive platform; per-platform
  documents are added as future platforms land (Phase 9)
- Release build: works (self-contained `Release\` folder with the ROM embedded)
- Remaining: complete compatibility evidence across all rounds, audio validation,
  reference screenshots, final performance report

## Planned next commits

Mega Drive platform:

1. Scripted traversal of the remaining rounds (or replay of human-recorded input
   movies) to validate bosses, scrolling and the round-clear flow.
2. Validate YM2612/PSG against reference recordings.
3. Optimize VDP sprite parsing and JIT flags.
4. Add an automated boot-to-title-screen integration test with a user-supplied ROM.
5. Implement interlace and the remaining visual accuracy features.

Multi-platform expansion (Phase 9):

6. Define and implement the per-platform boundary (ROM identification,
   guest-frontend and cache-keying interfaces, machine composition,
   launcher platform selection) with the Mega Drive pipeline as the first
   instance — no behaviour change for existing Mega Drive games/caches
   beyond what a deliberate cache-version bump documents.
7. Select the next platform against the Phase 9 criteria and record the
   decision (and rejected alternatives) in this roadmap.
8. Implement that platform end to end per Phase 9 step 3, with its own
   documents and compatibility evidence, before claiming any support.
