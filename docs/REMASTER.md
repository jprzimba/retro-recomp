# Graphics profiles, D3D12/DXR ray tracing and DLSS

**Status: implemented experimental renderer; the SNES platform and the new
Enhanced/RTX presentation paths remain experimental and are not part of a
platform support claim.** Classic presentation remains the default D3D11 pixel
path and its output is unchanged.

This document covers the shared host-rendering path for both the Mega Drive
and SNES cores. `docs/REMASTER.md` is the only document for the new profiles,
the scene G-buffer and the D3D12/DXR/DLSS integration.

## Graphics profiles

`PresentationSettings::graphicsProfile` (`src/common/game_settings.h`) persists
as `graphicsProfile=` in `settings.ini`:

| Value | Profile | Implementation today |
|---|---|---|
| 0 | **Classic** | Default. Existing D3D11 pixel-sharp 2D frame, FXAA / Smooth+CAS / CRT / bloom settings unchanged. The scene metadata is not read. |
| 1 | **Enhanced** | D3D12 compute shader relights the reconstructed 2.5D scene from the depth/coverage metadata. Uses DLSS when requested and available; falls back to native-resolution output otherwise. |
| 2 | **RTX Remastered** | D3D12 + DXR ray tracing. Rebuilds a height-field BLAS/TLAS from the scene metadata every frame and traces primary rays plus secondary shadow, ambient-occlusion and reflection rays. Uses DLSS when requested and available. |

The profile is selectable in the launcher Video settings, the SNES in-game
Extras dialog (F2) and the Mega Drive in-game Extras menu. Loading clamps
unknown values to Classic; older settings files without the key default to
Classic. Changing the profile in-game re-creates the renderer backend on the
same window; Classic uses D3D11, Enhanced/RTX use D3D12. If D3D12 cannot be
created the game falls back to D3D11 Classic with a log warning. If DXR is not
available on the adapter, RTX Remastered falls back to the Enhanced compute
path. If DLSS is unavailable, the same renderer draws at native output
resolution.

The Classic D3D11 post filters (`antiAliasing`, bloom/CRT/sharpen arguments)
are intentionally not applied by the D3D12 Enhanced/RTX path; those profiles
use DLSS (or native-resolution blitting) instead.

## DLSS mode

`PresentationSettings::dlssMode` persists as `dlssMode=`:

| Value | Mode | Meaning |
|---|---|---|
| 0 | Off | No NGX/DLSS call; render at output resolution. |
| 1 | Auto | Default. DLSS Quality when DLSS is available and profile is Enhanced/RTX. |
| 2 | Quality | `NVSDK_NGX_PerfQuality_Value_MaxQuality`. |
| 3 | Balanced | `NVSDK_NGX_PerfQuality_Value_Balanced`. |
| 4 | Performance | `NVSDK_NGX_PerfQuality_Value_MaxPerf`. |
| 5 | Ultra Performance | `NVSDK_NGX_PerfQuality_Value_UltraPerformance`. |
| 6 | DLAA | `NVSDK_NGX_PerfQuality_Value_DLAA` (native internal resolution). |

Classic ignores `dlssMode`. On an unsupported system or with the SDK missing,
the mode is logged as unavailable and the renderer continues without DLSS.

DLSS integration details:

- Official NVIDIA DLSS SDK `v310.9.16` (NGX API) is used through its static
  loader library `nvsdk_ngx_s.lib` and `nvngx_dlss.dll`.
- `compile.bat` downloads the required public headers, `nvsdk_ngx_s.lib`,
  `nvngx_dlss.dll` and `LICENSE.txt` from `NVIDIA/DLSS` tag `v310.9.16` into
  `third_party/dlss/` (gitignored) when missing. CMake detects that directory;
  without it the build still succeeds with `RETRO_HAS_DLSS=0` and DLSS disabled
  at runtime.
- CMake copies `nvngx_dlss.dll` next to `retrolauncher`, `retrogame`,
  `snesgame` and `rtxprobe`; Mega Drive/SNES release packaging also copies it
  beside the packaged game executable when available.
- Initialization uses `NVSDK_NGX_D3D12_Init_with_ProjectID` with the CUSTOM
  engine type and then queries `NVSDK_NGX_Parameter_SuperSampling_Available`.
- Internal render dimensions come from `NGX_DLSS_GET_OPTIMAL_SETTINGS` for
  the chosen mode and actual output (window/backbuffer) size; e.g. at Quality
  a 1280x720 output renders internally at 853x480 (NGX recommendation).
- Inputs are LDR `R8G8B8A8_UNORM` color, linear `R32_FLOAT` depth
  (near=0, far=1; no DepthInverted flag), and `R16G16_FLOAT` screen-space
  motion vectors in render pixels. The frame is jittered with a Halton(2,3)
  sequence in render-pixel space; the shader samples `uv - jitter/dims`, which
  matches the DLSS sample convention where the projection offset shifts the
  image right by `+jitter`, and the same offsets are passed as
  `InJitterOffsetX/Y`. `InReset` is set after feature creation/resize.
- `SceneMetadata` motion is content motion (previous -> current); the shaders
  negate and scale it to render pixels for DLSS's current -> previous motion
  vector convention.
- The D3D12 renderer synchronizes resource states around the NGX call
  (inputs `ALL_SHADER_RESOURCE`, output `UNORDERED_ACCESS`), then blits the
  upscaled `R8G8B8A8_UNORM` output into the `BGRA8` swap chain. The blit pass
  applies a light 5-tap unsharp mask only when the source is DLSS output
  (`sharpness=0.35`) to restore pixel-art edge crispness; native-resolution
  blits are not sharpened.
- Not implemented: DLSS Frame Generation (requires RTX 40-series or newer;
  this was developed/tested on an RTX 3060 12 GB), DLSS Ray Reconstruction,
  and NVIDIA Reflex. No support for those is claimed.

## Scene G-buffer (`SceneMetadata`)

`src/common/scene_metadata.h` defines a platform-neutral per-pixel record
exported alongside every emulated framebuffer:

- `layer`: top visible layer id (`Layer0`..`Layer3`, `Object`, `Backdrop`).
  SNES maps `Layer0-3` to BG1-BG4; Mega Drive maps `Layer0/1/2` to plane
  A/plane B/window.
- `depth`: 0 nearest .. 255 backdrop, derived from the renderer's evaluated
  priority/score for the pixel.
- `layers`: bitmask of every active layer that produced an opaque pixel at
  this position (including lower-priority layers hidden behind the top layer),
  plus the backdrop bit when the backdrop is visible.
- `flags`: `Opaque`, `ColorMath`, `Half`, `Shadow`, `Highlight`, `Window`.
- `motionX/motionY`: signed screen-space motion of the content in source pixels
  since the previous rendered frame (previous -> current). SNES fills these
  from per-scanline BG scroll register deltas; Mega Drive fills them from
  per-line HScroll/VScroll deltas for planes A/B. Object, affine and window
  motion stays zero/approximate. The D3D12 shaders negate this vector and scale
  it to render pixels for DLSS (which expects current -> previous motion).

`SnesFramebuffer::scene` (256x224) and `FrameBuffer::scene` (320x224) own the
metadata. `SnesPpu::render` and `Vdp::renderLine` fill it while producing the
classic pixels; `Machine::runFrame` resets the Mega Drive scene each frame.
Classic rendering never reads it, so existing pixel output/tests are unchanged.

The D3D12 renderer uploads the same 320x224 staging pixels plus a staged
320x224 packed copy of `SceneMetadata` (SNES scene data is placed at stage
x=32; Mega Drive scene data is placed at x=0, including H32's centred active
rect). Each frame the host uploads both; the D3D12 renderer waits for the
previous frame, packs the scene into a `StructuredBuffer<uint2>` and builds a
`160x112`-cell maximum grid mesh (at most 2x2 source pixels per cell). The
cell depth is box-filtered over a 2-pixel radius before computing height
(`z = 0.08 + smoothedHeight * 0.45`), which keeps a real 2.5D relief surface
without turning every sprite/text outline into a steep dark-halo cliff. DLSS
depth is exported from the layer depth metadata (`0.05 + 0.90 * depth / 255`,
near=0), separate from the smoothed geometry height.

## D3D12/DXR implementation

Source files:

- `src/renderer/d3d12_rtx_renderer.h/.cpp`: D3D12 device, flip-model swap
  chain, root signatures, embedded-DXIL pipelines, upload buffers, DXR
  BLAS/TLAS, DLSS feature, readback helper.
- `src/renderer/game_renderer.h/.cpp`: host-facing facade that selects D3D11
  Classic or D3D12 Enhanced/RTX, falls back on failure, and re-creates the
  backend on profile changes.
- `src/renderer/shaders/rtx.hlsl`: DXR library (`lib_6_3`) with `RayGen`,
  `ClosestHit` and `Miss`.
- `src/renderer/shaders/enhanced.hlsl`: compute shader (`cs_6_0`) for
  Enhanced relighting and depth/motion output.
- `src/renderer/shaders/blit.hlsl`: full-screen triangle VS/PS copy to the
  swap chain.
- `cmake/generate_shader_embed.cmake`: invokes the Windows SDK `dxc.exe` at
  build time and embeds the DXIL blobs into `rtx_shaders.lib`, so release
  executables need no shader files.

RTX Remastered frame path:

1. Upload source pixels and packed scene metadata; build the height-field
   grid vertex/index buffers on upload-heap memory.
2. Build a bottom-level acceleration structure over the grid and a one-instance
   top-level acceleration structure with `PREFER_FAST_BUILD`. Geometry culling
   is disabled so reflected/secondary rays also hit backfaces.
3. `DispatchRays` at the DLSS internal/rendered resolution. Each ray
   generation thread traces a primary orthographic ray inside the active
   picture rect, samples the source color at the hit's reconstructed source
   pixel, and writes color (`u0`), layer depth (`u1`) and source-scroll motion
   vectors (`u2`).
4. On a hit, the shader traces:
   - a directional shadow ray toward the key light,
   - two short hemisphere AO rays,
   - one specular reflection ray for front/object layers (roughness < 0.80).
   The shading combine is intentionally subtle (`0.96 + 0.10 * NdotL`, soft
   shadow/AO terms, low-weight reflections) so the original pixel-art palette
   and brightness remain dominant instead of being darkened by height-field
   edges.
5. If DLSS is active, `NGX_D3D12_EVALUATE_DLSS_EXT` upscales the internal
   targets into the full output-size `R8G8B8A8_UNORM` target. A full-screen
   triangle then blits that target (with the light sharpen above) or the
   native color target (when DLSS is off) to the BGRA8 swap chain.

Enhanced frame path uses the same uploads, descriptors and DLSS inputs, but
dispatches `EnhancedCS` instead: it computes analytic normals from depth
neighbor differences, applies subtle key-light/rim shading, darkens/lightens
using the metadata shadow/highlight flags and writes the same color/depth/MV
targets. It is a D3D12 path but does no DXR.

`rtxprobe` (`tools/rtxprobe.cpp`) is a manual diagnostic that creates a hidden
window, renders a synthetic layered 2.5D scene with real `SceneMetadata`,
exercises D3D12/DXR/DLSS, captures the final RGBA8 target and writes a BMP. Its
`--switch-test` option also exercises the live GameRenderer profile switches
(RTX -> Classic -> RTX). `snesrtxprobe` (`tools/snesrtxprobe.cpp`) runs a real
SNES ROM headlessly to a target frame and captures the D3D12/DXR/DLSS result
to a BMP, which is useful for comparing real-game frames without screen
capture. Both are built by `compile.bat` but are not part of `ctest` because
they require a DXR-capable GPU and the downloaded DLSS runtime. The game window
title reports the source/output chain (for example
`256x224 -> 1280x720 (DLSS 853x480)` or `... (Classic)`).

Both presentation backends use a `DXGI_SWAP_EFFECT_FLIP_DISCARD` swap chain.
The D3D11 Classic renderer originally used the legacy blt-model
(`DXGI_SWAP_EFFECT_DISCARD`); switching from D3D12 DXR/DLSS back to Classic
returned `S_OK` from `Present` but the window stayed frozen on the last D3D12
frame. Re-creating the D3D11 swap chain with `CreateSwapChainForHwnd` and
flip-discard matches the D3D12 presentation model and fixes the live
RTX -> Classic transition. `GameRenderer` also handles fullscreen and rolls
back to the previous backend if a switch fails, and D3D11 `Present` failures
are logged. Closing a Mega Drive game window exits immediately without an
"Exit the game?" confirmation dialog.

## Verification evidence

Environment: Windows 10 19045 x64, NVIDIA GeForce RTX 3060 12 GB (driver
reported DXR tier 1.1), Windows SDK 10.0.26100 `dxc.exe`, NVIDIA DLSS SDK
`v310.9.16` fetched by `compile.bat`.

- `rtxprobe --frames 4 --out rtx_dlss.bmp` (RTX Remastered, DLSS Auto):
  - `D3D12: raytracing tier 11` (tier 1.1)
  - `D3D12: DLSS feature created (853x480 -> 1280x720, mode 1)`
  - `raytracing=1 dlss=1 render=853x480 output=1280x720`
  - captured 1280x720 non-black BMP with the synthetic scene, DXR shadows/AO/
    reflections visible and DLSS output captured from `dlssOutput`.
- `rtxprobe --dlss off`: `raytracing=1 dlss=0`, captured DXR frame.
- `rtxprobe --enhanced`: `raytracing=0 dlss=1 render=853x480 -> 1280x720`.
- `rtxprobe --switch-test`: RTX Remastered/DLSS -> Classic D3D11 -> RTX
  Remastered/DLSS all initialize and present successfully.
- `snesrtxprobe "roms/Donkey Kong Country (U) (V1.2) [!].smc" 4160 --dlss quality`
  rendered the real frame 4160 at 1280x720 with DXR tier 1.1 and DLSS Quality
  (853x480 internal) and wrote a BMP; the output preserves the pixel-art scene
  brightness with subtle relief lighting instead of the earlier dark halos.
- Packaged SNES host smoke run: `snesretrotool convert "roms/F-ZERO (E).smc"`
  packaged a ReleaseSNES build; with `settings.ini` `graphicsProfile=2`,
  `dlssMode=1` it logged `D3D12: adapter NVIDIA GeForce RTX 3060`, DXR tier
  1.1, DLSS feature 853x480 -> 1280x720, ran 189 frames and closed with exit
  code 0 and no renderer errors. This only checks the host/renderer wiring; it
  is not a new compatibility claim for the game.
- Live profile switch smoke test on packaged DKC and Mega Drive Sonic (with
  VSync, maximized window and WASAPI audio enabled): RTX Remastered + DLSS
  Quality switched to Classic through the F2 dialog and the presented window
  kept updating at ~60 FPS (window captures at consecutive seconds differed in
  the game area, not just the title bar; frames e.g. 422 -> 698 for DKC and
  captured Sonic intro frames advanced through the title screen). `GameRenderer`
  also rolls back to the previous backend if a switch fails and logs D3D11
  `Present` failures instead of silently leaving a stale frame.
- Automated suites: `snestests` 121 tests, `retrotests` 173 tests, `ctest`
  2/2 pass (`test_snes_ppu.cpp` scene metadata, `test_vdp.cpp` scene metadata,
  `test_settings.cpp` profile/DLSS persistence).

## Known limitations

- `SceneMetadata` stores one top visible layer's depth plus coverage bits; it
  does not store per-layer color or per-layer depth textures. DXR reflections
  therefore sample the composite frame as texture color across the height
  relief, not separate albedo/normal/roughness materials from a full 3D scene.
- The height field uses 2x2-pixel cells and the depth of the top visible
  pixel; it is a 2.5D reconstruction, not a game-specific 3D remaster.
- Sprite/object and affine-mode motion vectors are currently zero; SNES mode
  7 and Mega Drive per-tile/line scroll only contribute their BG/VDP scroll
  deltas. This can make DLSS temporal accumulation less accurate on sprite
  motion.
- DLSS from a 320x224 pixel-art source is inherently softer than Classic's
  nearest pixel scaling at the same window size; Quality mode at 1280x720
  renders internally at 853x480 and the blit applies a light unsharp pass to
  recover edge crispness. DLAA renders internally at output resolution.
- Only the top visible layer's depth is available; it is box-filtered so thin
  outlines do not become steep cliffs, which also means very small sprites
  have only gentle height relief. DXR effects are subtle by design so the
  original art remains readable.
- The RTX/Enhanced path does not consume the Classic D3D11 post filter options
  (FXAA, Smooth+Sharp, CRT, bloom). `antiAliasing` still applies to Classic.
- DXR acceleration structures are rebuilt every frame (a simple height-field
  refit/update path would be an optimization).
- DLSS Frame Generation, DLSS Ray Reconstruction and Reflex are not
  implemented; Frame Generation also requires RTX 40-series or newer hardware.
- Existing SNES/Mega Drive compatibility, JIT and cache rules are unchanged;
  the D3D12 renderer only consumes the exported framebuffer and scene metadata.
