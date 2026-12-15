# Performance

**Scope.** All measurements below are for the Sega Mega Drive platform
(Shinobi III workload, Windows x64 host). Future retro platforms are
measured separately when implemented; no number here is transferred to them.

## Targets

- Guest timing: 59.922751 Hz NTSC frame, 128,006 68000 cycles per frame
- Z80: 59,736 cycles per frame
- Audio: 48,000 stereo samples per second
- Presentation: paced to the original frame rate, independent of host refresh

## Measurements

Environment: Windows 11 x64, Visual Studio 2026 Release, no profiler attached.

| Workload | Result | Notes |
|---|---|---|
| Headless Shinobi III, 12,000 frames with rendering | ~238 frames/s host | Intro/title/gameplay; 3,535 blocks, ~663 KB x64 |
| Headless Shinobi III, 2,000 frames with rendering | ~370-420 frames/s host | Text/menu scenes; JIT warm |
| Headless Shinobi III, 16,000 frames without rendering | ~1,700 frames/s | CPU/hardware only (`MD_NO_RENDER`) |
| Static recompilation | 298 blocks, ~54 KB x64 code | From recursive-descent analysis |
| Runtime discovery | 3,535 blocks, ~663 KB x64 code | After ~12,000 frames |
| Cache file | ~64 KB for 298 static blocks | `cache/<sha256>.mdc` |
| Game window before pacing fix | ~66.9 FPS reported | Present loop lacked correct pacing |
| Game window after pacing fix | 59.8-60.0 FPS measured | Title bar counter; paced to 59.92 Hz |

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

1. **Compatibility before speed.** The current limit is the garbled compressed
   background artwork, not host throughput.
2. **VDP rendering.** The line renderer is already ~2-4x faster than the guest
   frame budget. It still evaluates the window and hscroll per pixel; those can be
   hoisted when needed.
3. **Flags.** Materializing every flag byte after every operation is simple but
   costs host instructions. Keeping flags in host registers is the next large JIT
   optimization.
4. **Memory helpers.** RAM/ROM reads/writes go through C++ helpers. Inline fast
   paths for RAM and ROM would help.
5. **Audio.** YM2612 generation is per-sample and mostly scalar; it is not yet the
   measured bottleneck but will need optimization for accurate FM.

## Method

- `retrotool boot <rom> <frames>` prints wall time, FPS and VDP/Z80 diagnostics.
- `retrotool diffboot` runs two complete machines and reports divergence; it is also
  useful for measuring the interpreter's slower baseline.
- The launcher title bar shows the measured presented FPS.
- No performance claim is made for scenes that have not been reached.
