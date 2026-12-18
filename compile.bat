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

rem --- Configure ------------------------------------------------------------
if not exist "%BUILD_DIR%\CMakeCache.txt" (
    echo [3/4] Configuring CMake...
    cmake -S . -B "%BUILD_DIR%" -A x64
    if errorlevel 1 (
        echo CMake configuration failed.
        exit /b 1
    )
) else (
    echo [3/4] Using existing CMake configuration.
)

rem --- Build ---------------------------------------------------------------
echo Building %CONFIG%...
cmake --build "%BUILD_DIR%" --config %CONFIG% --parallel
if errorlevel 1 (
    echo Build failed.
    exit /b 1
)

echo.
echo Build succeeded:
echo   Launcher : %BUILD_DIR%\%CONFIG%\retrolauncher.exe
echo   Tools    : %BUILD_DIR%\%CONFIG%\retrotool.exe
echo   Tests    : %BUILD_DIR%\%CONFIG%\retrotests.exe
echo   SNES     : %BUILD_DIR%\%CONFIG%\snescore.lib %BUILD_DIR%\%CONFIG%\snesretrotool.exe %BUILD_DIR%\%CONFIG%\snestests.exe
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
) else (
    echo [4/4] Tests skipped.
)

endlocal
exit /b 0

