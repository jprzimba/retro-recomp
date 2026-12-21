# Build Guide

**Scope.** Retro Recomp builds the Sega Mega Drive pipeline today - the first
and currently only validated retro platform - plus the separate SNES core's
experimental pipeline (`snescore`, `snesretrotool`, `snesgame`, `snestests`)
and the experimental PlayStation core (`psxcore`, `psxprobe`, `psxgame`,
`psxtests`). The SNES and PSX pipelines convert and run experimentally but are
not validated/supported; see `docs/SNES.md` and `docs/PSX.md`.

The Retro Recomp rename renamed the CMake targets and outputs that used to
be `mdcore`, `mdlauncher`, `mdgame`, `mdtool`, and `mdtests`: they are now
`retrocore`, `retrolauncher`, `retrogame`, `retrotool`, and `retrotests`
(`build/Release/retrocore.lib`, `retrolauncher.exe`, `retrogame.exe`,
`retrotool.exe`, `retrotests.exe`). Three legacy identifiers were kept
deliberately, for compatibility with existing caches, release folders, and
diagnostic scripts: the `<sha256>.mdc` cache extension, the `MDROM1`
embedded-ROM trailer, and the `MD_*` environment variables (`MD_MOVIE=`,
`MD_DEBUG=`, …). Renaming any of those must be treated as a format/interface
change, not a cosmetic one.

The SNES core uses its own identifiers so the two platforms can never mix:
the `SNESROM1` embedded-ROM trailer, the `.snc` cache extension, the
`snes_cache/` cache directory, the `ReleaseSNES/` release folder and the
`snesretrotool`/`snestests` binaries (`docs/SNES.md`).

## Prerequisites

- Windows 10 or 11 x64
- Visual Studio 2022 or 2026, **Desktop development with C++**
- CMake 3.25+
- Windows 10/11 SDK (D3D11/D3D12 headers, WASAPI, XInput and `dxc.exe` for
  compiling the DXR/Enhanced DXIL shaders)
- Internet access for the first `compile.bat` run (downloads the NVIDIA DLSS
  SDK v310.9.16 headers, `nvsdk_ngx_s.lib` and `nvngx_dlss.dll` into
  gitignored `third_party/dlss/`). If the download is unavailable the build
  still completes with `RETRO_HAS_DLSS=0`; Classic/Enhanced/DXR work and DLSS
  reports unavailable.

## One-step build

```bat
compile.bat
```

The script:

1. Locates Visual Studio with `vswhere`.
2. Enters the x64 developer environment (`vcvars64.bat`).
3. Downloads any missing NVIDIA DLSS SDK files into `third_party/dlss/` and
   the standalone `7zr.exe` `.7z` extractor into `third_party/7zip/`.
4. Configures CMake (`build/`, x64).
5. Generates `rtx_shaders.lib` by compiling `src/renderer/shaders/*.hlsl`
   with the Windows SDK `dxc.exe`.
6. Builds Release in parallel and copies `nvngx_dlss.dll` next to the hosts
   and `rtxprobe`, and `7zr.exe` next to `retrolauncher`, `retrotool` and
   `snesretrotool` when present.
7. Runs `retrotests.exe`, `snestests.exe` and `psxtests.exe`.

Other modes:

```bat
compile.bat rebuild    :: remove build/ first
compile.bat notest     :: skip tests
```

## Manual build

```bat
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

## Targets

| Target | Description |
|---|---|
| `retrocore` | Recompiler, hardware, runtime (Mega Drive) |
| `retrolauncher` | Win32 launcher + game host (D3D11 Classic, D3D12 Enhanced/RTX, WASAPI/XInput) |
| `retrogame` | Standalone game host copied into the generated `Release/` folder |
| `retrotool` | Headless analysis and diagnostics (Mega Drive) |
| `retrotests` | Automated tests (Mega Drive) |
| `rtx_shaders` | Build-time dxc compilation/embedding of the DXR/Enhanced/blit DXIL shaders |
| `rtxprobe` | Manual D3D12/DXR/DLSS offscreen probe (synthetic scene, BMP capture, profile-switch check; not run by ctest) |
| `snesrtxprobe` | Manual diagnostic: runs a SNES ROM headlessly to a frame and captures the D3D12/DXR/DLSS frame as BMP |
| `snescore` | SNES platform library: container, 65C816 + JIT, PPU/APU/bus/machine, embed/cache identity (`src/core/snes/`) |
| `snesretrotool` | SNES headless diagnostics (`info`/`validate`/`analyze`/`disasm`/`frames`/`run`) |
| `snesgame` | Standalone SNES game host (embedded ROM + `.snc` cache, D3D11/D3D12 output) |
| `snestests` | SNES automated tests (container, 65C816, PPU, JIT/cache/machine, embed, release, cache key) |
| `psxcore` | Experimental PlayStation platform library: ISO9660/CD container, MIPS R3000A + GTE + JIT/cache, GPU/SPU/DMA/timers/CD-ROM/joypad, embed/release (`src/core/psx/`) |
| `psxprobe` | Headless PSX disc/BIOS runner for BMP frames, JIT stats and audio RMS |
| `psxgame` | Standalone PSX game host (embedded `PSXCD100` disc + `.psxc` cache, D3D11/D3D12 output, user BIOS) |
| `psxtests` | PlayStation automated tests (disc, JIT differential, SPU, trailer/release, settings, cache key) |

Windows resource scripts in `resources/` embed `launcher.ico` into
`retrolauncher` (icon id 1) and the generic retro-gamepad `game.ico` into
`retrolauncher` (game window), `retrogame` and `snesgame`
(`resources/snesgame.rc`, and therefore into the generated release exe) as
icon id 2 — there are only these two icons, with no per-game artwork.
Regenerate them with `python tools/make_icons.py`.

## Linking

`retrolauncher` links the project's `retrocore` and `snescore` libraries
(`snescore` only for identifying and displaying SNES ROM headers) plus these
Windows system libraries:

`d3d11 d3d12 dxgi d3dcompiler xinput ole32 uuid comctl32 comdlg32 shell32 uxtheme dwmapi bcrypt`

`retrogame` uses the same renderer/audio/runtime with the static MSVC runtime and
links `d3d11 d3d12 dxgi d3dcompiler xinput ole32 uuid bcrypt`. Recompilation
copies it to `<project root>/Release/<ROM>.exe` with the ROM embedded in an
`MDROM1` trailer, together with the cache, `d3dcompiler_47.dll` and
`nvngx_dlss.dll` when available. An existing `Release/settings.ini` is
preserved; a new one is created from the launcher options only when missing.
No `game.ini` or `lastRomPath` is written into the release folder.

CMake embeds the DXR/Enhanced/blit shader DXIL into `rtx_shaders.lib` using
`dxc.exe`, so no shader files are needed at runtime. With the optional DLSS
SDK present in `third_party/dlss/`, the hosts link `nvsdk_ngx_s.lib` and copy
the proprietary `nvngx_dlss.dll` runtime next to their executables (and release
packaging copies it beside the game exe). Without the SDK the build still
succeeds with `RETRO_HAS_DLSS=0`. The launcher and hosts otherwise use the
static MSVC runtime (`MultiThreaded`), so the VC++ redistributable is not
required.

The SNES core (`snescore`) links no extra libraries; `snesretrotool` and
`snestests` are console targets with the same static runtime. Their release
packaging (`snes/release.*`) writes `ReleaseSNES/<ROM>.exe` with the
`SNESROM1` trailer and `snes_cache/<key>.snc`; `snesgame` (D3D11 + XInput +
common controls/uxtheme/winmm, static MSVC runtime, generic game icon) reads
it, loads `settings.ini` from the release folder, provides the F2 Extras
settings dialog and SNES control bindings, and the launcher creates an initial
`settings.ini` when missing and updates it with the current launcher options
on Start (`docs/SNES_ARCHITECTURE.md`). SNES release packaging also copies
`nvngx_dlss.dll` when present. The experimental PlayStation core
(`psxcore`) similarly links `sha256`/`crc32`/`paths`/`x64` emitter helpers;
`psxgame` links the shared renderer/WASAPI/input/settings dialog and reads the
`PSXCD100` embedded disc trailer, `psx_cache/<key>.psxc` and
`ReleasePSX/<disc stem>.exe`. A 512 KiB user-supplied PSX BIOS is required at
runtime (not packaged); see `docs/PSX.md`. `psxprobe` and `psxtests` are
console targets. The platform-neutral PlayStation HID
report parser lives in `src/common/sony_pad.*` (shared by Mega Drive and SNES
hosts); the generic DirectInput PS-style pad mapping lives in
`src/common/generic_pad.h` and the fallback polling in
`src/renderer/input_device.cpp`; the Mega Drive `applySonyBindings` adapter lives in
`src/core/megadrive/runtime/input.*`, and SNES bindings in `src/core/snes/input.h`.

## Runtime paths

- Default ROM: `<project root>/Shinobi III.bin`
- Settings: `<project root>/settings.ini`
- Launcher ROM state: `<project root>/last_rom.txt` (gitignored; never contains ROM data)
- Archive extraction cache: `<project root>/build/archive_cache/<archive-sha256>/` (gitignored; content-keyed extracted ROM files)
- Cache: `<project root>/cache/<sha256>.mdc`
- SNES cache: `<project root>/snes_cache/` (`.snc` entries; gitignored)
- SNES release: `<project root>/ReleaseSNES/` (`snesgame` builds + `settings.ini`; gitignored)
- Launcher log: `<project root>/build/launcher.log`
- Developer log: `<project root>/build/retrotool.log`
- Screenshots: `<project root>/screenshots/`

The project root is found by walking up from the executable/current directory
looking for `Shinobi III.bin` or `CMakeLists.txt`.

## Troubleshooting

| Symptom | Action |
|---|---|
| `vswhere.exe not found` | Install Visual Studio with C++ tools |
| CMake configure fails | Check CMake version and Windows SDK |
| `retrolauncher.exe` link fails (file locked) | Close running launcher processes, rebuild |
| ROM not detected | Place `Shinobi III.bin` in the project root or use Browse |
| Recompile fails validation | Check the ROM is a valid, unmodified dump; see the log |
| D3D11 initialization fails | Update the GPU driver; verify D3D11 support |
| Audio unavailable | The game continues muted; check the default playback device |
| Cache rejected | Delete `cache/` or use **Clear Cache**; it will recompile |
| Black game screen | Check `Release\game.log` for a `Possible hang` line (guest PC) and replay `Release\input_movie.bin` with `retrotool` `MD_MOVIE=`; see `TESTING.md` |

## Notes for developers

- Bump `kRecompilerCacheVersion` after any generated-code/state/helper ABI change.
- Use `retrotool diff`/`blockdiff`/`diffboot` before trusting JIT changes.
- Keep `/W4` clean; do not add warning suppressions for real issues.
- Do not commit the ROM or generated caches.
