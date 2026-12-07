# Testing

## Test runner

```bat
build\Release\mdtests.exe
```

28 tests are registered. A non-zero exit status indicates failures. Tests are
self-contained and use a small in-repo framework (`tests/test_framework.h`).

## Coverage

| File | Contents |
|---|---|
| `test_rom.cpp` | Synthetic header validation; actual Shinobi III header/hash/checksum/entry |
| `test_m68k_decoder.cpp` | Instruction encodings, branch targets, EXG, MOVE to SR, MOVEM direction, line-A rejection |
| `test_m68k_interp.cpp` | Arithmetic and flags, branch, DBcc loop, shifts/bit operations, MOVEM |
| `test_m68k_jit.cpp` | JIT vs. interpreter for arithmetic, shifts, memory, branches, stack |
| `test_ir.cpp` | IR builder/optimizer and flag suppression correctness |
| `test_x64.cpp` | Emitter byte encodings and label fixups |
| `test_vdp.cpp` | VRAM auto-increment, CRAM packing, VInt/VBlank status, plane render, DMA from RAM |
| `test_z80.cpp` | Z80 arithmetic, flags, LDIR, CALL/RET/HALT |
| `test_cache.cpp` | Cache save/load, entry validation, corruption rejection |

## Differential testing

The IR interpreter is the reference for JIT tests.

- `mdtool diff <rom> <blocks>` runs the JIT and interpreter block by block from
  reset and reports the first PC/register/flag divergence.
- `mdtool blockdiff <rom> <frame>` records every block outcome for a frame in both
  engines and reports the first mismatching block.
- `mdtool diffboot <rom> <frames>` runs two complete `Machine`s (JIT vs.
  interpreter) in lockstep and compares CPU state, SR/flags and all 64 KB of work
  RAM at every frame.

These tools found and verified fixes for:

- 68000 indexed addressing `.W` sign extension
- MOVEM contiguous slot layout
- flag materialization clobbering AL
- MOVEA flag behavior
- CMP X-flag handling in the interpreter
- Z80 reset/start-at-zero behavior

Current result: no JIT/interpreter divergence through 700+ frames of Shinobi III
boot, including the decompression/sound-init phase.

## How to add a test

```cpp
#include "test_framework.h"
#include "test_util.h"

TEST(my_feature) {
    testutil::Env env;
    testutil::setCode(env.rom, 0x200, {0x4E, 0x71, 0x4E, 0x75});
    auto block = env.build();
    ir::executeBlock(env.state, block);
    EXPECT_EQ(env.state.d[0], 0u);
}
```

- Use `Env` for a ROM + bus + initial CPU state.
- Use `runProgram` for programs with branches/DBcc/RTS.
- Use `JitTest` in `test_m68k_jit.cpp` for differential JIT tests.
- New generated-code or state-layout changes require a cache version bump.

## ROM-dependent tests

`rom_shinobi_iii_present` skips with a message if the ROM is absent. The ROM is
not part of the repository. Do not add ROM data or screenshots derived from
copyrighted assets to the repository.

## Manual diagnostics

```bat
mdtool analyze "Shinobi III.bin"
mdtool disasm "Shinobi III.bin" 320 40
mdtool ir "Shinobi III.bin" 320
mdtool steps "Shinobi III.bin" 10000
mdtool interp "Shinobi III.bin" 200000
mdtool boot "Shinobi III.bin" 600 boot.ppm
mdtool diffboot "Shinobi III.bin" 700
```

## What is not tested yet

- Audio golden references (spectral or sample comparison)
- Full VDP sprite priority and window plane cases
- Exact DMA/FIFO timing
- Sanitizer runs (MSVC ASan build)
- Long-run cache growth and eviction (no eviction is implemented)
