# Testing

**Scope.** This document describes testing for Retro Recomp's current
pipeline — the Sega Mega Drive platform. A future platform must bring
equivalent coverage of its own (decoder tests, reference-interpreter tests,
and JIT-versus-interpreter differential tests at minimum) before any support
for it is claimed; see `AGENTS.md` §1 and §5.

## Test runner

```bat
build\Release\retrotests.exe   # Mega Drive suite
build\Release\snestests.exe    # SNES core suite (container, 65C816, PPU, JIT/cache/machine, embed, release)
```

`ctest --test-dir build -C Release` runs both suites. The runner prints the
number of registered tests at startup. A non-zero exit
status indicates failures. Tests are self-contained and use a small in-repo
framework (`tests/test_framework.h`).

## Coverage

| File | Contents |
|---|---|
| `test_rom.cpp` | Synthetic header validation; headerless entry at `$100` acceptance and analysis; console version register (E->`$C0` export PAL, U/J) and VDP PAL flag; actual Shinobi III header/hash/checksum/entry; SMD deinterleave by signature/extension; SNES copier image carrying the SMD `$AABB` marker is never deinterleaved |
| `test_m68k_decoder.cpp` | Instruction encodings, branch targets, EXG, MOVE to SR, MOVEM direction and extension-word order, ADDA/SUBA/CMPA vs ADDX/SUBX/CMPM, register-indexed bit ops, Line-A/Line-F exceptions, no 68020 index scaling on the 68000 |
| `test_m68k_interp.cpp` | Arithmetic and flags, branch, DBcc loop, shifts/bit operations, MOVEM (predecrement, absolute-long, postincrement with the stack pointer inside the mask), ADDA.L, ORI to SR/CCR |
| `test_m68k_jit.cpp` | JIT vs. interpreter for arithmetic, shifts, memory, branches, stack, and `MOVEM.L (A7)+,#$FFFF` with A7 in the mask |
| `test_ir.cpp` | IR builder/optimizer, flag suppression and constant folding (shifts must invalidate tracked registers) |
| `test_x64.cpp` | Emitter byte encodings and label fixups |
| `test_vdp.cpp` | VRAM auto-increment, CRAM packing (including palette 2/3 entries), VInt/VBlank status, plane render, per-pixel scene metadata (layer/depth/coverage/motion) for planes/window/backdrop, sprite column-major order and Y offset, sprite palette/priority/flip flags in the tile word, shadow/highlight operator sense (3Eh highlights, 3Fh shadows), palette-3 `3Eh`/`3Fh` drawn as normal colours when S/TE is clear, VSRAM A/B interleaving, DMA from RAM |
| `test_settings.cpp` | Settings save/load round-trip, anti-aliasing and graphics-profile/DLSS-mode persistence (Classic/Enhanced/RTX Remastered, Off/Auto/Quality/Balanced/Performance/Ultra Performance/DLAA), minimum window clamping, windowed client-size fitting to the monitor work area (1920x1080 on a 1080p work area keeps caption/borders visible), separate SNES vs Mega Drive binding round-trip, and ensuring `settings.ini` never contains a ROM path |
| `test_game_release.cpp` | Release folder packaging with embedded ROM, legacy `game.ini` removal, cache copy and hash-based release validation without metadata |
| `test_embedded_rom.cpp` | Embedded ROM trailer round-trip, hash reader, host bytes preserved, too-small trailer rejection, and Mega Drive reader ignoring a SNES `SNESROM1` trailer |
| `test_snes_rom.cpp` | SNES container: SMC copier-header strip, LoROM/HiROM/ExHiROM header parse, ExHiROM fast/slow/SRAM bus mapping, corrupt map-byte fallback with matching checksum (Contra III), PAL region detection, little-endian checksum/complement, odd 65C816 reset-vector acceptance (MK3/UMK3 `$83D7`) and out-of-ROM rejection, and the real Super Mario World/Tales of Phantasia/Daikaijuu Monogatari 2 dumps when present |
| `test_snes_platform.cpp` | SNES embed trailer round-trip (and rejection of an `MDROM1` trailer), `ReleaseSNES` packaging with `.snc` cache, cache key carrying platform/guest/backend, separate SNES game IDs (Super Mario World, Chrono Trigger, Contra III, Super Castlevania IV, Super Metroid), SNES settings/bindings round-trip, and the exact-SHA SFA2 Apply Patches gate/spans/runtime overlay test (fast upload + Sodom name) |
| `test_snes_cx4.cpp` (2 tests) | SNES Capcom Cx4 coprocessor: `$0E` self-test command family (`$5C` pattern, `$89` immediate ROM, `$40` sum), Pythagorean `$15` math, system-bank `$6000-$7FFF` RAM mapping for cartridge type `$F3`, and `$7F47` ROM-to-RAM load through 24-bit LoROM pointers |
| `test_snes_sdd1.cpp` (4 tests) | SNES S-DD1 coprocessor: `$4800-$4807` control/address and mirror behavior, `$43x2-$43x6` DMA shadow registers, `$C0-$FF` MMC bank windows, on-the-fly DMA decompression, native-cache exclusion of volatile S-DD1 MMC/mirror banks; plus real Street Fighter Alpha 2 header-pair detection when present |
| `test_snes_gsu.cpp` (4 tests) | SNES Super FX/GSU-2 baseline: `$3000-$32FF` CPU register window/write masks/start, 128 KiB GSU RAM windows (`$00:6000-$7FFF`, CPU `$70/$71`, GSU `$70-$73` mirrors), GSU-2 ROM windows, instruction arithmetic/ADD carry-zero/signed MULT/SMS/LMS/STOP IRQ flag and CPU IRQ vector delivery with upper-SFR acknowledge, and PLOT/RPIX screen-memory round-trip |
| `test_snes_dsp1.cpp` (3 tests) | SNES DSP-1 baseline: HiROM `$6000-$7FFF` mapping/status `0x80`/SRAM isolation (bank `$30`), multiply (`$00/$20`), inverse (`$10`), range/radius (`$18/$08`), sin/cos (`$04`), projection parameter (`$02`) and repeating raster (`$0A`) streaming protocol |
| `test_snes_ppu.cpp` (44 tests) | SNES PPU/machine: colour-math window gating, W12SEL/TMW layer window masking, hidden scanline-0 vertical sampling, equal-priority OBJ OAM tie-break order, full mode-0/2-7 OBJ0-behind-BG priority interleaving, mode-2 BG3 offset-per-tile horizontal/vertical scroll overrides, VMAIN 9/10-bit rotation masks, MPYL general multiply signed M7B high byte, Mode7 centered/scaled affine sampling, negative 9-bit OAM X wrapping at the left edge, OBJ palette 0-3 colour-math bypass, per-scanline register snapshots, general HDMA non-window updates (80h non-repeat header), per-scanline HDMA CGRAM palette updates and late-disable frame-start snapshot, reverse B-bus->CPU DMA zero fill from MPYL, DMA A1T 16-bit bank wrap inside fixed A1B and CPU bus-halt cycle charging, STAT78 PAL bit4, CGWSEL submode-half transparent fixed colour, per-line COLDATA recompute, H/V timer IRQ once per frame, last-HBlank OAM update deferred to the next frame, CPU PPU-register write replay by scanline, Snes9x-verified auto-joypad register layout, manual `$4016/$4017` serial shift/latch behavior after auto-joypad (Super Mario All-Stars input routing), HVBJOY HBlank/VBlank flags, SLHV H/V counter VBlank latch, OAM byte-address model with OAMADDL/H VBlank/force-blank reload and 544-byte DMA stream, top-edge sprite VPos wrap, subtract-half negative-channel clamping, VRAM `$2139`/`$213A` read prefetch, mid-frame HDMA enables resuming preloaded A2A/NTRL and direct mode-2 scroll writes, HDMA setup writes after the scanline's HDMA start point (H-counter ~1106) applying to the next scanline (Yoshi's Island late enable), HBlank-bounded CPU PPU-write replay, visible-period OAM/CGRAM per-scanline replay and post-RDNMI NMI ordering, active SNES display-band row tracking for forced-blank letterbox cropping, and per-pixel scene metadata (layer/depth/coverage/colour-math flags/BG scroll motion vectors) |
| `test_presentation.cpp` (6 tests) | Shared presentation geometry: full-texture legacy viewport, H32 side-border crop, active display-band crop, Fill Window stretch, wide-screen fitting on 16:9/narrow windows and Mega Drive default compatibility |
| `test_snes_cpu.cpp` | 65C816 frontend: decoder (known opcodes, all 256 across M/X widths), disassembler formatting, reset/load/store, addressing modes, binary and BCD ALU flags, branches, JSR/RTS, JSL/RTL, XCE/REP/SEP, MVN/MVP, NMI/IRQ/BRK/COP stack frames + RTI (including 7-cycle emulation / 8-cycle native hardware NMI/IRQ entry accounting), WAI/STP, synthetic analysis, and the real Super Mario World boot slice + static analysis when the dump is present |
| `test_snes_jit.cpp` | SNES JIT/cache/machine: synthetic JIT-vs-interpreter state/WRAM equality, per-instruction port-sync cycle timing, self-modifying WRAM block recompilation, block RET check, `.snc` cache round-trip and wrong-hash/corruption rejection, a 400-frame Super Mario World JIT-vs-interpreter run with pixel-identical framebuffers, identical WRAM, 11,974 IPL bytes and active SPC700/S-DSP audio, and a real Tales of Phantasia APU upload packet-integrity regression when present |
| `test_snes_savestate.cpp` (4 tests) | SNES native SRAM `.srm` round-trip/wrong-size rejection/soft-reset preservation, real Super Mario World + Donkey Kong Country 3 SRAM window checks, save-state differential continuation with both real ROMs, and file round-trip/wrong-ROM/corrupt-state validation |
| `test_snes_audio.cpp` (7 tests) | SNES audio: synthetic S-DSP BRR voice with independent music/effects bus gains; full-scale alternating one-block loop at fractional pitch checked against Gaussian/boundary-crossing reference outputs (charged-shot DSP regression); End+Mute header immediate silence; an SPC700 program uploaded through the IPL port handshake and executed with port-output verification; APU output-port write visibility waiting for budgeted SPC cycles (Tales upload handshake race); CONTROL input-latch reset preserving SPC->main output latches while timer 0 runs; and index-first IPL upload with APU sync between progress/data port writes |
| `test_platform_id.cpp` | Console identification (`common/platform_id.*`): SNES internal-header probe including the 512-byte copier-header offset, corrupt map-byte checksum repair, and content-only mode, Mega Drive `SEGA` signature, extension fallback, unknown files, and the real Super Mario World / Shinobi III dumps when present |
| `test_archive.cpp` (3 tests) | Compressed ROM archives (`common/archive.*`): `.zip/.rar/.7z` and ROM extension detection, synthetic multi-file stored ZIP extraction into the content-keyed cache with reuse, and extraction of the real Super Mario World ZIP, Donkey Kong Country RAR and two-file Daikaijuu Monogatari 2 7z archives when present |
| `test_sram.cpp` | SRAM header parsing, byte-odd/even and word lanes, absent-ROM writes, `.srm` round-trip and wrong-size rejection, serial EEPROM microwire protocol, and optional real Sonic 3 FRAM / FIFA '95 SRAM window checks |
| `test_savestate.cpp` | Mega Drive save-state differential round-trip (CPU/RAM/SRAM/VDP/Z80/YM2612/PSG/timing continue byte-identically after load), file round-trip, wrong-ROM and corrupt-payload rejection, plus optional real-ROM continuation with Sonic 3 and FIFA Soccer '95 when present |
| `test_controllers.cpp` | Active-low pad protocol (idle, pressed directions/buttons) |
| `test_z80.cpp` | Z80 arithmetic, flags, LDIR, CALL/RET/HALT, 68k-to-Z80 bank window |
| `test_cache.cpp` | Cache save/load, entry validation, corruption rejection |
| `test_audio.cpp` | YM2612 banked operator registers, register `$28` channel-field/key-on encoding, percussive envelope rates, 440 Hz pitch at 44.1 kHz, music/effects volume groups, timer status read latch/reset-bit semantics, and PSG tone/volume produce audio |

## Differential testing

The IR interpreter is the reference for JIT tests.

- `retrotool diff <rom> <blocks>` runs the JIT and interpreter block by block from
  reset and reports the first PC/register/flag divergence.
- `retrotool blockdiff <rom> <frame>` records every block outcome for a frame in both
  engines and reports the first mismatching block.
- `retrotool diffboot <rom> <frames>` runs two complete `Machine`s (JIT vs.
  interpreter) in lockstep and compares CPU state, SR/flags and all 64 KB of work
  RAM at every frame.

These tools found and verified fixes for:

- 68000 indexed addressing `.W` sign extension
- MOVEM contiguous slot layout
- MOVEM mask/EA extension-word order
- ADDX/SUBX/CMPM aliasing onto ADDA/SUBA/CMPA.L
- register-indexed BTST/BSET/BCLR/BCHG
- ORI/ANDI/EORI to SR/CCR lowering
- flag materialization clobbering AL
- MOVEA flag behavior
- CMP X-flag handling in the interpreter
- Z80 reset/start-at-zero behavior
- optimizer constant tracking across shifts/rotates (the corrupted-artwork root
  cause: it folded `SUBQ #1,D2` after `LSL.W D1,D2` into `MOVE #0,D2`)

Current result: no JIT/interpreter divergence through 3,000+ frames of Shinobi III
(CPU state, SR/flags and all 64 KB of work RAM compared every frame).

## Reference-emulator comparison

Kega Fusion 3.64 is used as an independent video reference. The same ROM is loaded
with `-gen`-style command-line loading, the country set to USA (the Brazilian
header otherwise triggers Fusion's PAL warning screen), and frames are captured
with its native screenshot command (menu id 40238, `Shift+F12`). The intro story,
title and attract gameplay frames match our renderer. `tools/tga2png.py` converts
Fusion's TGA captures for comparison.

For the SNES core the reference emulator is **Snes9x 1.63**. Earlier captures
used the installed Snes9x GUI (`C:\Games\Emuladores\snes9x`); the latest
batch uses the official Snes9x 1.63 libretro core (`1.63 af870e0`, downloaded
headlessly into `build/val_snes/headless_s9x/snes9x_libretro.dll`) through
`build/val_snes/s9x_headless.py`, which needs no window, desktop input or audio
device and accepts the same `--input` scripts as `snesretrotool`. Captures
compared during development: Super Mario World's stable title frame is
identical to Snes9x 1.63 (57,344/57,344 pixels) and an intro iris-opening frame
matches 99.85% (the remaining 88 edge pixels are a mid-frame CPU/HDMA
write-timing race, `docs/SNES_PPU.md`); Super Castlevania IV's title menu is
pixel-identical and Contra III's title matches except for the selected "1
PLAYER" blink row; Mega Man X static pages (after the CGWSEL.1 colour-math
half fix), MK1's red HDMA COLDATA title gradient, and MK2 story pages
(RGB565-quantisation rounding only) match Snes9x; the MK2 select-screen fade
portrait matches Snes9x within RGB565 rounding after the full layer-priority
fix, its tower/Battle Plan portraits render through per-line HDMA CGRAM
snapshots, the secret-intro Shao Kahn negative-X sprite appears at the left
edge and Kintaro's Acclaim-logo crush animation matches Snes9x through the
mode-2 offset-per-tile path; MK1's main-menu TOURNAMENT/OPTIONS highlight
matches Snes9x within RGB565 rounding after the MPYL general-multiply and VMAIN
fixes, and its intro Acclaim-logo Mode7 warp/flight frames match Snes9x; MK1/MK2 reach their first
fight with active audio; MK3/UMK3 title/story frames match after RGB565
quantisation, their bottom HBlank-blanked rows match Snes9x, and both JIT and
the reference interpreter reach the live fight after the APU IPL port-write
timing fix (`docs/SNES.md`). UMK3's menu icon animation,
mode-selector border move and character-select cursor/preview updates match
Snes9x at aligned frames after capturing PPU memories before the final HBlank.
F-Zero (E) PAL title/menu/race captures match Snes9x on aligned frames after
fixing DMA A1T/A1B bank wrapping and DMA CPU-halt cycles; its 3,100-frame audio
RMS is 2,455.77 vs Snes9x 2,462.82 (0.997x) with 0 dropped samples
(`docs/SNES_F_ZERO.md`). Donkey Kong Country's title/map/Jungle Hijinxs frames
match Snes9x 1.63 (0 px >16; 0 px >4, max delta 4 from subtract-half green
rounding; VRAM identical at the stable scene) with 7,600-frame audio RMS
2,119.87 vs 2,121.18 (0.999x, 0 dropped) after the OAM/VBlank reload,
colour-math clamp and VRAM read-prefetch fixes (`docs/SNES_DKC1_NOTES.md`).
Donkey Kong Country 2's Pirate Panic deck frame matches Snes9x 1.63 outside
Diddy's idle-pose box (0 px >4, max delta 2; 519 px >4 inside the box) with OAM
equal to the WRAM shadow and 4,500-frame audio RMS 1,962.03 vs 1,960.72
(1.0007x, 0 dropped) after the OAM VBlank/force-blank reload and sprite-VPos
wrap fixes (`docs/SNES_DKC2_NOTES.md`). Mega Man X2/X3 use the new
Capcom Cx4 coprocessor (cartridge type `$F3` at `$6000-$7FFF`): the former Cx4
self-test error screen is resolved and both boot to the Capcom copyright screen
at frame 120 (2,564/1,924 non-black pixels for X3/X2); both titles are listed
in `docs/SNES.md` after maintainer compile and gameplay validation.
The Street Fighter batch (World Warrior, Turbo, The New, Fight Again, Alpha 2)
adds mid-frame HDMA channel replay, HBlank-bounded CPU PPU-write replay,
post-RDNMI NMI ordering and S-DD1 DMA decompression; S-DD1 volatile MMC banks
are compiled on demand rather than persisted in the PC-keyed cache (fixing a
black packaged SFA2 run from stale $C0 blocks); aligned fight frames match
Snes9x 1.63 at 0 px >4 / max delta 2 with VRAM identical at checked frames
(`docs/SNES_SF2WW_NOTES.md`, `docs/SNES_SF2T_NOTES.md`,
`docs/SNES_SSF2NEW_NOTES.md`, `docs/SNES_SF2FA_NOTES.md`,
`docs/SNES_SFA2_NOTES.md`). Follow-up fixes replay visible-period OAM/CGRAM
writes per scanline for all five Street Fighter titles (bottom forced-blank
uploads no longer leak into earlier rows / next-frame sprite poses) and track
each frame's active display band so the host crops forced-blank top/bottom bars
and Fill Window stretches the active picture; active rows measured 22..213
(WW/Fight Again), 22..214 (Turbo/The New), 24..214 (SFA2), while unrelated
titles stay 0..223 (`docs/SNES_SF_BARS_NOTES.md`). The optional **Apply
Patches** setting (shown only for the exact SFA2 USA dump) applies the
selective fast-upload patch (bulk uploader at `$C7:0452` -> three bytes per
handshake, 17 H/V-blank throttle gates NOPed, faster SPC700 byte receiver;
other uploaders and the IPL boot ROM keep the stock one-byte protocol) and the
four Sodom name corrections (KATANA -> SODOM on life bar, select, VS and VS
results screens): traced upload stalls drop from 11/2/154/113/94/80/182/39/181
frames to 5/2/43/30/27/22/49/11/49 frames (the post-FIGHT stall 181->49
frames, about 3.0 s -> 0.82 s), `snestests` covers the exact-SHA gate and
patch spans, and packaged SFA2 with `applySfa2Patches=1` logs the applied
patches and passes `--headless 3000` (`nonblack=48640`, `jit_failures=0`).
The Super Street Fighter II - The New Challengers variant batch validates eight
additional region/translation/hack dumps through their first fights with
controls, Snes9x parity and active audio, documents the malformed `(E) [b1]`
dump as invalid, and fixes hardware NMI/IRQ entry cycle accounting (7 emulation
/ 8 native cycles), removing the intermittent black bottom letterbox row on
those fight frames (`docs/SNES_SSF2NC_NOTES.md`). Super Mario All-Stars (U) [!]
converted, reached World 1-1 in all four compilation games with working
controls, matched Snes9x 1.63 static screens within RGB565 rounding, produced
active audio (RMS ratio 1.0008) and is JIT/interpreter pixel-identical at the
menu and first level; the batch also fixed manual `$4016/$4017` serial shift
state after auto-joypad and on strobe (`docs/SNES_SMAS_NOTES.md`). Super Mario
World 2: Yoshi's Island adds the experimental Super FX/GSU-2 baseline and
reaches controllable Level 1-1 through the title/file menu/intro pages; title
logo/island rows 112..223 and menus match Snes9x 1.63 within RGB565 rounding,
with residual cloud/particle animation phase differences and active
SPC700/S-DSP audio (`docs/SNES_YOSHIS_ISLAND_NOTES.md`). Super Mario Kart adds
the experimental DSP-1 command layer and baseline reach to the title, menus,
character select, 50cc class and Mushroom Cup race; Star Fox/Star Fox 2 (Beta)
and the Super Mario World Hell Edition/Winter hacks are maintainer-validated
on the current core (`docs/SNES_MARIO_KART_NOTES.md`, `docs/SNES.md`).
121 `snestests` pass and 176 `retrotests` pass, including the graphics-profile/scene-metadata/DLSS-persistence foundation (`docs/REMASTER.md`). The D3D12/DXR/DLSS renderer is checked manually with `build/Release/rtxprobe.exe` (synthetic layered scene with real `SceneMetadata`, hidden window, BMP capture, `--switch-test`) and `build/Release/snesrtxprobe.exe` (real SNES ROM frame capture); neither is in `ctest` because they need a DXR-capable GPU and the downloaded NVIDIA DLSS runtime. The window title reports source -> output and the DLSS internal resolution (e.g. `256x224 -> 1280x720 (DLSS 853x480)`). Reference pixel format is
RGB565, so unchanged RGB888 output differs by 1?2 in expanded channels; compare
after quantising or allow that rounding. Modes 2-6 completeness, mosaic, exact
mid-frame timing and broader gameplay/control Snes9x comparisons remain pending.
`snesretrotool frames` runs the machine headlessly with the JIT or the reference
interpreter (`--interp`) and writes PPM screenshots (`--shot`).

## Decompressor cross-checks

- `tools/decomp68000.py` is an independent simulation of the LZ routine at
  `$003FE2`; it reproduces the emulator's output byte-for-byte.
- `tools/decomp3f8a.py` does the same for the planar LZ routine at `$003F8A` used
  for tiles. Its first ~1,200 output bytes match the emulator; the tail is still
  being compared.

## Decoder cross-check

`retrotool scan <rom> <frames> <out.txt>` records every instruction site of every
compiled block. `tools/capcheck.py` decodes the same sites with Capstone 5.0 and
reports instruction-length or base-mnemonic differences:

```bat
retrotool scan "Shinobi III.bin" 4000 build\scan.txt
python tools\capcheck.py "Shinobi III.bin" build\scan.txt
```

The current image reports 0 length differences and 0 base-mnemonic differences
over ~5,700 executed instruction sites.

## Renderer diagnostics

- `retrotool vrampng <rom> <frames> <out.ppm>` writes the 1,024 VRAM tiles as an
  unshaded atlas, which distinguishes bad tile uploads from bad plane/name-table
  rendering.
- `MD_DUMP=1` makes `retrotool boot` print plane A/B cells, VSRAM, the hscroll table
  and the decompressor RAM buffers.

## Input movie recording and replay

The game writes every frame's pad state to `input_movie.bin` next to the
executable (5-byte header `MDMV` + version, then `u16 port1, u16 port2` per
frame, flushed every 64 frames). A session that misbehaves can therefore be
reproduced exactly:

```bat
retrotool boot "Shinobi III.bin" 90000 build\repro.bmp
```

with `MD_MOVIE=Release\input_movie.bin` set. The replay is deterministic from
power-on, so it must be recorded from a fresh launch; pressing the host reset
key or switching the region is not captured in the movie.

The game host also fingerprints the framebuffer every frame and, if it stays
identical for 240 frames (4 s), writes a `Possible hang` warning to
`Release\game.log` with the guest PC and the last sampled PCs. That turns a
"black screen" report into a code address.

Crash-hunt workflow used for the Round 1 boss reset:

```bat
set MD_MOVIE=Release\input_movie.bin
set MD_PC_TRACE_EVERY=1
set MD_PC_TRACE_FROM=15000
retrotool boot "Shinobi III.bin" 16000
```

The frame where the PC leaves the game code is the culprit frame. Re-running
with `MD_BLOCK_TRACE_FROM=<frame-4>` prints the last blocks and A7 before the
guest jumps into the boot vectors (`$000320-$0004FF`), which shows the exact
instruction that corrupted the stack. `MD_EXC=1` confirms whether a CPU
exception (address error, illegal, divide overflow, CHK, TRAPV) fired instead.

## Reference audio capture (Kega Fusion)

`build\fusion_stage_capture.ps1` drives the installed Kega Fusion from the
command line: it loads the ROM with `-gen -usa`, waits out the opening story,
presses Start with `SendInput` (Fusion reads DirectInput, window messages are not
enough), triggers *Sound → Log WAV File* (`WM_COMMAND` id 40067), records ~25 s of
the Round 1 stage music and stops. The script verifies the game state with a
Fusion screenshot (menu id 40238) before logging.

Compare it with a headless render of the same music:

```bat
set MD_INPUT_SCRIPT=3600:0x80:3,3720:0x80:3
set MD_AUDIO_WAV=build\ours.wav
retrotool boot "Shinobi III.bin" 8300
python build\bands.py build\ours.wav 116
python build\spectrum.py build\ours.wav 116
```

`build\bands.py` compares fixed windows (alignment independent),
`build\spectrum.py` prints a 1/3-octave spectrum and `build\align_audio.py`
aligns the two recordings by a log-frequency spectrogram. The recordings are
derived from copyrighted audio and stay under `build/` (never committed).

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
retrotool analyze "Shinobi III.bin"
retrotool disasm "Shinobi III.bin" 320 40
retrotool ir "Shinobi III.bin" 320
retrotool steps "Shinobi III.bin" 10000
retrotool interp "Shinobi III.bin" 200000
retrotool boot "Shinobi III.bin" 600 boot.ppm
retrotool dumpmem "Shinobi III.bin" 6000 build\mem
retrotool diffboot "Shinobi III.bin" 700
```

`retrotool dumpmem` accepts the same `MD_PATCH`, `MD_INPUT_SCRIPT`,
`MD_INPUT2_SCRIPT` and `MD_POKE_*` options as `boot`, so a scripted run can be
stopped at an exact frame and its VRAM, CRAM, VSRAM, Z80 RAM, 68k RAM and
framebuffer written to `build\mem_*.bin` for offline analysis.

Queue smoke test: launch `build\Release\retrolauncher.exe`, click **Browse...**,
Ctrl+click two ROMs in `roms/` and confirm both appear in the queue list as
`Queued`, click **Recompile ROM**, and verify each item converts in order,
leaves the list on success (or stays as `Failed` on error), the log ends
with `[Queue] Complete: N converted, M failed.`, and `Release\<ROM>.exe`
exists per converted ROM. Selecting a converted ROM in the list (or
re-browsing it) enables **Start Game** for that build.

In-game Extras smoke test: launch `Release\Shinobi III.exe`, press **F2** (or
Back+Start / L3+R3 on a controller), confirm the **Extras** dialog opens, use
**Tab/Shift+Tab** to move between controls, toggle an option, press **F2** again
to apply/save/close, and verify the new value is written to
`Release\settings.ini` and the game resumes. Open the **Controls** page and
verify it lists Mega Drive actions with Keyboard, Xbox and PlayStation
columns, then click a binding and press a key to verify in-game remapping.
With a controller, verify D-pad/left stick moves focus, shoulders switch
Video & Audio / Controls pages, A/Cross/Circle activates controls and
Start/Options applies while Back/Share cancels; keyboard Tab/F2/Esc must keep
working.
Cancelling must close the panel
without changing the settings. Pressing **Esc** or closing the window must show a
Yes/No confirmation; **No** keeps the game running and **Yes** exits.

## Diagnostic environment variables

These exist for development and are not required for normal use:

| Variable | Effect |
|---|---|
| `MD_DEBUG=1` | Enable debug-level logging (helper calls, VDP DMA details, Z80 resets) |
| `MD_NO_RENDER=1` | Skip VDP line rendering (faster CPU/boot diagnostics) |
| `MD_NO_SPRITES=1` | Disable sprite compositing to isolate plane rendering |
| `MD_VERSION=0x80` | Override the console version register (`$00` Japan, `$40` Europe, `$80` USA) |
| `MD_START=1` | Hold Start on controller port 1 in headless boot |
| `MD_START_FRAME=<n>` | Press Start for 3 frames at frame `n` during `boot` |
| `MD_DOWN_FRAME=<n>` | Press Down for 3 frames at frame `n` during `boot` |
| `MD_START2_FRAME=<n>` | Press Start again for 3 frames at frame `n` during `boot` |
| `MD_BTN_FRAME=<n>` / `MD_BTN_MASK=<m>` | Press an arbitrary controller mask starting at frame `n` |
| `MD_BTN_EVERY=<n>` / `MD_BTN_HOLD=<n>` | Repeat the button press every `n` frames for `n` held frames |
| `MD_BTN_END=<n>` / `MD_BTN2_END=<n>` | Stop the corresponding button phase after frame `n` |
| `MD_BTN2_FRAME=<n>` / `MD_BTN2_MASK=<m>` | Second independent button phase (same options with `MD_BTN2_*`) |
| `MD_DMA=1` | Print VDP DMA transfers, including CRAM DMA |
| `MD_DMA_VRAM=1` | Print large VRAM DMA transfers with source/destination |
| `MD_DUMP=1` | Print plane cells, VSRAM, hscroll and decompressor buffers at the end of `boot` |
| `MD_TRACE_VDP=1` | Print the VDP register state at line 112 every 30 frames |
| `MD_NT=1` | Record name-table writers (PC histogram) and the first writes |
| `MD_CELL=1` | Print the plane-A cell used at line 112 near x=200 |
| `MD_WIN=1` | Print window registers (r17/r18) at selected scanlines |
| `MD_DCHK=1` | Log `$003F8A` decompressor calls and dump their output buffers |
| `MD_INTERP=1` | Run `boot` through the reference IR interpreter instead of the JIT |
| `MD_SHOT_EVERY=<n>` | Save `build/shot_<frame>.bmp` every `n` frames during `boot` |
| `MD_SHOT_FROM=<n>` | Only start saving periodic screenshots at frame `n` |
| `MD_INPUT_SCRIPT=<spec>` | Per-frame controller script, `frame:mask:duration,...` (masks OR with the button phases above) |
| `MD_INPUT2_SCRIPT=<spec>` | Same script applied to controller port 2 |
| `MD_POKE_ADDR=<addr>` | Byte poke applied after every frame between `MD_POKE_FRAME` and `MD_POKE_UNTIL` |
| `MD_POKE_VALUE=<v>` / `MD_POKE_FRAME=<n>` / `MD_POKE_UNTIL=<n>` / `MD_POKE_WIDTH=<8\|16\|32>` | Value, first/last frame and access width for the single poke |
| `MD_POKES=<spec>` | Multiple pokes: `addr:value:from:until:width;...` (numbers may be `0x`-prefixed) |
| `MD_RAM_TRACE=<addr,...>` | Print 16-bit work-RAM words (`0xFF0000`-based addresses) every `MD_RAM_TRACE_EVERY` frames from `MD_RAM_TRACE_FROM` |
| `MD_VRAM_TRACE=<addr,...>` | Print 16-bit VRAM words at the same cadence (hscroll, SAT, name-table diagnostics) |
| `MD_DUMP_RAM=<path>` | Write the 64 KB work RAM to `path` at the end of `boot` |
| `MD_MOVIE=<path>` | Replay a recorded input movie (`Release\input_movie.bin`) frame by frame |
| `MD_PC_TRACE_EVERY=<n>` / `MD_PC_TRACE_FROM=<n>` | Print the guest PC at frame boundaries (finds the frame where the program derails) |
| `MD_BLOCK_TRACE_FROM=<n>` | Print the last 48 block addresses with A7 when the guest jumps into the boot vector area |
| `MD_EXC=1` | Print every CPU exception (vector, PC, SR) as it is taken |
| `MD_AUDIO_PROBE=1` | Drain the audio mixer each frame and print peak/RMS/non-zero sample counts, zero-crossing rate, max sample delta and click count |
| `MD_AUDIO_WAV=<path>` | Write the mixed 44.1 kHz stereo output to a WAV file during `boot` |
| `MD_NO_DAC=1` | Mute the YM2612 channel-6 DAC path (A/B audio diagnostics) |

Example:

```bat
set MD_VERSION=0x00
retrotool boot "Shinobi III.bin" 900
```

## What is not tested yet

- Any other retro platform: none is implemented yet, so there are no
  decoder, interpreter, or JIT tests for one. The first platform addition
  must add its own suite to this runner (or an equivalent one) before its
  tests are described here.
- Audio golden references (spectral or sample comparison)
- Window plane overlap cases and shadow/highlight intensity
- Exact DMA/FIFO timing
- Sanitizer runs (MSVC ASan build)
- Long-run cache growth and eviction (no eviction is implemented)
