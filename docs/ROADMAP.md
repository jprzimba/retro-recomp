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
- VDP registers, VRAM/CRAM/VSRAM, DMA, planes, window, sprites
- Interrupts, controllers
- Z80 interpreter and reset/bus behavior
- YM2612/PSG/WASAPI
- Remaining: exact VDP timing/FIFO, shadow/highlight, interlace, accurate FM,
  Z80 bus timing, I/O edge cases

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

- Shinobi III boots, initializes VDP/Z80, decompresses assets and partially uploads
  palettes
- **Blocker:** context-restore/reboot at `$00FDF2`; title screen not reached
- Next: trace the call path and compare `$FF0000` context with a trusted reference;
  verify loader instruction semantics; then validate rendering/input/audio
- No workaround or fake success is acceptable

## Phase 7 — Performance (partially addressed)

- 60 FPS presentation pacing implemented
- Headless emulation far above real time
- Profiling counters exposed
- Remaining: VDP sprite caching, flag/register allocation in JIT, audio optimization

## Phase 8 — Finalization (partial)

- Automated tests: 28 passing
- Documentation set: complete
- Release build: works
- Remaining: complete compatibility evidence, audio validation, title/gameplay
  screenshots, final performance report

## Planned next commits

1. Resolve the `$00FDF2` context-restore reboot.
2. Reach and verify the title screen, then enable input.
3. Validate palette/plane/sprite output against reference frames.
4. Validate YM2612/PSG against reference recordings.
5. Optimize VDP sprite parsing and JIT flags.
6. Add automated boot-to-title-screen integration test with a user-supplied ROM.
