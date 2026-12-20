# Street Fighter Alpha 2 (U) [!] — SNES validation notes

**Status: experimental / Planned (not supported).** This document records the
conversion, headless comparison and fixes for the USA dump of Street Fighter
Alpha 2 (`roms/Street Fighter Alpha 2 (U) [!].smc`). It does not claim SNES
platform support; the platform and this title remain planned/experimental
under `AGENTS.md` §8 and `docs/SNES.md`.

## ROM and pipeline

- File: `roms/Street Fighter Alpha 2 (U) [!].smc` (user-supplied ROM, never
  modified or committed).
- Size: 4,194,304 bytes, raw LoROM FastROM image with S-DD1 header
  (`header offset $007FC0`).
- SHA-256:
  `910a29f834199c63c22beddc749baba746da9922196a553255deade59f4fc127`.
- Header: title `STREET FIGHTER ALPHA2`, map-mode byte `$32` (S-DD1 LoROM,
  FastROM), cartridge type `$43` (S-DD1 decompression + MMC), ROM size code
  `$0C` (4 MiB), SRAM code `$00` (none), region `$01` (USA), developer `$33`,
  version `$00`, checksum stored `DB9A` (complement `2465`, pair OK), computed
  `DB9A` match, native reset `$3F5C`, emulation reset `$FF90`. Validation:
  VALID.
- Static 65C816 analysis: **COMPLETE**, 660 instructions, 89 block entries,
  1,337 code bytes, 3 indirect sites (`$C0:01D1`, `$C0:01D7`, `$C0:0556`),
  0 issues. `snesretrotool disasm`/analysis now resolves `$C0:0000` and the
  rest of the game code through the S-DD1 MMC (previously the reset
  `JML $C00000` landed in raw LoROM offset `$200000` and analysis stopped
  after 74 instructions).
- Recompile (`.snc` cache version 3, final combined branch): the persistent
  cache stores 28 stable-bank blocks (`$00-$1F`, `$40-$7F`, `$80-$9F`); the
  static-analysis blocks in S-DD1 MMC bank `$C0` are deliberately compiled on
  demand under the live bank mapping instead of being precompiled from the
  reset-time mapping. Cache entry:
  `snes_cache/snes-cpu65c816-v1-x64-v3-910a29f834199c63c22beddc749baba746da9922196a553255deade59f4fc127.snc`.
- Packaged build: `ReleaseSNES/Street Fighter Alpha 2 (U) [!].exe`
  (4,884,560 bytes, embedded `SNESROM1` ROM + stable `.snc` cache). Packaged
  `--headless 3000` exits 0; `ReleaseSNES/game.log` records
  `Native cache loaded: 28 blocks` and `Headless run: frames=3000
  nonblack=48896 jit_failures=0 audio_frames=2209043`. (No-input
  `--headless 4500` lands on a black attract transition, so the host smoke
  predicate reports `nonblack=0` and returns 1 even though `jit_failures=0`.)
- Cache-bank discovery during final integration: the original static cache
  contained 158 `$C0` blocks precompiled with default MMC bank registers. SFA2
  reprograms `$4804-$4807` before executing code from `$C0`, so loading those
  PC-keyed blocks made the packaged run render black at frame 3000 (`nonblack=0`,
  exit 1) while on-demand compilation worked. Fixed by restricting
  precompile/save/load of the persistent cache for S-DD1 ROMs to stable banks
  (`snesSdd1StableRomAddress`); `tests/test_snes_sdd1.cpp` adds
  `snes_sdd1_native_cache_skips_volatile_mmc_banks`. After the fix the packaged
  run exits 0 with 48,896 non-black pixels and 0 JIT failures.

## Input script and first fight

Canonical script used by both our machine and the Snes9x 1.63 headless
reference:

```
500:5:0x1000,900:5:0x1000,1300:5:0x1000,1700:5:0x1000,2500:5:0x0080,2900:5:0x0080,3300:5:0x0080
```

- Four `0x1000` Start presses skip the intro story screens and enter Arcade
  Mode from the title menu.
- `2500:5:0x0080` (A) selects Ryu; `2900:5:0x0080` accepts the default
  Manual/Speed selection; `3300:5:0x0080` confirms and starts the fight
  loading sequence.
- Map intro / VS screen appear around frames 3600-4150, the empty stage around
  4200-4350, the fight HUD at 4400, `ROUND 1`/`FIGHT` overlays around
  4500-4874 (in our build), and control is active from about frame 4875.
- Arcade-mode opponent selection depends on input timing/RNG. With the delay
  `v` added to all three A presses, Snes9x and our machine diverge; `v=400`
  (the script above) is the timing where both select Ryu vs Zangief on
  Zangief's stage, enabling direct fight comparisons. With `v=0` (A at
  2100/2500/2900) our build selects Ryu vs Rolento while Snes9x selects Ryu
  vs Dhalsim; both still reach the first fight normally.

## Defects found and fixed

### 1. Missing S-DD1 coprocessor support (boot hang)

The baseline run stayed in a small loop at `PC=$00:FFAC` with a black screen.
The reset stub at `$00:FF90` switches to FastROM and executes `JML $C00000`.
Street Fighter Alpha 2 is an S-DD1 cartridge (map-mode `$32`, cartridge type
`$43`): banks `$C0-$FF` are four 1 MiB MMC windows (`$4804-$4807`, reset
`0..3`) rather than standard LoROM `$C0-$FF` offsets, and fixed-address DMAs
armed through `$4800/$4801` return on-the-fly decompressed bytes. The old bus
mapped `$C0:0000` to file offset `$200000` (compressed data), derailing
execution.

Fix: added `src/core/snes/sdd1.{h,cpp}` (`SnesSdd1`): register interface
(`$4800/$4801/$4804-$4807`), DMA address/size shadow from `$43x2-$43x6`, LoROM
system-bank mapping with `$4805/$4807` mirror flags, MMC window mapping, and
the reference S-DD1 decompressor (input manager, Golomb decoder, bits
generators, probability estimation, context model, output logic). Wired it
into `SnesBus` (ROM paths, register/MMC accesses, `romOffset`/`readRom` for
analysis/JIT) and `SnesMachine` reset. `SnesRomInfo::sdd1` is set when map
byte `$32` pairs with cart type `$43/$45`; `snesretrotool info` reports the
coprocessor.

Regression tests (`tests/test_snes_sdd1.cpp`, `tests/test_snes_rom.cpp`):
- `snes_sdd1_map_byte_is_detected_as_lorom_coprocessor`
- `snes_sdd1_mmc_bank_registers_and_mirror_flags`
- `snes_sdd1_decompression_streams_and_soft_enable_clear` (two synthetic
  Snes9x-verified Decompressor vectors, modes `$C0` and `$00`)
- `snes_sdd1_decompression_zero_stream`

### 2. VBlank NMI taken before the in-flight RDNMI poll

After S-DD1 boot worked, `WaitVBlank` (`$00:F6F5`) still spun forever: its
first loop clears a stale bit7 of `$4210` (RDNMI), its second loop waits for
bit7 set, and the native NMI handler (`$C0:01B2` area) reads `$4210` to
acknowledge. Our machine invoked `snesCpuNmi()` immediately at VBlank start
before executing any CPU instruction, so the handler cleared bit7 before the
main thread's polling read could observe it. Hardware asserts NMI a few
master clocks after the flag becomes readable, letting the instruction in
flight observe bit7.

Fix (`src/core/snes/machine.cpp`): at VBlank with NMI enabled and CPU not waiting,
run a short CPU slice (one block/instruction, `cycles + 4`) with the VBlank
flag set, then take the NMI. This fixed boot: the Capcom logo, intro, title,
character select and fight all run, and the SPC700 upload completes
(`iplDone=1`, active audio).

Regression test (`tests/test_snes_ppu.cpp`):
- `snes_machine_vblank_nmi_delay_lets_rdnmi_poll_win_over_ack`

### 3. HDMA channels enabled mid-frame were never started

SFA2's character-select and fight scenes configure an HDMA channel in VBlank
(channel 1, mode 1, BBAD `$26` = WH0/WH1, table at `$C0:D4D2`) but only set
`$420C = $02` around scanline 22 (after the force-blank top border) and clear
it before the bottom border. The machine previously initialized per-line HDMA
channels only when their enable bit was set at frame start, dropping the
whole frame's per-line window updates. That removed the dark-green color-math
window band on the green character-select/VS/stage backgrounds.

Fix (`src/core/snes/machine.cpp`, `prepareHdmaLineStates`): initialize a channel
lazily the first line it becomes enabled, using the effective DMA registers at
that line; the table cursor starts at the table header for the frame and
advances only on lines where the channel is enabled.

Regression test (`tests/test_snes_ppu.cpp`):
- `snes_machine_hdma_enable_after_scanline_zero_starts_channel`

### 4. CPU PPU write replay off by one scanline / HBlank boundary

Per-line snapshots mapped CPU register writes one line late on the top
border: SFA2's `INIDISP=$0F` write at the active-display boundary appeared on
output row 25 instead of row 24 (Snes9x shows active rows 24..214). A write
during the active part of PPU line V affects that line's output row V-1,
while a write in HBlank of line V takes effect on line V+1 (row V).

Fix (`src/core/snes/machine.cpp`, `prepareHdmaLineStates`): replay CPU PPU writes
on the HBlank-to-HBlank interval for each output row
(`((y+1)*frameCycles/totalLines) + hblankOffset`, with HBlank starting at dot
274/341); DMA/HDMA control writes keep the line-V HBlank boundary.

Regression test (`tests/test_snes_ppu.cpp`):
- `snes_machine_cpu_ppu_write_replay_respects_hblank_boundary`

The generated-code ABI and `.snc` cache format are unchanged
(`kSnesCacheVersion` stays 3); only bus/coprocessor/machine snapshot handling
changed.

## Comparison against Snes9x 1.63 (headless)

Reference: official Snes9x 1.63 libretro core (`1.63 af870e0`) driven
headlessly by `build/val_snes/s9x_headless.py`, RGB565 output (unchanged
scenes may differ by 1-2 in expanded channels). Our machine's approximate
CPU/frame timing runs slightly ahead of Snes9x: at frame 2000 the aligned
reference is Snes9x frame 2007 (+7); around fight start (frame 4885) it is
about +36 to +42 frames. Aligned comparisons:

- **Title screen** (ours 1400 vs Snes9x 1400): 0 pixels >4, maximum channel
  delta 2, mean absolute delta 0.13 (16,662 pixels differ only by RGB565
  rounding).
- **VS screen** (ours 4000 vs Snes9x 4000): 0 pixels >4, max delta 2
  (24,024 rounding-only pixels).
- **Empty Zangief stage** (ours 4200/4300 vs Snes9x 4200/4300): 0 pixels >4,
  max delta 2; VRAM is byte-identical (65,536/65,536 bytes at frame 4300).
  WRAM differs in 456 meaningful bytes after excluding Snes9x's unused 0x55
  fill (raw diff 52,486 bytes is dominated by that fill: ours zero-fills
  unused WRAM); differences are game counters/RNG/stack/APU scratch.
- **Character select** (ours 2000 vs Snes9x 2007): 391 pixels >16, bbox
  x=0..255 y=33..157, mean 0.489. All 391 pixels are on the HDMA
  color-window curve boundaries (the window effect is one scanline early in
  our linear CPU/scanline timing model); text, portraits, grid and background
  palette otherwise match within RGB565 rounding.
- **Fight HUD idle** (ours 4800 vs Snes9x 4800): 44 pixels >16, bbox
  x=107..148 y=45..174, mean 0.299, max delta 239; differences are the
  blinking `PRESS START` / timer text phase only. Stage, HUD bars, characters
  and shadows match within RGB565 rounding.
- **Fight animation / AI**: Zangief's AI pose and the scrolling sign text
  diverge after control unlocks because of timing/RNG differences, so aligned
  fight frames were compared for static backgrounds/HUD and for the same move
  state rather than pixel-identical AI poses.
- **Special move**: quarter-circle-forward + X at frames 4870-4885
  (`Down` 4870:3, `Down+Right` 4873:3, `Right` 4876:3, `X` 4879:6) produces
  Ryu's blue Hadouken projectile in our build (frames 4890-4920) and the same
  Hadouken in Snes9x when the input is shifted by +42 frames; no missing or
  corrupted tiles, sprites, layers, flips or effects were observed.

## Controls

Same-frame baseline vs held-input diffs in our build (input starts at frame
4875; compared at frame 4885; pixels >16):

- Right `0x0100` (`4875:15`): 3,337 px, bbox x=0..255 y=113..214 (walk and
  camera/parallax scroll).
- Left `0x0200` (`4875:15`): 2,508 px, bbox x=44..94 y=109..195.
- Up `0x0800` jump (`4875:15`): 26,883 px, full active viewport (jump).
- Down `0x0400` crouch (`4875:15`): 2,361 px, bbox x=0..255 y=114..214.
- A `0x0080` kick (`4875:10`): 7,754 px, bbox x=56..217 y=95..203.
- B `0x8000` attack (`4875:10`): 8,093 px, bbox x=0..255 y=98..214.
- X `0x0040` attack (`4875:10`): 7,198 px, bbox x=0..255 y=98..214.
- Y `0x4000` attack (`4875:10`): 5,819 px, bbox x=56..217 y=98..202.
- Special `Down, Down+Right, Right, X` at 4870-4885: 7,780 px >16 at frame
  4890 vs baseline (bbox x=51..200 y=98..203); 10,282 px at frame 4900
  (bbox x=51..255 y=82..203), with the Hadouken projectile visible.
- Snes9x with the same shifted control scripts responds with the same walk,
  jump, attacks and Hadouken move.

## Audio

4,500-frame headless WAV capture with the canonical script:

- Ours: 44.1 kHz stereo (resampled from 32 kHz DSP), 3,312,794 frames
  (75.120 s), peak 6,511, RMS 613.55, non-zero frames 62.60%, clipped 0,
  dropped 0; tool DSP log `dspSamples=2403842 frames=3312794 peak=6511
  rms=613.55 nonzero=2073652 dropped=0`.
- Snes9x 1.63: 32,040 Hz stereo, 2,398,973 frames (74.874 s), peak 6,543, RMS
  614.95, non-zero frames 62.16%, clipped 0.
- RMS ratio ours/Snes9x = 0.9977, peak ratio 0.995. Waveform/resampler/pipeline
  timing equivalence is not claimed (see `docs/SNES_AUDIO.md`).

## JIT / interpreter and tests

- JIT vs reference interpreter at the static title frame 1400: 0 pixels >4
  (RGB565-rounding max delta 2), WRAM differs by 32 bytes, 0 JIT compile
  failures. At frame 4300 the opponent already diverges (JIT Zangief vs
  interpreter Rolento) because of timing/RNG sensitivity, so a full-run
  pixel-identical claim is not made; VRAM is pixel-consistent at boot/menus.
- `build\Release\snestests.exe`: **93 tests passed** at this title's
  validation (98 on the combined branch, including the S-DD1 cache-bank
  exclusion regression).
- `build\Release\retrotests.exe`: all tests passed.
- `ctest --test-dir build -C Release --output-on-failure`: 2/2 passed
  (`retrotests`, `snestests`).
- `snesretrotool convert "<ROM>"`: COMPLETE analysis, 28 stable cache blocks,
  0 failed, `ReleaseSNES\Street Fighter Alpha 2 (U) [!].exe` ready.
- Packaged `ReleaseSNES\Street Fighter Alpha 2 (U) [!].exe --headless 3000`:
  exit 0, `jit_failures=0`.

## Known open points

- Street Fighter Alpha 2 and the SNES platform remain **experimental /
  Planned**, not supported.
- The character-select HDMA window band is one scanline early relative to
  Snes9x (391 boundary pixels); CPU/frame timing is still the approximate
  linear scanline model (`docs/SNES_PPU.md`).
- Our machine runs ahead of Snes9x by roughly 7 frames by frame 2000 and
  ~36-42 frames by fight start; aligned comparisons are required and exact
  frame-for-frame timing remains open.
- Arcade-mode opponent selection and fight AI/RNG diverge from Snes9x (and
  between JIT/interpreter) because of the timing differences; dynamic fight
  phases are not pixel-identical.
- Host audio uses a 44.1 kHz resampler vs Snes9x's 32,040 Hz output; only
  peak/RMS/activity were validated.
- The host reports `SNES game id: Unknown` for this dump (table only registers
  Super Mario World); conversion and execution are unaffected.
- General SNES scope limits remain: PPU modes 2-6 completeness, mosaic,
  dot-level mid-frame raster timing, and full compatibility evidence under
  `AGENTS.md` §8.

## Combined-branch integration (final)

The combined branch keeps the S-DD1 support, delayed VBlank NMI ordering and
HBlank-bounded CPU PPU-write replay from this work, while its HDMA replay uses
the full per-channel state machine added for Fight Again. Rechecked on the
combined branch: aligned empty-stage frame 4300 matches Snes9x 1.63 with 0 px
>4 and max delta 2 (VRAM identical); `snestests` has 101 tests passing.

Follow-up fixes for the reported character-select sprite jitter:
- Visible-period CPU/DMA OAM and CGRAM writes are replayed per scanline in
  `prepareHdmaLineStates` and passed to `SnesPpu::render` as per-row OAM/CGRAM
  snapshots (`frameMemoryPortWrites_`, `hdmaLineOam_`). The Street Fighter
  engine uploads OAM/CGRAM near the bottom forced-blank border (SFA2: OAM DMA
  around cycle 49.3k, CGRAM DMA around cycle 50.0k); previously the
  end-of-visible snapshot was applied to every row, so character sprites and
  palette appeared one frame early and jittered. Static selection frames
  2000-2002 now match the aligned Snes9x sequence exactly (frame 2002
  previously had 409 differing sprite pixels, now 0); the new regression
  `snes_machine_visible_period_oam_cgram_writes_replay_per_scanline` guards
  the behavior.
- For the black top/bottom bars, the host now presents the active SNES display
  band (`SnesFramebuffer::activeTop/activeBottom`) through the shared
  `common/presentation.h` geometry; Fill Window stretches the active band to
  the window (`docs/SNES_SF_BARS_NOTES.md`).


## Optional Apply Patches (settings option)

The 1-3 second stall on the word "FIGHT!" is the retail game's SPC700 audio
upload, not S-DD1 graphics decompression: the S-DD1 decompressor is on-the-fly
during DMA, while the sound driver copies sample data to the APU one byte per
CPU/APU handshake. The game has seven upload loops in bank `$C7`; the bulk
sample uploader at `$C7:0452` carries most of the traffic, and the longest
pre-fight burst moves 47,915 bytes over 181 frames (about 3.0 s).

- New setting **Apply Patches** (settings.ini key `applySfa2Patches`, default
  `0`; legacy `fixSfa2FightDelay` still loads). It appears only when the loaded ROM is the
  exact verified Street Fighter Alpha 2 (USA) dump
  (`910a29f8...fc127`): as the **SNES fixes** group box on the Video & Audio
  page of the F2 Extras dialog in `snesgame`, and as an Audio row in the
  launcher settings for that ROM. Changing it in Extras reloads the machine
  (resets the game) immediately; launcher changes are saved into
  `ReleaseSNES/settings.ini` and apply when the game starts.
- Implementation (`src/core/snes/patches.*`): when enabled, `SnesMachine::loadRom`
  applies the selective fast-upload patch from
  `gufranco/snes-street-fighter-alpha-2-nochip` (`asm/spc-fast-upload.asm`,
  MIT) to the runtime ROM copy and the four Sodom name corrections from the
  same project's `gamefixes.py` (MIT; life bar, character select, VS and VS
  results screens, changing the USA KATANA plate/text to SODOM): the bulk
  uploader at `$C7:0452` sends three
  data bytes per handshake (using the block "kind" byte=3 so the S-SMP IPL
  still sees one-byte blocks), the 17 H/V-blank throttle gates in bank `$C7`
  become NOPs, and the SPC700 byte receiver at `$0EC9` runs the stock
  one-byte protocol at lower cost. The other six uploaders and the IPL boot
  ROM keep the stock one-byte protocol, so every sound path stays intact
  (unlike the earlier all-in-one protocol replacement, which broke some
  uploaders and dropped audio). The ROM file and the embedded `SNESROM1`
  trailer are never modified; existing converted builds only need the updated
  host binary. Bank `$C7` is a volatile S-DD1 MMC bank already excluded from
  the persistent PC-keyed `.snc` cache and is compiled on demand from the
  patched runtime copy (`kSnesCacheVersion` stays 3). The option is ignored
  for every other dump.
- Measured on the USA dump with the same input script: upload stalls drop
  from 11/2/154/113/94/80/182/39/181 frames to 5/2/43/30/27/22/49/11/49
  frames; the pre-fight stall after `FIGHT!` drops from 181 frames (~3.0 s)
  to 49 frames (~0.82 s), matching the published ~2.90 s -> ~0.80 s result.
- Sodom name details: file `$0088C0` life-bar plate record tile `$6D` ->
  `$1D`; file `$00D68C` select-screen plate record tile `$6D` -> `$1D`; file
  `$002260` VS-screen drawn tilemap spells SODOM and blanks the two leftover
  tile cells; file `$1AB82E` compressed VS-results stream decodes
  `KATANA` -> `SODOM ` (with the trailing zero-padded compressed bytes).
- Evidence: `snes_sfa2_patches_match_exact_usa_dump_only` checks the exact
  SHA-256 gate, all sound-fast-upload and Sodom patch spans, and that the
  input ROM is untouched while the machine maps the patched copy;
  `snesretrotool frames ... --sfa2-fast-fight` prints `SFA2 patches: applied`
  and reaches the fight with active audio; packaged `ReleaseSNES/Street
  Fighter Alpha 2 (U) [!].exe` with `applySfa2Patches=1` logs `SFA2 patches:
  applied` and passes `--headless 3000` with exit 0, `nonblack=48640`,
  `jit_failures=0`; with the option off it logs the original path.
  `snestests` has 101 passing tests.
