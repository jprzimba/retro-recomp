# Super Mario Kart (U) [!] - SNES DSP-1 baseline notes

**Status: experimental / Planned (not supported).** This document records the
DSP-1 coprocessor baseline, conversion, menu/race flow and validation for the
user-supplied dump `roms/Super Mario Kart (U) [!].smc`. It does not claim SNES
platform support; the platform and title remain planned/experimental under
`AGENTS.md` section 8 and `docs/SNES.md`. The ROM is user data and is never
modified, moved into the repository or committed.

## ROM and pipeline

- File: `roms/Super Mario Kart (U) [!].smc` (524,288 bytes, raw HiROM
  FastROM image, no copier header).
- SHA-256: `2ada8919688087be60a6a48cace8f877add60c45d2e5d09e2442faa55be62a49`.
- Header at `$00FFC0`: title `SUPER MARIO KART`, map mode HiROM (FastROM),
  cartridge type `$05` (ROM+RAM+battery with DSP), ROM size code `$09`
  (512 KiB), SRAM size code `$01` (2 KiB), region `$01` (USA), developer
  `$01`, version `$00`, checksum stored `EB44` (complement `14BB`, pair OK),
  computed `EB44` match, native reset `$A802`, emulation reset `$FF70`.
  Validation: **VALID**.
- Static 65C816 analysis: **COMPLETE**, 1232 instructions, 224 block entries,
  2744 code bytes, 7 indirect sites, 0 issues.

## DSP-1 baseline

Super Mario Kart uses the Nintendo DSP-1 coprocessor, not Super FX. The
baseline is implemented in `src/core/snes/dsp1.h|.cpp` with the numeric lookup
tables in `src/core/snes/dsp1_tables.h`:

- Cartridge detection in `SnesMachine::loadRom`: LoROM/HiROM cartridge type
  `$03` or `$05` enables the experimental DSP-1 baseline (`dsp1Enabled()`).
- Bus mapping in `SnesBus::dsp1Offset`: HiROM maps banks `$00-$1F`/`$80-$9F`
  at `$6000-$7FFF` with the `$7000` boundary (Super Mario Kart: `$00:6000`
  data/in/out, `$00:7000` status = `0x80` ready); LoROM maps the small
  `$C000`-boundary (`$20-$3F`/`$A0-$BF` at `$8000-$FFFF`) and large
  `$4000`-boundary (`$60-$6F`/`$E0-$EF` at `$0000-$7FFF`) windows. HiROM
  cartridge SRAM remains accessible at `$30-$3F`/`$B0-$BF:$6000-$7FFF`.
- Protocol state (`waiting4command`, parameter byte counter, output drain
  counter, raster streaming) implements the DSP-1 data/status handshake,
  including command `$02` projection setup, `$0A/$1A` repeating raster
  output, `$00/$20` multiply, `$10/$30` inverse, `$04/$24` sin/cos,
  `$08` radius, `$18/$38` range, `$28` vector length, `$0C/$2C` rotate,
  `$1C/$3C` polar/3D rotate, `$06/$16/$26/$36` project object,
  `$0E/$1E/$2E/$3E` target, `$01/$05/$31/$35` attitude matrix A,
  `$11/$15` B, `$21/$25` C, `$03/$33`/`$13`/`$23` subjective matrix
  multiply, `$09/$39/$3D/$0D`/`$19/$1D`/`$29/$2D` objective matrix
  multiply, `$0B/$3B`/`$1B`/`$2B` dot products, `$14/$34` rotate vector,
  `$27/$2F` size probe and `$07/$0F` RAM test commands.
- Super Mario Kart's title/attract rendering drives the DSP-1 with `$02` and
  `$0A` command pairs for Mode 7 matrix setup; the menus, character select,
  class select and race entry then run normally through the 65C816/PPU/HDMA/
  SPC700 path with active audio.

## Validation

- `snesretrotool frames` boots the ROM through the Nintendo logo to the
  title screen (`PUSH B`), opens the 1P/2P menu, navigates the menus, reaches
  character select, selects 50cc class and enters the Mushroom Cup race.
- Our headless script (Start confirms screens/character; our title menu phase
  used Up to select 1P explicitly):

```
1800:5:32768,2000:5:2048,2800:5:32768,3800:5:32768,4800:5:32768,
5800:5:32768,8000:5:4096,9000:5:4096
```

  (`32768` = B, `2048` = Up, `4096` = Start). This reaches the 50cc class
  screen at frame 10500. Continuing with Start at 10000/11000/12000/13000
  enters the race; the frame-16000 capture shows the Mode 7 Mario Circuit
  race display with the pause/GIVE UP menu and active audio.
- The maintainer personally compiled and validated the title -> menus ->
  character select -> race flow interactively with the Start button on a
  controller; all ROMs currently in `roms/` were also validated personally.
- Snes9x 1.63 headless captures were taken for the title, 1P/2P menu,
  character select, 50cc class and race scenes; layout/HUD/backgrounds match
  visually with residual animated-sprite/highlight phase differences (title
  frame 1200 differs by 6636 pixels >16, class frame 10500 vs the reference
  class scene by 5430, confined to animated highlights/sprites).
- Audio runs through the SPC700/S-DSP path (54,320-byte IPL upload, active
  SPC execution, nonzero DSP samples; 16,000-frame diagnostic run peak 18,951,
  RMS 1,475.65). Full waveform/RMS comparison against Snes9x is still pending.
- Open scope limits: only DSP-1 baseline behavior is implemented; DSP-2/3/4
  variant detection and their extra commands are not yet distinguished, and
  the DSP-1 command layer is not used as a generic DSP-2/3/4 implementation.
  Long-session SRAM persistence (`.srm`) and full gameplay/audio evidence
  remain pending; the SNES platform stays planned/unsupported.

## Tests and build

- `tests/test_snes_dsp1.cpp` (3 tests): HiROM DSP-1 mapping/status/SRAM
  isolation; multiply/inverse/range/radius command outputs; sin/cos,
  projection parameter and raster-streaming protocol.
- `build\Release\snestests.exe`: **111 tests passed** (108 prior + 3 DSP-1).
- `build\Release\retrotests.exe`: **163 tests passed**.
- `ctest --test-dir build -C Release --output-on-failure`: **2/2 passed**.
