cmake_minimum_required(VERSION 3.25)
project(RetroRecomp VERSION 0.1.0 LANGUAGES CXX)

if(WIN32)
    enable_language(RC)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /permissive- /Zc:preprocessor /utf-8 /EHsc)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
    add_compile_options(/wd4201)
else()
    add_compile_options(-Wall -Wextra -Wno-unused-parameter)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
endif()

# ---------------------------------------------------------------------------
# Core: recompiler, hardware model, runtime.
# ---------------------------------------------------------------------------
add_library(retrocore STATIC
    src/common/audio_mixer.cpp
    src/common/crc32.cpp
    src/common/log.cpp
    src/common/paths.cpp
    src/core/megadrive/embedded_rom.cpp
    src/core/megadrive/game_release.cpp
    src/core/megadrive/game_id.cpp
    src/common/platform_id.cpp
    src/core/megadrive/rom.cpp
    src/common/sha256.cpp

    src/core/megadrive/recompiler/m68k/decoder.cpp
    src/core/megadrive/recompiler/m68k/disasm.cpp
    src/core/megadrive/recompiler/m68k/analysis.cpp
    src/core/megadrive/recompiler/m68k/state.cpp

    src/core/megadrive/recompiler/ir/ir.cpp
    src/core/megadrive/recompiler/ir/ir_builder.cpp
    src/core/megadrive/recompiler/ir/ir_interp.cpp
    src/core/megadrive/recompiler/ir/optimizer.cpp

    src/common/x64/emitter.cpp
    src/core/megadrive/recompiler/x64/codegen.cpp
    src/core/megadrive/recompiler/jit.cpp
    src/core/megadrive/recompiler/cache.cpp
    src/core/megadrive/recompiler/recompiler.cpp

    src/core/megadrive/hardware/memory/bus.cpp
    src/core/megadrive/hardware/vdp/vdp.cpp
    src/core/megadrive/hardware/dma/dma.cpp
    src/core/megadrive/hardware/controllers/controllers.cpp
    src/core/megadrive/hardware/audio/ym2612.cpp
    src/core/megadrive/hardware/audio/psg.cpp
    src/core/megadrive/hardware/z80/z80.cpp

    src/core/megadrive/runtime/machine.cpp
    src/core/megadrive/runtime/framebuffer.cpp
    src/core/megadrive/runtime/input.cpp
    src/common/sony_pad.cpp
    src/core/megadrive/runtime/game_mods.cpp
)
target_include_directories(retrocore PUBLIC src)
target_link_libraries(retrocore PUBLIC bcrypt)

# ---------------------------------------------------------------------------
# Headless diagnostics tool.
# ---------------------------------------------------------------------------
add_executable(retrotool tools/retrotool.cpp)
target_link_libraries(retrotool PRIVATE retrocore)
target_compile_definitions(retrotool PRIVATE RETRO_PROJECT_ROOT="${CMAKE_SOURCE_DIR}")
# The tool's command dispatcher keeps many command scopes alive in one frame;
# a larger stack keeps deep recompilation calls comfortable.
target_link_options(retrotool PRIVATE /STACK:8000000)

# ---------------------------------------------------------------------------
# Automated tests.
# ---------------------------------------------------------------------------
add_executable(retrotests
    tests/test_main.cpp
    tests/test_m68k_decoder.cpp
    tests/test_m68k_interp.cpp
    tests/test_m68k_jit.cpp
    tests/test_ir.cpp
    tests/test_x64.cpp
    tests/test_vdp.cpp
    tests/test_settings.cpp
    tests/test_presentation.cpp
    tests/test_game_release.cpp
    tests/test_embedded_rom.cpp
    tests/test_controllers.cpp
    tests/test_sony_pad.cpp
    tests/test_sram.cpp
    tests/test_z80.cpp
    tests/test_cache.cpp
    tests/test_audio.cpp
    tests/test_rom.cpp
    tests/test_platform_id.cpp
)
target_link_libraries(retrotests PRIVATE retrocore)
target_compile_definitions(retrotests PRIVATE RETRO_PROJECT_ROOT="${CMAKE_SOURCE_DIR}")

enable_testing()
add_test(NAME retrotests COMMAND retrotests)

# ---------------------------------------------------------------------------
# SNES core (separate from the Mega Drive retrocore; additive only).
# ---------------------------------------------------------------------------
# The SNES platform keeps its own ROM container, embedded-ROM trailer
# (SNESROM1), cache keying (.snc) and tooling so the Mega Drive core, caches
# and Release folder are untouched (AGENTS.md §5, §8).
add_library(snescore STATIC
    src/common/audio_mixer.cpp
    src/common/crc32.cpp
    src/common/paths.cpp
    src/common/sha256.cpp
    src/common/x64/emitter.cpp
    src/core/snes/apu.cpp
    src/core/snes/apu/spc700.cpp
    src/core/snes/apu/dsp.cpp
    src/core/snes/bus.cpp
    src/core/snes/cx4.cpp
    src/core/snes/dsp1.cpp
    src/core/snes/gsu.cpp
    src/core/snes/sdd1.cpp
    src/core/snes/cpu/analysis.cpp
    src/core/snes/cpu/decoder.cpp
    src/core/snes/cpu/disasm.cpp
    src/core/snes/cpu/interp.cpp
    src/core/snes/embedded_rom.cpp
    src/core/snes/machine.cpp
    src/core/snes/patches.cpp
    src/core/snes/ppu.cpp
    src/core/snes/recompiler/ir.cpp
    src/core/snes/recompiler/jit.cpp
    src/core/snes/recompiler/recompiler.cpp
    src/core/snes/release.cpp
    src/core/snes/rom.cpp
    src/core/snes/cache.cpp
    src/core/snes/game_id.cpp
)
target_include_directories(snescore PUBLIC src)

add_executable(snesretrotool tools/snesretrotool.cpp)
target_link_libraries(snesretrotool PRIVATE snescore)

add_executable(snesgame WIN32
    src/snesgame/main.cpp
    src/common/log.cpp
    src/common/sony_pad.cpp
    src/launcher/settings_dialog.cpp
    src/renderer/d3d11_renderer.cpp
    src/renderer/wasapi_audio.cpp
    src/renderer/input_device.cpp
    resources/snesgame.rc
)
target_link_libraries(snesgame PRIVATE snescore d3d11 dxgi d3dcompiler xinput dinput8 dxguid
    ole32 uuid comctl32 uxtheme dwmapi winmm)
target_compile_definitions(snesgame PRIVATE RETRO_PROJECT_ROOT="${CMAKE_SOURCE_DIR}")

add_executable(snestests
    tests/test_main.cpp
    tests/test_snes_rom.cpp
    tests/test_snes_cpu.cpp
    tests/test_snes_ppu.cpp
    tests/test_snes_sdd1.cpp
    tests/test_snes_cx4.cpp
    tests/test_snes_dsp1.cpp
    tests/test_snes_gsu.cpp
    tests/test_snes_jit.cpp
    tests/test_snes_audio.cpp
    tests/test_snes_platform.cpp
)
target_link_libraries(snestests PRIVATE snescore)

add_test(NAME snestests COMMAND snestests)

# ---------------------------------------------------------------------------
# Windows launcher, D3D11 renderer and WASAPI audio.
# ---------------------------------------------------------------------------
add_executable(retrolauncher WIN32
    src/launcher/main.cpp
    src/launcher/launcher_ui.cpp
    src/launcher/settings_dialog.cpp
    src/launcher/game_host.cpp
    src/renderer/d3d11_renderer.cpp
    src/renderer/wasapi_audio.cpp
    src/renderer/input_device.cpp
    resources/retrolauncher.rc
)
# The launcher identifies the console of the selected ROM, so it links the
# SNES core as well to display the SNES container header. Recompilation stays
# Mega Drive-only until the SNES pipeline exists (docs/ROADMAP.md Phase 9).
target_link_libraries(retrolauncher PRIVATE retrocore snescore d3d11 dxgi d3dcompiler
    xinput dinput8 dxguid ole32 uuid comctl32 comdlg32 shell32 uxtheme dwmapi)
target_compile_definitions(retrolauncher PRIVATE RETRO_PROJECT_ROOT="${CMAKE_SOURCE_DIR}")

# Standalone game executable copied into the per-ROM Release folder. It has no
# launcher/recompiler UI: it reads game.ini and settings.ini from its own folder.
add_executable(retrogame WIN32
    src/game/main.cpp
    src/launcher/settings_dialog.cpp
    src/launcher/game_host.cpp
    src/renderer/d3d11_renderer.cpp
    src/renderer/wasapi_audio.cpp
    src/renderer/input_device.cpp
    resources/retrogame.rc
)
target_link_libraries(retrogame PRIVATE retrocore d3d11 dxgi d3dcompiler xinput dinput8 dxguid
    ole32 uuid comctl32 uxtheme dwmapi)
target_compile_definitions(retrogame PRIVATE RETRO_PROJECT_ROOT="${CMAKE_SOURCE_DIR}")

set_property(TARGET retrolauncher PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET retrogame PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET retrotool PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET retrotests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET retrocore PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET snescore PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET snesgame PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET snesretrotool PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET snestests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

