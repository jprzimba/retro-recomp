# PlayStation (PSX) core — experimental, unsupported

This document describes the **experimental** PlayStation 1 platform core in
Retro Recomp. It is a separate `psxcore` library under `src/core/psx/` with its
own multi-track disc container, `PSXCD100`/`PSXCD200` embedded-release trailers, `.psxc` persistent
cache, host (`psxgame`) and release folder (`ReleasePSX/`). It does **not**
share Mega Drive or SNES ROM/cache/state formats or claim any compatibility
level beyond the evidence listed below.

> Status: **experimental / planned / unsupported**. No PS1 title has completed
> the compatibility-evidence standard in `AGENTS.md` §8. The core boots the
> Crash Bandicoot (USA, SCUS-94900) image through a real PS1 BIOS, loads the
> boot executable from ISO9660/CD, renders the intro logo sequence and plays
> continuous BIOS and Crash intro/attract SPU music and effects, but it has not
> yet been validated through interactive gameplay and several hardware blocks
> remain incomplete. The platform is not described as supported.

## Implemented in the experimental baseline

- **Disc identification and container** (`src/core/psx/disc.*`,
  `src/common/platform_id.*`): content probe for ISO9660 primary volume
  descriptors declaring `PLAYSTATION` at raw MODE2/2352 (+24), ISO9660/2048 and
  raw MODE1/2352 (+16) positions, plus `PS-X EXE` headers and CUE sheets with a
  CD data track. PSX detection runs **before** the `.bin` extension fallback so
  a PlayStation `.bin` is never routed to the Mega Drive pipeline. The container
  parses the PVD, root directory, `SYSTEM.CNF`, boot executable LBA/size and
  PS-X EXE header (entry PC, GP, load address, text size, stack), and computes a
  streaming SHA-256 of the disc image.
- **CPU and GTE** (`src/core/psx/cpu/`): MIPS R3000A interpreter with delay
  slots, load delays, COP0 exceptions/interrupts, GTE register/command subset
  and branch delay-slot/EPC handling.
- **Native x64 JIT and cache** (`src/core/psx/recompiler/`): baseline native
  x64 blocks with Windows x64 ABI, executable instruction budget, PC/branch
  sequencing and helper calls for per-instruction MIPS semantics (same baseline
  model as the SNES 65C816 JIT). Blocks revalidate source words so
  self-modifying RAM code is recompiled; cache files (`psx_cache/*.psxc`) carry
  magic, cache version, CPU-state-layout hash, host-backend hash, disc size,
  disc SHA-256, entry CRC-32 and trailing `RET` validation.
- **Hardware model** (`src/core/psx/hardware/`): 2 MiB RAM, 1 KiB scratchpad,
  512 KiB BIOS at `$1FC00000`, expansion memory, DMA channels (GPU linked list,
  CD-ROM, SPU, OTC, and MDEC input/output request-mode slices with DICR
  channel/master flag gating, with a revisit guard on cyclic GPU linked lists),
  three timers, interrupt controller, digital joypad, two serial memory-card
  slots (`memory_card.*`: Sony address/Read/Write/Get ID protocol, 128-byte
  sector checksums, Good/Bad memory-end byte and a preformatted blank 128 KiB
  card image; controller ports 1/2 selected by `JOY_CTRL` bit 13), GPU command parser and
  software triangle/rectangle rasterizer into
  VRAM (BGR555) with 15-bit and 24-bit packed display scanout, CD-ROM drive
  with ISO sectors/DMA reads, seek completion timing, queued-read response
  staging, multi-track CUE track tables (data + CD-DA audio tracks), CD-DA
  Play/track decoding and XA-ADPCM sector streaming (Setfilter/Setmode/Getparam/
  GetlocL/GetlocP/Play track selection, ATV0-3 volume matrix and ADPCTL mute),
  an MDEC baseline (`mdec.*`: command/quant/scale registers, input and
  output FIFOs, status/DREQ lines, RLE + two-pass IDCT, 4/8-bit mono and
  15/24-bit color output packing) and an experimental SPU baseline (24 ADPCM
  voices, CPU FIFO and DMA4 SPU RAM uploads/readback, independent KON/KOFF
  halves, hardware-rate ADSR and linear/exponential volume sweeps, direct
  signed 16-bit volume scaling, 4-point Gaussian pitch interpolation,
  loop-start/end/repeat flags, live ENDX/ENVX/STATX and current volume
  readback, block-address SPU IRQ, CD-DA/XA-ADPCM input mixing through
  AVOLL/AVOLR and ATTR bit 0, 44.1 kHz stereo mixing into the shared
  `AudioMixer`).
- **Host integration**: `psxgame` reads the embedded `PSXCD100` (raw single-track) or `PSXCD200` (multi-track archive) disc, discovers
  a user-supplied 512 KiB BIOS (`biosPath` in `settings.ini`, `PSX_BIOS`,
  `bios/SCPH1001.BIN`/`scph7502.bin` next to the executable/project root),
  loads/saves the `.psxc` cache, runs `--headless N` smoke mode, presents
  through `GameRenderer` (Classic/Enhanced/RTX/DLSS profiles; flat 2D
  `SceneMetadata`), outputs through WASAPI, and opens the F2 Extras dialog with
  Video/Audio and PlayStation Controls pages. Memory cards 1/2 persist as raw
  128 KiB images `memory_card_1.mcd`/`memory_card_2.mcd` next to the game
  executable (blank preformatted cards created on first launch, guest writes
  saved atomically; the cards follow the executable when folders move); PS1
  save states use 8 slots in `saves/<game>_slot1.state` ...
  `_slot8.state` next to the game executable (F8 save, F9 load, F6/F7
  slot; current slot in the title bar). The `RRPSST01` state container
  (`src/core/psx/save_state.cpp`) stores CPU/GTE, RAM, scratchpad, expansion
  RAM, GPU VRAM/registers, MDEC, SPU RAM/voices/audio queues, CD-ROM drive
  state, DMA, timers, interrupts, joypad and both memory cards, with version,
  CRC-32 and disc SHA-256 validation; loading resets the JIT block cache.
- **Launcher**: identifies PS1 content, displays disc info, streams PSX
  hashing/ISO9660 loading on a worker thread with live percentage progress,
  validates discs on Recompile, initializes `psx_cache/`, packages
  `ReleasePSX/<disc stem>.exe` with the embedded `PSXCD100`/`PSXCD200` trailer
  (all CUE tracks included) and cache on the conversion worker (byte-level
  progress updates keep the UI responsive), and starts `psxgame.exe`.
  Selecting multi-track BIN files that belong to a sibling CUE collapses them
  to that one CUE entry, so a data track plus audio tracks produces a single
  executable instead of one executable per track.
- **Controller bindings**: separate `psxKey*`/`psxPad*` keys and 16 PlayStation
  actions (D-Pad, Triangle/Circle/Cross/Square, L1/L2/R1/R2, L3/R3, Start,
  Select) with keyboard, Xbox (including virtual LT/RT trigger bits) and
  PlayStation controller bindings, editable from launcher Settings and the
  in-game Extras dialog. Only Player 1 is wired into the current joypad model.

## BIOS requirement

The PS1 BIOS is copyrighted and is **not** included in Retro Recomp. Users must
supply a legal 512 KiB image (for example `SCPH1001.BIN`). The host looks for it
in this order:

1. `biosPath` from `settings.ini` (absolute, or relative to the game executable),
2. the `PSX_BIOS` environment variable,
3. `bios/` next to the executable, its parent, the project root, or the
   current directory (`SCPH1001.BIN`, `scph1001.bin`, `SCPH7502.BIN`,
   `scph7502.bin`, `SCPH5501.BIN`, `OPENBIOS.BIN`).

The BIOS file is never copied into a release build or committed. The provided
ePSXe installation (`C:\Games\Emuladores\PSX`) was used only as an external
local validation dependency; no ePSXe path is hard-coded in the core or host.
At least one public OpenBIOS image was tried during development but did not
reach the game screen with the current baseline; real BIOS boot is the
validated path.

## Evidence collected so far

Commands used locally (BIOS path supplied by the user; ROM images are not
committed):

```bat
build\Release\psxprobe.exe <SCPH1001.BIN> "roms\Crash Bandicoot.bin" 600 out.bmp
build\Release\psxprobe.exe <SCPH1001.BIN> "roms\Crash Bandicoot.bin" 2400 out.bmp
build\Release\psxprobe.exe <SCPH1001.BIN> "roms\Jackie Chan Stuntmaster.bin" 4000 out.bmp
build\Release\psxtests.exe
```

- Crash Bandicoot raw image: 632,083,536 bytes, MODE2/2352, PVD system id
  `PLAYSTATION`, volume `SCUS-94900`, `SYSTEM.CNF` boot
  `cdrom:\SCUS_949.00;1`, executable entry `$8003E018` at `$80010000`.
- `psxprobe` with `SCPH1001.BIN` boots the BIOS and reaches the Sony /
  PlayStation logo sequence with 0 JIT compile failures. The BIOS logo runs in
  640x480 interlaced video; fixing `get_resolution` to report the 480-line
  vertical mode (instead of cropping it to 240) shows the complete Sony
  Computer Entertainment logo centered on both axes as expected. Latest
  600-frame headless probe: `res=640x240` for the PS-logo phase,
  `audio frames=441000 generated=441000 rms=4071.22 peak=26484`, zero
  clipped samples; after the 50,236-sample initial boot silence the BIOS
  intro has no zero-run gaps. Before the SPU fixes the same probe reported
  `rms=2673.22 peak=20948` with a 109,637-sample (2.49 s) drop-out inside the
  intro.
- 4000-frame headless probe (BIOS intro through Crash intro/attract):
  `audio frames=2940000 generated=2940000 rms=2830.84 peak=26484`, zero
  clipped samples, no sample-to-sample jump above 11,310. BIOS audio spans
  frames 68-725, the disc load gap is frames 726-952, and Crash audio spans
  frames 953-3995 (2,238,844 samples, `rms=2684.42 peak=23403`, maximum zero
  run 341 samples; frames 1704-4000 have `rms=2775.13 peak=23403`, maximum
  zero run 7 samples). Disc inspection found no XA-ADPCM sectors in this
  Crash image; its music/SFX are uploaded to SPU RAM via DMA4 channel 4 and
  CPU FIFO writes and played back by the 24 voices.
- `psxgame` Classic window smoke test: opens and runs a full intro sequence
  at ~59.8-60.6 FPS (`320x240 -> 1280x720 Classic`), with full 240-line
  output (no vertical crop) via the dynamic D3D11 source texture.
- `psxtests`: 58 tests covering synthetic ISO9660 disc parsing, JIT vs
  interpreter differential execution, self-modifying RAM recompilation, cache
  round-trip, `PSXCD100` trailer round-trip, settings/bios binding round-trip,
  `ReleasePSX` packaging, disc/embed progress callbacks, cache key versioning,
  GPU textured-Gouraud/mask-bit/line regressions, 19 SPU audio regressions
  (key-on/silence, mute gating, DMA4 4-byte upload/readback addressing, 32-bit
  FIFO writes not corrupting control, independent KON0/KON1 halves, one-shot
  End+Mute with ENDX/ENDX-clear, loop repeat, ADSR2 release rate, sustain-level
  decay, live STATX/ENVX/volume readback, negative direct-volume phase
  inversion, CD input mixing/AVOL/I2SA gating, SPU disable key-off/key-on
  gating, 16-byte ADPCM start-address alignment and RAM wrap, stereo-aligned
  pending-queue trimming, volume-sweep stepping/negative phase and
  pre-main-volume mixing saturation), delayed CD-ROM command completion IRQ,
  staged ReadTOC INT3/INT2 responses and Test 04/05 SCEx counters, plus MDEC
  mono/24-bit decode and scale-table transpose, DMA request-mode
  MDECin/MDECout slices, DICR channel/master flag gating, CD-ROM
  seek-delay/queued-response staging, Getparam/Setfilter/GetlocL/GetlocP
  responses, XA-ADPCM stereo decoding/resampling and filter-skip behavior,
  raw CD-DA Play track decoding, 24-bit packed display scanout, per-polygon
  TPage ABR semi-transparency, GTE OP and division saturation flags, cyclic
  GPU DMA linked-list termination, multi-track CUE parsing/start-LBA/read
  mapping, VRAM transfer coordinate wrapping, digital-pad held/short-tap
  polling behavior, `PSXCD200` multi-track release embedding/external read
  regressions, memory-card formatted layout, Read/Write/Get ID protocol and
  checksum/invalid-sector/invalid-command handling, joypad slot-1/slot-2
  routing, raw `.mcd` file round-trip/wrong-size rejection, and PSX save-state
  memory round-trip/continuation equality, file creation, CRC corruption/
  truncation and wrong-disc rejection.
- Jackie Chan Stuntmaster raw image with `SCPH1001.BIN`: BIOS boots, the
  executable and overlay load, the CD streamer reads the intro movie, MDEC
  decodes full 24-bit frames, and the game reaches its "JACKIE CHAN
  STUNTMASTER - PRESS START button" title screen at 512x240 with active SPU
  audio and 0 JIT compile failures. Sending Start at frame 4000 advances into
  the intro movie (for example the Courier Company truck scene at frame 4600).
  Controllable gameplay/stage completion for this title has not yet been
  verified.
- Multi-track cue check: `psxprobe` loads `Tekken 3.cue` (Track 1 data + Track 2/3 CD-DA audio) and reaches the game boot path with 0 JIT compile failures; a packaged `Tekken 3.exe` containing all three tracks (`688,277,520` track bytes) ran `--headless 1500` (past the BIOS/Namco boot where it previously crashed) with exit 0, `nonblack=57343`, `jit_failures=0`, `audio_frames=1102500`, `size=256x240`. A VRAM read-back transfer crossing the 1024-pixel row edge crashed the interpreter at frame 1138 until `Gpu::get_vram_pos` wrapped coordinates modulo 1024x512 like `set_vram_pos`; after that fix the same cue reached frame 2500 with 0 JIT failures.
- Interactive Tekken 3 headless run with Start presses and Circle selection reached the character-select screen and first fight with 0 JIT failures. Fight character geometry initially exploded into screen-spanning slivers because GTE `OP` (outer/cross product) was a placeholder that left MAC/IR state stale; implementing `OP` and matching the hardware UNR saturation flag behavior removed the corruption at frames 4500/5500/7000/8500. Character-select panel/portrait/P2-silhouette corruption was caused by using the global GP0(E1) ABR mode instead of each textured polygon's TPage attribute bits 5-6; using the per-polygon mode produced the expected solid portrait/black silhouette at frames 2500-3000. The round-end/result/replay transition initially hung the host in a cyclic GPU DMA linked-list because the game overlaps replay and normal packet-buffer rendering for one frame, leaving a packet chain pointing back to its head; `Dma::do_linked_list_transfer` now stops when a packet address is revisited, and the same headless input run advanced through the round-result/replay transition into Round 2 and frame 7600 with 0 JIT failures. A freshly packaged embedded multi-track `Tekken 3.exe` (all three track payloads byte-for-byte equal to the CUE BIN files) with the same scripted Start/attack input ran `--headless 7000` through the transition with `nonblack=164049`, `jit_failures=0`, `audio_frames=5145000`, `size=368x480`. The disc's XA-ADPCM music is now streamed from the data track (Setmode XA enable, Setfilter per channel, ReadS XA sector processing) and CD-DA audio tracks are decoded through the Play command path; a 10,000-frame headless `psxprobe` run of `Tekken 3.cue` reached 368x480 with 0 JIT failures and `audio frames=7350000 rms=5821.28 peak=32768` (the same file was audio-silent before XA decoding). Audio remains a baseline: the resampler is linear rather than the hardware 25-point zigzag filter and no reference waveform comparison has been made.
- `ReleasePSX` smoke test: a packaged `Crash Bandicoot.exe` with the
  `PSXCD100` trailer and a local `bios/SCPH1001.BIN` ran
  `--headless 600` with exit 0, `nonblack=153360`, `jit_failures=0`,
  `audio_frames=441000`, `size=640x240`.
- Yu-Gi-Oh! Forbidden Memories (USA, SLUS-014.11) raw `.cue`/`.bin` image with
  `SCPH1001.BIN`: BIOS boots, the executable loads, the Konami logo renders,
  and the game reaches its animated title screen ("PUSH START BUTTON",
  320x240) at `psxprobe` frame 8000 with 0 JIT compile failures and active SPU
  audio (`rms=5030.04 peak=32768` after the intro movie stream). Controllable
  gameplay has not been verified yet.
  The initial black screen after the BIOS logo was a CD-ROM interrupt timing
  race: command response bytes were exposed and the completion IRQ was raised
  on the next system slice, so libcd's synchronous command wrapper returned
  only after the completion callback had already run; the sound-loader's
  pending flag was then set after its callback cleared it and never cleared.
  `CdromDrive::step` delays the command completion IRQ by 84 CD-ROM steps
  (`COMMAND_IRQ_DELAY_STEPS`, ~25k CPU cycles / ~0.74 ms hardware ACK
  latency; response FIFO/register polling still sees the bytes immediately),
  letting the issuing code return and set its pending flags before callbacks
  run. The later freeze on the Konami logo was the boot CD check in the
  `WA_MRG.MRG` overlay: it uses Test 04/05 (SCEx counters) and ReadTOC, which
  were unhandled and returned INT5 errors, so its state machine re-ran the
  whole GetTN/Init/GetTD/ReadTOC/GetID/Setloc/Setmode/SeekP/Mute/Play/Test
  sequence forever. `CdromDrive` now returns INT3(stat) for Test 04,
  INT3(total,success)=(0,0) for Test 05 (the modchip-free emulator baseline
  used by DuckStation) and stages ReadTOC as INT3(stat) followed by
  INT2(stat) about 1 second later; these fixes unblock the boot check and
  reach the title screen. Pressing Cross during the first story scene's
  fade-in exposed a second ACK-timing race: the earlier 2-slice delay let
  the Pause completion callback run before the game finished setting its
  pending flag, so it then polled GetlocL forever; with the realistic 84-step
  ACK delay the same scripted Cross press advances to the next story scene
  ("This is it...") at `psxprobe` frame 11200 with 0 JIT failures. Sending
  Start twice through a headless input script reaches the name-entry screen;
  its selection cursor (a Gouraud green-to-black crosshair drawn as
  semi-transparent single lines around a cell, plus green L-shaped
  semi-transparent polylines for the four corner brackets) now renders after
  implementing GPU line primitives, and the keyboard/name-entry frame renders
  at `psxprobe` frame 8300 with 0 JIT failures. Controllable gameplay/name
  entry beyond this screen has not been verified. The digital pad's prior
  down-mask restored the release bit after the first controller read, so
  game loops that poll more than once per frame saw repeated press edges and
  sometimes doubled menu/map navigation (Duel Ground); held buttons now stay
  pressed across reads until release while a short tap released between
  polls is still latched for one read. Generic DirectInput pads' analog
  stick-to-D-pad conversion also uses press/release hysteresis so a stick
  resting near the deadzone edge cannot chatter into repeated direction taps.
- Platform identification tests verify raw MODE2/2352 `.bin` and ISO2048 `.bin`
  images are identified as PlayStation before Mega Drive `.bin` fallback, and
  `.cue` sheets with CD data tracks are identified as PlayStation.

### Not yet validated

- No PS1 title has reached controllable gameplay/first stage under our core.
- ePSXe 2.0.5 was installed locally for side-by-side validation, but an
  automated headless ePSXe capture was not completed in this pass; the checked
  frames above were compared against the adapted reference core, not against
  ePSXe frames.
- No retail-BIOS matrix, no PAL/region testing, no multi-disc/anti-piracy
  behaviour, no reference waveform comparison for XA-ADPCM/CD-DA audio (the
  codec and CD-DA paths have synthetic regression coverage and Tekken 3 XA
  playback evidence, not a full audio accuracy pass), and no real-game
  memory-card save/load compatibility validation beyond the protocol, file
  persistence and save-state regression tests.

## Known limitations (honest status)

- **CPU/JIT**: baseline helper-backed native blocks; CPU timing is approximate
  (300-cycle system quantum, CPU budget 150 instruction slots per quantum at
  two cycles/instruction; not cycle-accurate: no cache isolation/bus timing or
  MIPS pipeline stalls). GTE `DPCS` green-channel and `MVMVA` matrix-selection
  bugs were fixed (title-screen lighting now matches Crash's expected orange
  colors); `OP` is implemented and RTPS division saturation flags follow the
  hardware UNR rule, but GTE commands `INTPL`, `CDP` and `DCPL` are still
  placeholders and full GTE accuracy is not verified against hardware.
- **GPU**: software polygons/triangles/rectangles, monochrome and shaded
  single lines/polylines (drawing offset/area clipping, endpoint-inclusive
  rasterization and Gouraud colour interpolation), VMEM transfers, baseline
  ABE semi-transparency blending (all four PSX blend modes, with textured
  polygons using their TPage attribute bits 5-6), texture wrapping,
  textured-Gouraud quad colour interpolation, GP0(E6) mask-bit set/preserve
  semantics and 24-bit packed display scanout; dithering, exact line patterns,
  interlaced exact rasterization rules and 24-bit deblocking remain
  incomplete. The
  `SceneMetadata` exported to Enhanced/RTX/DLSS is a flat 2D layer per pixel,
  not reconstructed depth/object metadata. Both Classic and D3D12 paths
  receive an active 320x224 stage (PS1 240/480-line output has its overscan
  cropped: 8 rows top/bottom at 240 lines, 16 top/bottom + every second row at
  480 lines) so games fill the window without black overscan borders.
- **CD-ROM**: multi-track CUE data/audio track tables are parsed, embedded
  (`PSXCD200`) and readable; CD-DA Play/track playback (big-endian stereo,
  ATV0-3 matrix), XA-ADPCM 4-bit stereo/mono sectors at 37.8/18.9 kHz with
  XA filter/current-file handling, and Play/Setfilter/Setmode/Getparam/GetlocL/
  GetlocP/GetTN/GetTD/GetID/ReadTOC/Test/ADPCTL commands are modelled. XA
  8-bit/emphasis modes, the hardware 25-point zigzag resampler (linear
  interpolation is used), sound-map mode, report interrupts and exact
  mechanical timing remain approximate/unmodelled; Test 04/05 SCEx counters
  are stubbed at zero without wobble/SCEx signal modelling.
- **SPU**: experimental baseline; no reverb, noise generator, pitch modulation
  (PMON), capture buffers or exact per-cycle SPU IRQ timing (IRQ9 is raised on
  matching ADPCM block reads only). CD-DA/XA-ADPCM input mixing is implemented
  through AVOLL/AVOLR and ATTR bit 0; reverb routing for CD input is not.
  ADSR/volume sweeps use the hardware shift/step/counter formulas (including
  negative-phase sweeps), SPU disable keys off voices and ignores key-on,
  ADPCM start/repeat addresses ignore the low 8-byte-unit bit and wrap at the
  end of SPU RAM, voice+CD mixing saturates before main volume, and
  Volume/FIFO writes apply immediately rather than after the documented
  44.1 kHz I/O delay. High Quality Audio and Bass Boost are accepted host
  options but the experimental SPU path does not implement their DSP shaping
  yet.
- **Peripherals**: two serial memory-card slots are implemented as a baseline
  (Sony Read/Write/Get ID protocol, raw 128 KiB `.mcd` persistence, same
  format captured in save states); card timing is approximated by the joypad
  ACK timer, third-party card IDs/extra bytes and PocketStation features are
  not modelled, and real-game save compatibility is not yet validated. No
  multitap, no analog/DualShock modes, and no Player 2 input in the machine
  path.
- **MDEC/other**: MDEC baseline decodes RLE/IDCT to 4/8-bit mono and
  15/24-bit color output FIFOs and integrates with DMA0/DMA1 request slices;
  exact MDEC timing/FIFO backpressure/malformed-stream behavior is not
  validated, and expansion-port devices remain stubs.
- **No HLE BIOS**: a user-supplied 512 KiB BIOS is mandatory.

## Attribution

Several hardware/CPU reference modules were adapted from the MIT-licensed
`VelocityRa/pctation` PlayStation emulator (Copyright (c) 2019 Nick Renieris).
The MIT notice is preserved in `src/core/psx/THIRD_PARTY_NOTICES.md`. The JIT,
cache, disc/ISO9660 container, embedded trailer, release packaging, settings,
input, audio host integration, tests and documentation were added in this
repository for Retro Recomp.
