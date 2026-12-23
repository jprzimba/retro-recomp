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
# Optional third-party SDKs fetched by compile.bat into third_party/dlss.
# ---------------------------------------------------------------------------
set(RETRO_DLSS_ROOT "${CMAKE_SOURCE_DIR}/third_party/dlss" CACHE PATH "NVIDIA DLSS SDK root")
set(RETRO_HAS_DLSS 0)
set(RETRO_DLSS_INCLUDE_DIR "${RETRO_DLSS_ROOT}/include")
set(RETRO_DLSS_LIB "${RETRO_DLSS_ROOT}/lib/Windows_x86_64/x64/nvsdk_ngx_s.lib")
set(RETRO_DLSS_DLL "${RETRO_DLSS_ROOT}/lib/Windows_x86_64/rel/nvngx_dlss.dll")
if(EXISTS "${RETRO_DLSS_INCLUDE_DIR}/nvsdk_ngx.h" AND EXISTS "${RETRO_DLSS_LIB}" AND EXISTS "${RETRO_DLSS_DLL}")
    set(RETRO_HAS_DLSS 1)
    message(STATUS "NVIDIA DLSS SDK: ${RETRO_DLSS_ROOT}")
else()
    message(STATUS "NVIDIA DLSS SDK not found in ${RETRO_DLSS_ROOT}; D3D12/DXR builds without DLSS (run compile.bat to fetch it)")
endif()

# Windows SDK dxc.exe compiles the DXR/DXIL shaders. Prefer PATH, then the
# newest installed Windows 10/11 SDK (compile.bat enters vcvars first).
if(NOT DXC_EXECUTABLE)
    find_program(DXC_EXECUTABLE NAMES dxc)
endif()
if(NOT DXC_EXECUTABLE)
    file(GLOB _retro_dxc_candidates "C:/Program Files (x86)/Windows Kits/10/bin/*/x64/dxc.exe")
    if(_retro_dxc_candidates)
        list(SORT _retro_dxc_candidates)
        list(GET _retro_dxc_candidates -1 _retro_dxc_latest)
        set(DXC_EXECUTABLE "${_retro_dxc_latest}" CACHE FILEPATH "Windows SDK dxc.exe" FORCE)
    endif()
endif()
if(NOT DXC_EXECUTABLE OR NOT EXISTS "${DXC_EXECUTABLE}")
    message(FATAL_ERROR "dxc.exe was not found. Install a Windows 10/11 SDK with the DirectX Shader Compiler (Windows Kits 10 bin x64) or pass -DDXC_EXECUTABLE=<path>.")
endif()
message(STATUS "DirectX Shader Compiler: ${DXC_EXECUTABLE}")

set(RETRO_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${RETRO_GENERATED_DIR}")
set(RETRO_SHADER_GEN_SRC "${RETRO_GENERATED_DIR}/rtx_shaders.cpp")
set(RETRO_SHADER_GEN_HDR "${RETRO_GENERATED_DIR}/rtx_shaders.h")
add_custom_command(
    OUTPUT "${RETRO_SHADER_GEN_SRC}" "${RETRO_SHADER_GEN_HDR}"
    COMMAND "${CMAKE_COMMAND}"
        "-DDXC=${DXC_EXECUTABLE}"
        "-DSHADER_DIR=${CMAKE_SOURCE_DIR}/src/renderer/shaders"
        "-DGEN_DIR=${RETRO_GENERATED_DIR}"
        -P "${CMAKE_SOURCE_DIR}/cmake/generate_shader_embed.cmake"
    DEPENDS
        "${CMAKE_SOURCE_DIR}/src/renderer/shaders/rtx.hlsl"
        "${CMAKE_SOURCE_DIR}/src/renderer/shaders/enhanced.hlsl"
        "${CMAKE_SOURCE_DIR}/src/renderer/shaders/blit.hlsl"
        "${CMAKE_SOURCE_DIR}/cmake/generate_shader_embed.cmake"
    COMMENT "Compiling D3D12/DXR shaders with dxc"
    VERBATIM)
add_library(rtx_shaders STATIC "${RETRO_SHADER_GEN_SRC}" "${RETRO_SHADER_GEN_HDR}")
target_include_directories(rtx_shaders PUBLIC "${RETRO_GENERATED_DIR}")

function(retro_configure_rtx_target target)
    target_sources(${target} PRIVATE
        src/renderer/d3d12_rtx_renderer.cpp
        src/renderer/game_renderer.cpp)
    target_link_libraries(${target} PRIVATE rtx_shaders d3d12)
    target_compile_definitions(${target} PRIVATE RETRO_HAS_DLSS=${RETRO_HAS_DLSS})
    if(RETRO_HAS_DLSS)
        target_include_directories(${target} PRIVATE "${RETRO_DLSS_INCLUDE_DIR}")
        target_link_libraries(${target} PRIVATE "${RETRO_DLSS_LIB}")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${RETRO_DLSS_DLL}" "$<TARGET_FILE_DIR:${target}>/nvngx_dlss.dll"
            COMMENT "Copying nvngx_dlss.dll next to ${target}")
    endif()
endfunction()

# ---------------------------------------------------------------------------
# Optional 7-Zip console extractor fetched by compile.bat into
# third_party/7zip. Windows' bundled tar.exe handles .zip/.rar; .7z needs
# 7zr.exe for LZMA/LZMA2 support. Copy it next to the tools that extract ROM
# archives when present.
# ---------------------------------------------------------------------------
set(RETRO_7ZR_EXE "${CMAKE_SOURCE_DIR}/third_party/7zip/7zr.exe")
if(EXISTS "${RETRO_7ZR_EXE}")
    message(STATUS "7-Zip console extractor: ${RETRO_7ZR_EXE}")
else()
    message(STATUS "7-Zip console extractor not found in third_party/7zip; .7z archive loading disabled until compile.bat fetches it")
endif()

# ---------------------------------------------------------------------------
# Core: recompiler, hardware model, runtime.
# ---------------------------------------------------------------------------
add_library(retrocore STATIC
    src/common/archive.cpp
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
    src/core/megadrive/runtime/save_state.cpp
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
    tests/test_savestate.cpp
    tests/test_z80.cpp
    tests/test_cache.cpp
    tests/test_audio.cpp
    tests/test_rom.cpp
    tests/test_platform_id.cpp
    tests/test_archive.cpp
)
target_link_libraries(retrotests PRIVATE retrocore psxcore)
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
    src/core/snes/save_state.cpp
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
retro_configure_rtx_target(snesgame)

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
    tests/test_snes_savestate.cpp
    tests/test_snes_platform.cpp
)
target_link_libraries(snestests PRIVATE snescore)

add_test(NAME snestests COMMAND snestests)

# ---------------------------------------------------------------------------
# PlayStation core (experimental, separate psxcore library).
# ---------------------------------------------------------------------------
add_library(psxcore STATIC
    src/common/audio_mixer.cpp
    src/common/crc32.cpp
    src/common/paths.cpp
    src/common/sha256.cpp
    src/common/x64/emitter.cpp
    src/core/psx/disc.cpp
    src/core/psx/embedded_rom.cpp
    src/core/psx/release.cpp
    src/core/psx/recompiler/jit.cpp
    src/core/psx/hardware/bios.cpp
    src/core/psx/hardware/bus.cpp
    src/core/psx/hardware/dma.cpp
    src/core/psx/hardware/dma_channel.cpp
    src/core/psx/hardware/expansion.cpp
    src/core/psx/hardware/range.cpp
    src/core/psx/hardware/ram.cpp
    src/core/psx/hardware/gpu/gpu.cpp
    src/core/psx/hardware/gpu/rasterizer.cpp
    src/core/psx/hardware/mdec.cpp
    src/core/psx/hardware/io/cdrom_disk.cpp
    src/core/psx/hardware/io/cdrom_drive.cpp
    src/core/psx/hardware/io/digital_controller.cpp
    src/core/psx/hardware/io/joypad.cpp
    src/core/psx/hardware/io/memory_card.cpp
    src/core/psx/hardware/io/timers.cpp
    src/core/psx/hardware/spu/spu.cpp
    src/core/psx/cpu/cpu.cpp
    src/core/psx/cpu/gte.cpp
    src/core/psx/cpu/instruction.cpp
    src/core/psx/cpu/interrupt.cpp
    src/core/psx/machine.cpp
    src/core/psx/save_state.cpp
)
target_include_directories(psxcore PUBLIC src)
set_property(TARGET psxcore PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(psxprobe tools/psxprobe.cpp)
target_link_libraries(psxprobe PRIVATE psxcore)
set_property(TARGET psxprobe PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(psxgame WIN32
    src/psxgame/main.cpp
    src/common/log.cpp
    src/common/sony_pad.cpp
    src/launcher/settings_dialog.cpp
    src/renderer/d3d11_renderer.cpp
    src/renderer/wasapi_audio.cpp
    src/renderer/input_device.cpp
    resources/psxgame.rc
)
target_link_libraries(psxgame PRIVATE psxcore d3d11 dxgi d3dcompiler xinput dinput8 dxguid
    ole32 uuid comctl32 uxtheme dwmapi winmm)
target_compile_definitions(psxgame PRIVATE RETRO_PROJECT_ROOT="${CMAKE_SOURCE_DIR}")
retro_configure_rtx_target(psxgame)

add_executable(psxtests
    tests/test_main.cpp
    tests/test_psx_disc.cpp
    tests/test_psx_gpu.cpp
    tests/test_psx_jit.cpp
    tests/test_psx_audio.cpp
    tests/test_psx_release.cpp
    tests/test_psx_hardware.cpp
    tests/test_psx_savestate.cpp
)
target_link_libraries(psxtests PRIVATE psxcore)
set_property(TARGET psxtests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_test(NAME psxtests COMMAND psxtests)

# ---------------------------------------------------------------------------
# Master System core (experimental, separate smscore library).
# ---------------------------------------------------------------------------
add_library(smscore STATIC
    src/common/audio_mixer.cpp
    src/common/log.cpp
    src/common/paths.cpp
    src/common/sha256.cpp
    src/core/mastersystem/cpu/z80.cpp
    src/core/mastersystem/embedded_rom.cpp
    src/core/mastersystem/hardware/bus.cpp
    src/core/mastersystem/hardware/vdp.cpp
    src/core/mastersystem/machine.cpp
    src/core/mastersystem/release.cpp
    src/core/mastersystem/rom.cpp
    src/core/mastersystem/sound/psg.cpp
)
target_include_directories(smscore PUBLIC src)

add_executable(smsprobe tools/smsprobe.cpp)
target_link_libraries(smsprobe PRIVATE smscore)

# Development harness for the Z80 frontend (runs zexdoc/zexall CP/M images).
add_executable(z80exer tools/z80exer.cpp)
target_link_libraries(z80exer PRIVATE smscore)

add_executable(smstests
    tests/test_main.cpp
    tests/test_sms_rom.cpp
    tests/test_sms_cpu.cpp
    tests/test_sms_vdp.cpp
    tests/test_sms_machine.cpp
    tests/test_sms_release.cpp
)
target_link_libraries(smstests PRIVATE smscore)
add_test(NAME smstests COMMAND smstests)

add_executable(smsgame WIN32
    src/smsgame/main.cpp
    src/common/log.cpp
    src/common/sony_pad.cpp
    src/launcher/settings_dialog.cpp
    src/renderer/d3d11_renderer.cpp
    src/renderer/wasapi_audio.cpp
    src/renderer/input_device.cpp
    resources/smsgame.rc
)
target_link_libraries(smsgame PRIVATE smscore d3d11 dxgi d3dcompiler xinput dinput8 dxguid
    ole32 uuid comctl32 uxtheme dwmapi winmm)
target_compile_definitions(smsgame PRIVATE RETRO_PROJECT_ROOT="${CMAKE_SOURCE_DIR}")
retro_configure_rtx_target(smsgame)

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
target_link_libraries(retrolauncher PRIVATE retrocore snescore psxcore smscore d3d11 dxgi d3dcompiler
    xinput dinput8 dxguid ole32 uuid comctl32 comdlg32 shell32 uxtheme dwmapi)
target_compile_definitions(retrolauncher PRIVATE RETRO_PROJECT_ROOT="${CMAKE_SOURCE_DIR}")
retro_configure_rtx_target(retrolauncher)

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
retro_configure_rtx_target(retrogame)

# Offscreen D3D12/DXR/DLSS diagnostic probe. Not part of ctest because it needs
# a DXR-capable NVIDIA GPU at runtime; compile.bat builds it for manual checks.
add_executable(rtxprobe
    tools/rtxprobe.cpp
    src/common/log.cpp
    src/common/paths.cpp
    src/renderer/d3d11_renderer.cpp
)
target_link_libraries(rtxprobe PRIVATE d3d11 dxgi d3dcompiler)
target_include_directories(rtxprobe PRIVATE src)
target_compile_definitions(rtxprobe PRIVATE RETRO_PROJECT_ROOT="${CMAKE_SOURCE_DIR}")
retro_configure_rtx_target(rtxprobe)
set_property(TARGET rtxprobe PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Renders a SNES ROM headlessly for N frames and saves the RTX/DLSS frame.
add_executable(snesrtxprobe
    tools/snesrtxprobe.cpp
    src/common/log.cpp
    src/common/paths.cpp
    src/renderer/d3d11_renderer.cpp
)
target_link_libraries(snesrtxprobe PRIVATE snescore d3d11 dxgi d3dcompiler)
target_include_directories(snesrtxprobe PRIVATE src)
target_compile_definitions(snesrtxprobe PRIVATE RETRO_PROJECT_ROOT="${CMAKE_SOURCE_DIR}")
retro_configure_rtx_target(snesrtxprobe)
set_property(TARGET snesrtxprobe PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET rtx_shaders PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set_property(TARGET retrolauncher PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET retrogame PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET retrotool PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET retrotests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET retrocore PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET snescore PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET snesgame PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET snesretrotool PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET snestests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET psxgame PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET psxprobe PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET psxtests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET smscore PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET smsprobe PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET smstests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET z80exer PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET smsgame PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(EXISTS "${RETRO_7ZR_EXE}")
    foreach(_retro_archive_target retrolauncher retrotool snesretrotool)
        add_custom_command(TARGET ${_retro_archive_target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${RETRO_7ZR_EXE}" "$<TARGET_FILE_DIR:${_retro_archive_target}>/7zr.exe"
            COMMENT "Copying 7zr.exe next to ${_retro_archive_target}")
    endforeach()
endif()

