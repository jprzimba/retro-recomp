# Mega Drive Native Recompiler Launcher

A Windows application that analyses Sega Mega Drive ROMs, translates Motorola 68000
game code into native x86-64 machine code, runs that code against a Mega Drive
hardware model, and presents the result through a native Direct3D 11 window.

**Initial target:** `Shinobi III.bin` (Japanese title: *The Super Shinobi II*).

> **ROM notice:** `Shinobi III.bin` is copyrighted. It is intentionally excluded
> from this repository. Place a legally obtained dump in the project root or select
> it in the launcher. The application never modifies the ROM file.

---

## Current status (read this first)

The project contains a real, testable recompilation pipeline and a working Windows
launcher. It is **not yet a fully compatible Shinobi III runtime**. The table below
separates what is implemented and verified from what remains.

| Area | Status | Evidence |
|---|---|---|
| ROM parsing / validation | Implemented | Unit tests; Shinobi III header, SHA-256 and checksum reported |
| 68000 decoder | Broad 68000 coverage | Decoder tests; instruction histogram for Shinobi III |
| Static control-flow analysis | Implemented | 1,664 instructions / 298 blocks discovered in the ROM |
| IR + optimizer | Implemented | IR tests, constant folding, dead-flag suppression |
| x86-64 code generation | Implemented | Byte-level emitter tests; JIT vs. interpreter differential tests |
| Native execution runtime | Implemented | Shinobi III executes 40,000+ frames natively without resetting |
| Recompilation cache | Implemented | Save/load/CRC validation test; Shinobi III cache (~64 KB static) |
| VDP (VRAM/CRAM/VSRAM/DMA/planes/sprites) | Implemented, simplified timing | VDP unit tests, isolated plane-render test, correct DMA source addressing |
| Z80 | Interpreter with broad opcode coverage | Z80 unit tests; Shinobi III sound driver starts at `$0000` |
| YM2612 / PSG / WASAPI | Functional simplified core | Builds and produces a WASAPI stream; not yet validated against the soundtrack |
| Launcher GUI | Implemented | Native dark Win32 UI, ROM selection, progress, settings, log |
| D3D11 game window | Implemented | 320×224 output, integer scaling, VSync, fullscreen toggle, FXAA, bloom, CAS, CRT |
| Shinobi III intro / title | **Rendering correctly** | Intro story screens, title screen (`SHINOBI` logo, `PRESSIONE START`, ninja) and attract gameplay match Kega Fusion 3.64. See `docs/COMPATIBILITY.md`. |
| Stable 60 FPS game presentation | Frame pacing implemented | Headless rendering runs above real time; presentation is paced to 59.92 Hz and measured at 59.8-60.0 FPS. |

No claim of full compatibility is made. The remaining compatibility work is
documented with concrete addresses and symptoms rather than hidden.

---

## Features

- Native Win32 launcher with:
  - automatic detection of `Shinobi III.bin` in the project root
  - ROM browsing (`.bin`, `.md`, `.gen`)
  - validation, size, checksum, SHA-256, reset entry display
  - staged recompilation progress and a live log viewer
  - persistent settings (resolution, fullscreen, VSync, integer scaling,
    anti-aliasing, bloom, CRT/LCD, CAS sharpening, master/music/effects volume,
    FPS counter, six-button controller, debug logging); the game window cannot
    be resized below 960x540
  - cache clearing
- Static recursive-descent analysis of 68000 code from the reset and exception vectors
- 68000 → IR → optimized IR → x86-64 machine code pipeline
- On-demand JIT for blocks discovered at runtime (computed jumps, jump tables)
- Persistent cache keyed by ROM SHA-256, validated with CRC-32 and structural checks
- Reference IR interpreter used for differential testing and diagnostics
- Mega Drive bus, VDP, DMA, controllers, interrupts, Z80 and audio model
- Direct3D 11 renderer with nearest-neighbour scaling, FXAA, bloom, CAS
  sharpening and an optional CRT/LCD filter
- WASAPI shared-mode audio output
- Keyboard and XInput controller input
- Headless developer tool (`mdtool`) and automated tests (`mdtests`)

---

## Requirements

- Windows 10 or Windows 11 (x64)
- Visual Studio 2022 or 2026 with the **Desktop development with C++** workload
- CMake 3.25 or newer
- A legally obtained Sega Mega Drive ROM (Shinobi III recommended)

No third-party runtime libraries are required. The launcher links only against
Windows system libraries (D3D11, DXGI, D3DCompiler, WASAPI, XInput, common controls).

---

## Build

From the project root:

```bat
compile.bat
```

The script locates Visual Studio through `vswhere`, configures CMake, builds
Release, and runs the tests. Other modes:

```bat
compile.bat rebuild    :: delete build/ and rebuild
compile.bat notest     :: build without running tests
```

Manual build:

```bat
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Outputs:

- `build/Release/mdlauncher.exe` — launcher and game host
- `build/Release/mdtool.exe` — analysis / diagnostics
- `build/Release/mdtests.exe` — automated tests

---

## Running

1. Place `Shinobi III.bin` in the project root (recommended), or use **Browse**.
2. Click **Recompile ROM**. The launcher validates the ROM, analyses code,
   generates native blocks, validates them and writes the cache.
3. When the status shows **Native code ready**, click **Start Game**.
4. Press `Esc` or close the game window to return to the launcher.

Cache location: `cache/<sha256>.mdc`.

### Game controls

| Mega Drive | Keyboard | Xbox controller |
|---|---|---|
| D-pad | Arrow keys | D-pad |
| A | Z | A |
| B | X | B |
| C | C | X |
| Start | Enter | Start / Back |
| Quit | Esc | — |
| Fullscreen | F11 | — |
| Screenshot (BMP) | F12 | — |
| Reset machine | F5 | — |

Screenshots are written to `screenshots/`.

---

## Architecture at a glance

```
ROM (read-only)
  │
  ├─ RomHeader / validation ──► launcher ROM information
  │
  ├─ m68k::analyzeRom ──► code map, basic blocks, coverage report
  │
  ├─ ir::buildBlock ──► ir::optimize ──► x64::generate ──► executable memory
  │                                                        (Jit + cache)
  │
  └─ Machine (60 Hz)
        ├─ 68000 state ◄── recompiled x86-64 blocks / IR interpreter
        ├─ Bus ──► RAM / ROM / IO / Z80 RAM / YM2612 / PSG / VDP
        ├─ VDP ──► per-scanline framebuffer (320×224 ARGB)
        ├─ Z80 ──► sound driver
        └─ AudioMixer ──► WASAPI ──► speakers
                       └─ D3D11 renderer ──► window
```

See `docs/ARCHITECTURE.md` for the detailed design.

---

## Project layout

```
CMakeLists.txt             Build configuration
compile.bat                One-step Windows build
src/
  common/                  ROM, hashing, paths, logging
  recompiler/m68k/         Decoder, disassembler, analysis, CPU state
  recompiler/ir/           IR, builder, interpreter, optimizer
  recompiler/x64/          x86-64 emitter and backend
  recompiler/              JIT, cache, recompilation workflow
  hardware/memory/         Mega Drive bus
  hardware/vdp/            VDP and rendering
  hardware/dma/            DMA component boundary
  hardware/controllers/    Controller protocol
  hardware/audio/          YM2612, PSG, mixer
  hardware/z80/            Z80 core
  runtime/                 Machine loop, framebuffer, input
  renderer/                Direct3D 11, WASAPI, input device
  launcher/                Win32 launcher and game host
tests/                     Automated tests (33 tests)
tools/mdtool.cpp           Headless analysis / differential diagnostics
docs/                      Technical documentation
```

---

## Testing

```bat
build\Release\mdtests.exe
```

The suite covers:

- ROM validation and the actual Shinobi III header (when the ROM is present)
- 68000 decoding, control flow, MOVEM and indexed addressing
- IR construction, optimization and flag suppression
- IR interpreter arithmetic, flags, branches, DBcc, bit operations, MOVEM
- JIT vs. IR-interpreter differential execution
- x86-64 emitter byte encodings
- VDP VRAM/CRAM access, status, plane rendering and DMA from RAM
- Z80 arithmetic, flags, LDIR, CALL/RET
- Persistent cache round-trip and corruption rejection

Developer diagnostics:

```bat
build\Release\mdtool.exe analyze
build\Release\mdtool.exe disasm "Shinobi III.bin" 320 40
build\Release\mdtool.exe steps "Shinobi III.bin" 5000
build\Release\mdtool.exe diff "Shinobi III.bin" 200000
build\Release\mdtool.exe diffboot "Shinobi III.bin" 700
build\Release\mdtool.exe boot "Shinobi III.bin" 600 screenshot.ppm
```

---

## Documentation

- [Architecture](docs/ARCHITECTURE.md)
- [Recompiler pipeline](docs/RECOMPILER.md)
- [68000 core](docs/M68K.md)
- [Z80 core](docs/Z80.md)
- [Mega Drive hardware](docs/MEGA_DRIVE_HARDWARE.md)
- [VDP](docs/VDP.md)
- [Audio](docs/AUDIO.md)
- [Native code generation](docs/NATIVE_CODE_GENERATION.md)
- [Performance](docs/PERFORMANCE.md)
- [Testing](docs/TESTING.md)
- [Compatibility report](docs/COMPATIBILITY.md)
- [Build guide](docs/BUILD.md)
- [Roadmap](docs/ROADMAP.md)
