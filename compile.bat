@echo off
setlocal EnableExtensions EnableDelayedExpansion
rem ---------------------------------------------------------------------------
rem Retro Recomp Launcher - Windows build script
rem
rem Usage:
rem   compile.bat            Configure (if needed) and build Release, then test
rem   compile.bat rebuild    Delete the build directory and build from scratch
rem   compile.bat notest     Build without running tests
rem
rem Requires: Visual Studio 2022/2026 with the C++ workload and CMake 3.25+.
rem compile.bat automatically downloads the NVIDIA DLSS SDK headers/runtime
rem (pin v310.9.16) into third_party\dlss when missing; an offline machine can
rem still build Enhanced/DXR without DLSS.
rem The original ROM is NOT required to build. It is required to run the game.
rem ---------------------------------------------------------------------------

cd /d "%~dp0"

set "MODE=%~1"
set "BUILD_DIR=build"
set "CONFIG=Release"
set "RUN_TESTS=1"
if /I "%MODE%"=="notest" set "RUN_TESTS=0"
if /I "%MODE%"=="rebuild" (
    echo [1/4] Removing existing build directory...
    if exist "%BUILD_DIR%" rmdir /s /q "%BUILD_DIR%"
)

rem --- Locate Visual Studio and enter the x64 developer environment ----------
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" set "VSWHERE=%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo ERROR: vswhere.exe not found. Install Visual Studio with the C++ workload.
    exit /b 1
)

for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%I"
if not defined VSPATH (
    echo ERROR: Visual Studio C++ tools were not found.
    exit /b 1
)

set "VCVARS=%VSPATH%\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
    echo ERROR: vcvars64.bat not found at "%VCVARS%".
    exit /b 1
)

echo [2/4] Using Visual Studio: %VSPATH%
call "%VCVARS%" >nul
if errorlevel 1 (
    echo ERROR: Failed to initialize the Visual Studio environment.
    exit /b 1
)

where cmake >nul 2>nul
if errorlevel 1 (
    echo ERROR: cmake was not found on PATH.
    exit /b 1
)

rem --- Fetch optional NVIDIA DLSS SDK into third_party/dlss ---------------
rem The SDK is not committed to this repository. compile.bat downloads the
rem headers, x64 static loader library and nvngx_dlss.dll into the standard
rem local dependency directory so the D3D12/DLSS path builds out of the box.
rem If the download is unavailable (offline build), CMake still builds the
rem D3D12/DXR renderer without DLSS.
set "DLSS_TAG=v310.9.16"
set "DLSS_RAW=https://raw.githubusercontent.com/NVIDIA/DLSS/%DLSS_TAG%"
set "DLSS_ROOT=%~dp0third_party\dlss"
echo [deps] Checking NVIDIA DLSS SDK in "%DLSS_ROOT%"...
call :ensure_file "%DLSS_RAW%/include/nvsdk_ngx.h" "%DLSS_ROOT%\include\nvsdk_ngx.h"
if errorlevel 1 goto :dlss_download_warning
call :ensure_file "%DLSS_RAW%/include/nvsdk_ngx_defs.h" "%DLSS_ROOT%\include\nvsdk_ngx_defs.h"
if errorlevel 1 goto :dlss_download_warning
call :ensure_file "%DLSS_RAW%/include/nvsdk_ngx_params.h" "%DLSS_ROOT%\include\nvsdk_ngx_params.h"
if errorlevel 1 goto :dlss_download_warning
call :ensure_file "%DLSS_RAW%/include/nvsdk_ngx_helpers.h" "%DLSS_ROOT%\include\nvsdk_ngx_helpers.h"
if errorlevel 1 goto :dlss_download_warning
call :ensure_file "%DLSS_RAW%/include/nvsdk_ngx_helpers_d3d.h" "%DLSS_ROOT%\include\nvsdk_ngx_helpers_d3d.h"
if errorlevel 1 goto :dlss_download_warning
call :ensure_file "%DLSS_RAW%/include/nvsdk_ngx_helpers_cuda.h" "%DLSS_ROOT%\include\nvsdk_ngx_helpers_cuda.h"
if errorlevel 1 goto :dlss_download_warning
call :ensure_file "%DLSS_RAW%/lib/Windows_x86_64/x64/nvsdk_ngx_s.lib" "%DLSS_ROOT%\lib\Windows_x86_64\x64\nvsdk_ngx_s.lib"
if errorlevel 1 goto :dlss_download_warning
call :ensure_file "%DLSS_RAW%/lib/Windows_x86_64/rel/nvngx_dlss.dll" "%DLSS_ROOT%\lib\Windows_x86_64\rel\nvngx_dlss.dll"
if errorlevel 1 goto :dlss_download_warning
call :ensure_file "%DLSS_RAW%/LICENSE.txt" "%DLSS_ROOT%\LICENSE.txt"
if errorlevel 1 goto :dlss_download_warning
goto :deps_done

:dlss_download_warning
echo WARNING: NVIDIA DLSS SDK could not be downloaded. Building the D3D12/DXR
echo          path without DLSS. Check your network connection and rerun
echo          compile.bat to enable DLSS.
:deps_done

rem --- Fetch the small 7-Zip console extractor for .7z ROM archives --------
rem Windows' bundled tar.exe extracts .zip/.rar, but it lacks the LZMA/LZMA2
rem codecs needed by .7z archives. 7zr.exe is the standalone public-domain
rem 7-Zip console extractor (about 600 KB); it is copied next to the launcher
rem and tools by CMake. If the download fails, .zip/.rar still work.
set "SEVENZIP_ROOT=%~dp0third_party\7zip"
echo [deps] Checking 7-Zip console extractor in "%SEVENZIP_ROOT%"...
call :ensure_file "https://www.7-zip.org/a/7zr.exe" "%SEVENZIP_ROOT%\7zr.exe"
if errorlevel 1 echo WARNING: 7zr.exe could not be downloaded; .7z ROM archives will be unavailable until it is placed in third_party\7zip.

rem --- Configure ------------------------------------------------------------
rem Always re-run CMake so newly downloaded third_party/dlss files (and any
rem CMakeLists.txt changes) are picked up by an existing build directory.
echo [3/4] Configuring CMake...
cmake -S . -B "%BUILD_DIR%" -A x64
if errorlevel 1 (
    echo CMake configuration failed.
    exit /b 1
)

rem --- Build ---------------------------------------------------------------
echo Building %CONFIG%...
cmake --build "%BUILD_DIR%" --config %CONFIG% --parallel
if errorlevel 1 (
    echo Build failed.
    exit /b 1
)

rem Keep the DLSS runtime beside the hosts even when CMake considered the
rem executables up to date (for example after a manual third_party refresh).
if exist "%DLSS_ROOT%\lib\Windows_x86_64\rel\nvngx_dlss.dll" (
    if exist "%BUILD_DIR%\%CONFIG%" copy /y "%DLSS_ROOT%\lib\Windows_x86_64\rel\nvngx_dlss.dll" "%BUILD_DIR%\%CONFIG%\nvngx_dlss.dll" >nul
)

echo.
echo Build succeeded:
echo   Launcher : %BUILD_DIR%\%CONFIG%\retrolauncher.exe
echo   Tools    : %BUILD_DIR%\%CONFIG%\retrotool.exe
echo   Tests    : %BUILD_DIR%\%CONFIG%\retrotests.exe
echo   Probe    : %BUILD_DIR%\%CONFIG%\rtxprobe.exe %BUILD_DIR%\%CONFIG%\snesrtxprobe.exe (D3D12/DXR/DLSS self-tests)
echo   SNES     : %BUILD_DIR%\%CONFIG%\snescore.lib %BUILD_DIR%\%CONFIG%\snesretrotool.exe %BUILD_DIR%\%CONFIG%\snestests.exe
echo   PSX      : %BUILD_DIR%\%CONFIG%\psxcore.lib %BUILD_DIR%\%CONFIG%\psxgame.exe %BUILD_DIR%\%CONFIG%\psxprobe.exe %BUILD_DIR%\%CONFIG%\psxtests.exe
echo.
echo Place a legally obtained Sega Mega Drive ROM (for example "Shinobi III.bin")
echo in the project root or select one in the launcher. ROMs are not distributed.

if "%RUN_TESTS%"=="1" (
    echo [4/4] Running tests...
    "%BUILD_DIR%\%CONFIG%\retrotests.exe"
    if errorlevel 1 (
        echo Mega Drive tests failed.
        exit /b 1
    )
    "%BUILD_DIR%\%CONFIG%\snestests.exe"
    if errorlevel 1 (
        echo SNES tests failed.
        exit /b 1
    )
    "%BUILD_DIR%\%CONFIG%\psxtests.exe"
    if errorlevel 1 (
        echo PlayStation tests failed.
        exit /b 1
    )
) else (
    echo [4/4] Tests skipped.
)

endlocal
exit /b 0

:ensure_file
if exist "%~2" exit /b 0
for %%D in ("%~2") do if not exist "%%~dpD" mkdir "%%~dpD"
echo   downloading %~nx2
curl.exe -fsSL --retry 3 --retry-delay 2 -o "%~2" "%~1"
if errorlevel 1 (
    if exist "%~2" del /f /q "%~2"
    exit /b 1
)
exit /b 0

