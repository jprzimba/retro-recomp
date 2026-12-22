# PSX architecture (experimental)

The PlayStation platform is implemented as a separate static library
`psxcore`; it is additive and does not change the Mega Drive or SNES cores,
caches or release layouts. This document describes the implemented baseline and
its boundaries. See `docs/PSX.md` for status, evidence and limitations.

## Directory map

```
src/core/psx/
  disc.*            CD image container + ISO9660/SYSTEM.CNF/PS-X EXE parser
  embedded_rom.*    PSXCD100/PSXCD200 release trailers (single-track raw disc
                    or multi-track CUE archive + size + SHA + magic)
  release.*         ReleasePSX layout, initial cache, README packaging
  machine.*         PsxMachine: owns bus/CPU/GPU/SPU/DMA/timers/CD-ROM/pads/JIT
  save_state.cpp    PSX save-state container (RRPSST01, CRC-32, disc SHA-256)
  settings.h        CPU runtime settings + PsxSettings host settings
  input.h           PlayStation actions (16), bindings and settings.ini keys
  psx_types.h       core scalar aliases (u8/u16/u32, fs, buffer)
  cpu/
    cpu.*           MIPS R3000A reference interpreter and state
    instruction.*   decoder/disassembler
    gte.*           Geometry Transformation Engine register/command subset
    interrupt.*     I_STAT/I_MASK and COP0 interrupt signalling
  recompiler/
    jit.*           baseline native x64 MIPS blocks + .psxc persistent cache
  hardware/
    bus.* map.h     address map ($00000000 RAM, $1F801xxx IO, $1FC00000 BIOS)
    ram.* range.*   RAM/scratchpad/bios memory helpers
    bios.*          512 KiB BIOS loader ($1FC00000)
    dma.*           seven DMA channels (GPU linked list, CD-ROM, SPU, OTC,
                    MDEC request slices, DICR gating)
    mdec.*          MDEC command/quant/scale, RLE, IDCT and output FIFOs
    gpu/            GP0/GP1 register parser, software rasterizer, BGR555 VRAM
    io/             timers, joypad/digital controller, memory card (128 KiB
                    raw image + serial Read/Write/Get ID protocol), CD-ROM drive/disk
    spu/            experimental ADPCM SPU baseline and register bank
  util/             bit helpers, file loader, log compatibility macros
src/psxgame/main.cpp standalone host (embedded disc, BIOS discovery, Extras, WASAPI)
tools/psxprobe.cpp    headless BIOS/disc runner + BMP and audio RMS probe
resources/psxgame.rc  standalone icon resource
```

## Boot path

1. Launcher identifies a PSX image from content (ISO9660 PVD system id
   `PLAYSTATION` at standard 2048/2352 offsets, `PS-X EXE`, or CUE with CD data
   track) before any `.bin` extension fallback.
2. `PsxDisc` parses PVD/root directory/`SYSTEM.CNF`/boot executable, records
   `SCUS_949.00` entry `$8003E018`, and hashes the raw image with streaming
   SHA-256.
3. `psxgame` reads the embedded `PSXCD100`/`PSXCD200` disc (restoring the
   multi-track CUE table for `CdromDisk` when present), finds a 512 KiB user BIOS and
   initializes `PsxMachine` from the BIOS + embedded disc bytes.
4. CPU starts at `$BFC00000`; BIOS loads the game via CD-ROM register commands
   and DMA/CPU reads into 2 MiB RAM; the game executes natively through
   `PsxJit` blocks or the reference interpreter (`setUseJit(false)` for
   differential tests).
5. Each frame executes 300-cycle system quanta: 300 CPU cycles (150
   instruction slots at two cycles/instruction), DMA/CD-ROM/timers/joypad/SPU
   stepping and GPU VBlank generation. `PsxMachine::renderFrame` converts the
   GPU display area from BGR555 VRAM (or packed 24-bit VRAM when GPUSTAT.21 is
   set) to RGBA8888 for the shared renderer;
   `psxgame` scales native 256/320/512/640-wide output into an active 320x224
   stage, cropping the 240-line (8 rows top/bottom) or 480-line (16 rows
   top/bottom + every second row) overscan so both Classic D3D11 and
   Enhanced/RTX D3D12 present without black overscan bars.

## Cache and formats

- Cache directory: `psx_cache/`; extension `.psxc`; key:
  `psx-mips-r3000a-v1-x64-v<version>-<disc sha256>`.
- Cache validation: magic `PSXJ`, version `kPsxCacheVersion`, state-layout
  string CRC, host-backend CRC, disc size, disc SHA-256, entry CRC-32, and
  trailing `ret` (0xC3). Bad entries/caches fall back to compiling on demand.
- Generated block ABI: Windows x64, `void block(Cpu*, void* helper, u32 budget)`;
  `RCX` = CPU pointer retained in `R15`, `RDX` = helper address retained in
  `R14`, `R8D` = instruction budget in `R12D`. Cached bytes contain no absolute
  helper or state addresses so they are position-independent.
- Self-modifying RAM: every cached block retains its source instruction words
  plus the 64-byte RAM page write epochs seen at compilation. `find()` compares
  epochs and only re-reads source words when a backing page was written,
  rejecting/recompiling changed code instead of running stale native blocks.
- Embedded release: `PSXCD100` (raw single-track disc bytes) or `PSXCD200`
  (track manifest + all CUE track files) followed by a `u64` LE payload size +
  64-byte SHA-256 hex + 8-byte magic. Multi-track releases retain data and audio
  track offsets/pregaps in one executable. Other platform trailers (`MDROM1`,
  `SNESROM1`) are deliberately rejected.
- Release folder: `ReleasePSX/<disc stem>.exe`, `ReleasePSX/psx_cache/*.psxc`,
  `settings.ini`, optional `nvngx_dlss.dll`, `README.txt`. The BIOS is not
  embedded and must be supplied by the user.
- Persistent PSX data: memory cards 1/2 are raw 128 KiB images
  `<game exe dir>/memory_card_1.mcd` and `memory_card_2.mcd` (created blank and
  preformatted with the MC header/free directory on first launch; written
  atomically after guest writes). Paths are anchored to the executable folder
  rather than the current working/project directory, so moving the executable
  or its folder keeps the cards and saves with the game. Save states use the
  `RRPSST01` container (version, payload size, CRC-32, 64-byte disc SHA-256) at
  `<game exe dir>/saves/<game>_slot1..8.state` and serialize CPU/GTE, RAM,
  scratchpad, expansion RAM, GPU VRAM/registers, MDEC, SPU RAM/voices/audio
  queues, CD-ROM drive/FIFO state, DMA channels, timers, interrupts, joypad
  and both memory card images/protocol state; loading resets the native JIT
  block cache so restored RAM cannot run stale blocks.

## Graphics, audio and host integration

- `PsxMachine::renderFrame` exposes the software GPU framebuffer; `psxgame`
  supplies a flat 2D `SceneMetadata` layer per pixel and uses the shared
  `GameRenderer` profiles (Classic D3D11, Enhanced D3D12 relighting, RTX DXR,
  optional DLSS), so presentation/settings parity is maintained while GPU
  depth/object reconstruction remains future work.
- `Spu` renders experimental ADPCM voices and mixed CD-DA/XA-ADPCM input
  (AVOLL/AVOLR, ATTR bit 0) into 44.1 kHz stereo frames; the machine drains them
  into the shared `AudioMixer` consumed by `WasapiAudio`.
- Keyboard/Xbox/PlayStation bindings are stored under `psxKey*`,
  `psxPadXbox*`, `psxPadSony*` (with `psxP2*` variants) and edited by the
  launcher Settings Controls tab and in-game F2 Extras dialog. Xbox virtual bits
  `0x0400`/`0x0800` represent LT/RT for actions such as L2/R2; PlayStation HID
  reports expose all 16 digital buttons including L3/R3/Share/Options.

## Tests

`psxtests` (target `psxtests`, run by `compile.bat` and CTest; 58 tests)
covers disc parsing, JIT/interpreter differential execution, RAM code
recompilation, cache round-trip, GPU textured-Gouraud/mask-bit behaviour,
TPage ABR blending, GTE `OP`/division saturation flags, cyclic DMA linked-list
termination and 24-bit packed display scanout, SPU key-on/silence and register/DMA/ADSR
regressions plus CD input mixing/I2SA gating, MDEC mono/24-bit decode with scale-table transpose, DMA
request-mode MDECin/MDECout slices, DICR channel/master flag gating, CD-ROM
seek-delay/queued-response staging, Getparam/GetlocL/GetlocP, XA-ADPCM
decode/resample/filter and CD-DA Play decoding, multi-track CUE/`PSXCD200` track mapping, `PSXCD100`/`PSXCD200` trailers and `ReleasePSX`
packaging, disc/embed progress callbacks, settings/controller round-trip,
cache keying, memory-card formatting/Read/Write/Get ID protocol, joypad
slot-1/slot-2 routing, `.mcd` file round-trip/wrong-size rejection, and PSX
save-state memory round-trip/continuation, file persistence, CRC/truncation
and wrong-disc rejection.
Platform identification tests live in `retrotests`.
