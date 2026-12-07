# Performance

## Targets

- Guest timing: 59.922751 Hz NTSC frame, 128,006 68000 cycles per frame
- Z80: 59,736 cycles per frame
- Audio: 48,000 stereo samples per second
- Presentation: paced to the original frame rate, independent of host refresh

## Measurements

Environment: Windows 11 x64, Visual Studio 2026 Release, no profiler attached.

| Workload | Result | Notes |
|---|---|---|
| Headless Shinobi III, 700 frames | ~455 frames/s host | Includes VDP rendering, Z80 and audio generation, JIT warm-up |
| Headless Shinobi III, 3000 frames | ~900 frames/s in earlier runs | Depends on phase and JIT warmth; current blocker causes reboot loops |
| Static recompilation | 298 blocks, ~54 KB x64 code | From recursive-descent analysis |
| Runtime discovery | 682 blocks, ~139 KB x64 code | After several emulated seconds |
| Cache file | ~64 KB for 298 static blocks | `cache/<sha256>.mdc` |
| Game window before pacing fix | ~66.9 FPS reported | Present loop lacked correct pacing |
| Game window after pacing fix | 59.8–60.0 FPS measured | Title bar counter; paced to 59.92 Hz |

The 66.9 FPS observation was a pacing defect: presentation was not limited to the
guest frame time. The corrected loop schedules frames against an absolute
`QueryPerformanceCounter` timeline and sleeps to the next 1/59.922751 s deadline.

## What is profiled

- `JitStats`: blocks compiled/executed, IR instruction count, x64 bytes, compile
  failures, cache loads, last compile time
- `Machine`: frame count, total cycles, last frame wall time, audio samples,
  dropped audio samples
- `VDP`: control/data/write counts, DMA requests/executions/rejections, last code
- `Z80`: PC, SP, cycles, instruction count, halt/IRQ state
- Window title: measured FPS, output resolution, frame number

## Bottlenecks and remaining work

1. **Compatibility before speed.** The current limit is the unresolved Shinobi III
   context-restore/reboot issue, not host throughput.
2. **VDP rendering.** Sprites are parsed per pixel in the current line renderer.
   A per-line sprite list cache would reduce work on sprite-heavy scenes.
3. **Flags.** Materializing every flag byte after every operation is simple but
   costs host instructions. Keeping flags in host registers is the next large JIT
   optimization.
4. **Memory helpers.** RAM/ROM reads/writes go through C++ helpers. Inline fast
   paths for RAM and ROM would help.
5. **Audio.** YM2612 generation is per-sample and mostly scalar; it is not yet the
   measured bottleneck but will need optimization for accurate FM.

## Method

- `mdtool boot <rom> <frames>` prints wall time, FPS and VDP/Z80 diagnostics.
- `mdtool diffboot` runs two complete machines and reports divergence; it is also
  useful for measuring the interpreter's slower baseline.
- The launcher title bar shows the measured presented FPS.
- No performance claim is made for scenes that have not been reached.
