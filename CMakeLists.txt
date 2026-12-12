cmake_minimum_required(VERSION 3.25)
project(MegaDriveNativeRecompilerLauncher VERSION 0.1.0 LANGUAGES CXX)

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
add_library(mdcore STATIC
    src/common/crc32.cpp
    src/common/log.cpp
    src/common/paths.cpp
    src/common/embedded_rom.cpp
    src/common/game_release.cpp
    src/common/game_id.cpp
    src/common/rom.cpp
    src/common/sha256.cpp

    src/recompiler/m68k/decoder.cpp
    src/recompiler/m68k/disasm.cpp
    src/recompiler/m68k/analysis.cpp
    src/recompiler/m68k/state.cpp

    src/recompiler/ir/ir.cpp
    src/recompiler/ir/ir_builder.cpp
    src/recompiler/ir/ir_interp.cpp
    src/recompiler/ir/optimizer.cpp

    src/recompiler/x64/emitter.cpp
    src/recompiler/x64/codegen.cpp
    src/recompiler/jit.cpp
    src/recompiler/cache.cpp
    src/recompiler/recompiler.cpp

    src/hardware/memory/bus.cpp
    src/hardware/vdp/vdp.cpp
    src/hardware/dma/dma.cpp
    src/hardware/controllers/controllers.cpp
    src/hardware/audio/ym2612.cpp
    src/hardware/audio/psg.cpp
    src/hardware/audio/audio_mixer.cpp
    src/hardware/z80/z80.cpp

    src/runtime/machine.cpp
    src/runtime/framebuffer.cpp
    src/runtime/input.cpp
    src/runtime/sony_pad.cpp
    src/runtime/game_mods.cpp
)
target_include_directories(mdcore PUBLIC src)
target_link_libraries(mdcore PUBLIC bcrypt)

# ---------------------------------------------------------------------------
# Headless diagnostics tool.
# ---------------------------------------------------------------------------
add_executable(mdtool tools/mdtool.cpp)
target_link_libraries(mdtool PRIVATE mdcore)
target_compile_definitions(mdtool PRIVATE MD_PROJECT_ROOT="${CMAKE_SOURCE_DIR}")
# The tool's command dispatcher keeps many command scopes alive in one frame;
# a larger stack keeps deep recompilation calls comfortable.
target_link_options(mdtool PRIVATE /STACK:8000000)

# ---------------------------------------------------------------------------
# Automated tests.
# ---------------------------------------------------------------------------
add_executable(mdtests
    tests/test_main.cpp
    tests/test_m68k_decoder.cpp
    tests/test_m68k_interp.cpp
    tests/test_m68k_jit.cpp
    tests/test_ir.cpp
    tests/test_x64.cpp
    tests/test_vdp.cpp
    tests/test_settings.cpp
    tests/test_game_release.cpp
    tests/test_embedded_rom.cpp
    tests/test_controllers.cpp
    tests/test_sony_pad.cpp
    tests/test_sram.cpp
    tests/test_z80.cpp
    tests/test_cache.cpp
    tests/test_audio.cpp
    tests/test_rom.cpp
)
target_link_libraries(mdtests PRIVATE mdcore)
target_compile_definitions(mdtests PRIVATE MD_PROJECT_ROOT="${CMAKE_SOURCE_DIR}")

enable_testing()
add_test(NAME mdtests COMMAND mdtests)

# ---------------------------------------------------------------------------
# Windows launcher, D3D11 renderer and WASAPI audio.
# ---------------------------------------------------------------------------
add_executable(mdlauncher WIN32
    src/launcher/main.cpp
    src/launcher/launcher_ui.cpp
    src/launcher/settings_dialog.cpp
    src/launcher/game_host.cpp
    src/renderer/d3d11_renderer.cpp
    src/renderer/wasapi_audio.cpp
    src/renderer/input_device.cpp
    resources/mdlauncher.rc
)
target_link_libraries(mdlauncher PRIVATE mdcore d3d11 dxgi d3dcompiler
    xinput ole32 uuid comctl32 comdlg32 shell32 uxtheme dwmapi)
target_compile_definitions(mdlauncher PRIVATE MD_PROJECT_ROOT="${CMAKE_SOURCE_DIR}")

# Standalone game executable copied into the per-ROM Release folder. It has no
# launcher/recompiler UI: it reads game.ini and settings.ini from its own folder.
add_executable(mdgame WIN32
    src/game/main.cpp
    src/launcher/settings_dialog.cpp
    src/launcher/game_host.cpp
    src/renderer/d3d11_renderer.cpp
    src/renderer/wasapi_audio.cpp
    src/renderer/input_device.cpp
    resources/mdgame.rc
)
target_link_libraries(mdgame PRIVATE mdcore d3d11 dxgi d3dcompiler xinput ole32 uuid
    comctl32 uxtheme dwmapi)
target_compile_definitions(mdgame PRIVATE MD_PROJECT_ROOT="${CMAKE_SOURCE_DIR}")

set_property(TARGET mdlauncher PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET mdgame PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET mdtool PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET mdtests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET mdcore PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

