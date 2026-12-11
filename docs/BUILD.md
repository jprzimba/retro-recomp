# Build Guide

## Prerequisites

- Windows 10 or 11 x64
- Visual Studio 2022 or 2026, **Desktop development with C++**
- CMake 3.25+
- Windows 10/11 SDK (D3D11, WASAPI, XInput headers and libraries)

## One-step build

```bat
compile.bat
```

The script:

1. Locates Visual Studio with `vswhere`.
2. Enters the x64 developer environment (`vcvars64.bat`).
3. Configures CMake (`build/`, x64).
4. Builds Release in parallel.
5. Runs `mdtests.exe`.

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
| `mdcore` | Recompiler, hardware, runtime |
| `mdlauncher` | Win32 launcher + game host (D3D11/WASAPI/XInput) |
| `mdgame` | Standalone game host copied into the generated `Release/` folder |
| `mdtool` | Headless analysis and diagnostics |
| `mdtests` | Automated tests |

Windows resource scripts in `resources/` embed `launcher.ico` into `mdlauncher`
and `game.ico` into `mdgame` (and therefore into the generated release exe),
plus the per-game icons (`shinobi.ico`, `sonic1.ico`, `sonic2.ico`,
`sonic3.ico`, `sonicknuckles.ico`) that the game window selects by ROM
SHA-256. Regenerate all icons with `python tools/make_icons.py`.

## Linking

`mdlauncher` links only Windows system libraries:

`d3d11 dxgi d3dcompiler xinput ole32 uuid comctl32 comdlg32 shell32 uxtheme dwmapi bcrypt`

`mdgame` uses the same renderer/audio/runtime with the static MSVC runtime and
links `d3d11 dxgi d3dcompiler xinput ole32 uuid bcrypt`. Recompilation copies it
to `<project root>/Release/<ROM>.exe` with the ROM embedded in an `MDROM1`
trailer, together with the cache and `d3dcompiler_47.dll` when available. An
existing `Release/settings.ini` is preserved; a new one is created from the
launcher options only when missing. No `game.ini` or `lastRomPath` is written
into the release folder.

No DLLs need to be copied. The launcher uses the static MSVC runtime
(`MultiThreaded`), so the VC++ redistributable is not required.

## Runtime paths

- Default ROM: `<project root>/Shinobi III.bin`
- Settings: `<project root>/settings.ini`
- Launcher ROM state: `<project root>/last_rom.txt` (gitignored; never contains ROM data)
- Cache: `<project root>/cache/<sha256>.mdc`
- Launcher log: `<project root>/build/launcher.log`
- Developer log: `<project root>/build/mdtool.log`
- Screenshots: `<project root>/screenshots/`

The project root is found by walking up from the executable/current directory
looking for `Shinobi III.bin` or `CMakeLists.txt`.

## Troubleshooting

| Symptom | Action |
|---|---|
| `vswhere.exe not found` | Install Visual Studio with C++ tools |
| CMake configure fails | Check CMake version and Windows SDK |
| `mdlauncher.exe` link fails (file locked) | Close running launcher processes, rebuild |
| ROM not detected | Place `Shinobi III.bin` in the project root or use Browse |
| Recompile fails validation | Check the ROM is a valid, unmodified dump; see the log |
| D3D11 initialization fails | Update the GPU driver; verify D3D11 support |
| Audio unavailable | The game continues muted; check the default playback device |
| Cache rejected | Delete `cache/` or use **Clear Cache**; it will recompile |
| Black game screen | Check `Release\game.log` for a `Possible hang` line (guest PC) and replay `Release\input_movie.bin` with `mdtool` `MD_MOVIE=`; see `TESTING.md` |

## Notes for developers

- Bump `kRecompilerCacheVersion` after any generated-code/state/helper ABI change.
- Use `mdtool diff`/`blockdiff`/`diffboot` before trusting JIT changes.
- Keep `/W4` clean; do not add warning suppressions for real issues.
- Do not commit the ROM or generated caches.
