# Roadmap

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

- Automated tests: 54 passing
- Documentation set: complete
- Release build: works (self-contained `Release\` folder with the ROM embedded)
- Remaining: complete compatibility evidence across all rounds, audio validation,
  reference screenshots, final performance report

## Planned next commits

1. Scripted traversal of the remaining rounds (or replay of human-recorded input
   movies) to validate bosses, scrolling and the round-clear flow.
2. Validate YM2612/PSG against reference recordings.
3. Optimize VDP sprite parsing and JIT flags.
4. Add an automated boot-to-title-screen integration test with a user-supplied ROM.
5. Implement interlace and the remaining visual accuracy features.
