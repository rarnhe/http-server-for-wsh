@echo off
setlocal EnableExtensions EnableDelayedExpansion

rem Windows Batch build script for MinGW-w64 + CMake.
rem - Automatically filters sh.exe directories from PATH (avoids MinGW Makefiles error).
rem - Automatically maps a temporary ASCII subst drive if the repo path contains
rem   non-ASCII characters (e.g. Chinese folder names) to avoid mingw32-make path garbling.
rem
rem Usage:
rem   scripts\build_mingw.bat [mingwBinPath] [buildDirName]

set "DEFAULT_MINGW=C:\Users\h00021454\AppData\Local\Programs\x86_64-16.1.0-release-win32-seh-msvcrt-rt_v14-rev1\mingw64\bin"

set "MINGW_BIN=%~1"
if not defined MINGW_BIN set "MINGW_BIN=%DEFAULT_MINGW%"
if "!MINGW_BIN:~-1!"=="\" set "MINGW_BIN=!MINGW_BIN:~0,-1!"

set "BUILD_DIR=%~2"
if not defined BUILD_DIR set "BUILD_DIR=build-mingw"

for %%I in ("%~dp0..") do set "REPO_DIR=%%~fI"
if not exist "!REPO_DIR!\CMakeLists.txt" set "REPO_DIR=%CD%"
if "!REPO_DIR:~-1!"=="\" set "REPO_DIR=!REPO_DIR:~0,-1!"

rem Keep the repository root as the CMake entry point for all native modules.
if not exist "!REPO_DIR!\src\http-server\WshHttpServer.manifest.in" (
    echo [ERROR] HTTP server module not found under: !REPO_DIR!\src\http-server
    exit /b 1
)

set "GXX_PATH=!MINGW_BIN!\g++.exe"
set "MAKE_PATH=!MINGW_BIN!\mingw32-make.exe"

if not exist "!GXX_PATH!" (
    echo [ERROR] g++.exe not found at: !GXX_PATH!
    exit /b 1
)
if not exist "!MAKE_PATH!" (
    echo [ERROR] mingw32-make.exe not found at: !MAKE_PATH!
    exit /b 1
)

rem Filter out any PATH directory containing sh.exe so CMake MinGW Makefiles succeeds
set "CLEAN_PATH=!MINGW_BIN!"
set "REMAIN=!PATH!"
:path_loop
if not defined REMAIN goto :path_done
for /f "tokens=1* delims=;" %%A in ("!REMAIN!") do (
    set "ENTRY=%%~A"
    set "REMAIN=%%B"
)
if defined ENTRY (
    if not exist "!ENTRY!\sh.exe" (
        set "CLEAN_PATH=!CLEAN_PATH!;!ENTRY!"
    )
)
goto :path_loop
:path_done
set "PATH=!CLEAN_PATH!"

rem Detect non-ASCII characters in REPO_DIR (pure cmd.exe, locale-independent)
set "CHECK=!REPO_DIR!"
for %%C in (a b c d e f g h i j k l m n o p q r s t u v w x y z 0 1 2 3 4 5 6 7 8 9 \ / : . _ - + @ # $) do (
    if defined CHECK set "CHECK=!CHECK:%%C=!"
)
if defined CHECK set "CHECK=!CHECK:(=!"
if defined CHECK set "CHECK=!CHECK:)=!"
if defined CHECK set "CHECK=!CHECK: =!"

set "SUBST_DRIVE="
set "WORK_DIR=!REPO_DIR!"
set "EXIT_CODE=0"

if defined CHECK (
    for %%D in (Z Y X W V U T S R Q P O N M) do (
        if not defined SUBST_DRIVE (
            if not exist "%%D:\" set "SUBST_DRIVE=%%D:"
        )
    )
    if not defined SUBST_DRIVE (
        echo [ERROR] Non-ASCII path detected and no free drive letter is available for subst.
        exit /b 1
    )
    echo [INFO] Non-ASCII path detected: !REPO_DIR!
    echo [INFO] Mapping temporary ASCII drive !SUBST_DRIVE! -^> !REPO_DIR!
    subst !SUBST_DRIVE! "!REPO_DIR!"
    if errorlevel 1 (
        echo [ERROR] subst failed.
        exit /b 1
    )
    set "WORK_DIR=!SUBST_DRIVE!\"
)

pushd "!WORK_DIR!"
if errorlevel 1 (
    echo [ERROR] Failed to enter working directory: !WORK_DIR!
    set "EXIT_CODE=1"
    goto :cleanup
)

rem Remove stale build directory if CMakeCache.txt points to a different path
if exist "!BUILD_DIR!\CMakeCache.txt" (
    set "EXPECTED_HOME=!WORK_DIR:\=/!"
    if "!EXPECTED_HOME:~-1!"=="/" if not "!EXPECTED_HOME:~1,2!"==":/" set "EXPECTED_HOME=!EXPECTED_HOME:~0,-1!"
    findstr /I /C:"CMAKE_HOME_DIRECTORY:INTERNAL=!EXPECTED_HOME!" "!BUILD_DIR!\CMakeCache.txt" >nul 2>&1
    if errorlevel 1 (
        echo [INFO] Removing stale build cache in !BUILD_DIR!...
        rmdir /s /q "!BUILD_DIR!"
    )
)

set "CMAKE_GXX=!GXX_PATH:\=/!"
set "CMAKE_MAKE=!MAKE_PATH:\=/!"

echo [INFO] Configuring with CMake ^(MinGW Makefiles^)...
cmake -S . -B "!BUILD_DIR!" -G "MinGW Makefiles" ^
  -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_CXX_COMPILER="!CMAKE_GXX!" ^
  -DCMAKE_MAKE_PROGRAM="!CMAKE_MAKE!"
if errorlevel 1 (
    set "EXIT_CODE=!errorlevel!"
    echo [ERROR] CMake configure failed with exit code !EXIT_CODE!.
    goto :cleanup
)

echo [INFO] Building with mingw32-make...
cmake --build "!BUILD_DIR!" --parallel
if errorlevel 1 (
    set "EXIT_CODE=!errorlevel!"
    echo [ERROR] CMake build failed with exit code !EXIT_CODE!.
    goto :cleanup
)

echo [OK] Build succeeded:
echo   DLL:      !REPO_DIR!\!BUILD_DIR!\WshHttpServer.dll
echo   Manifest: !REPO_DIR!\!BUILD_DIR!\WshHttpServer.manifest

:cleanup
popd >nul 2>&1
if defined SUBST_DRIVE (
    echo [INFO] Removing temporary drive !SUBST_DRIVE!...
    subst !SUBST_DRIVE! /D >nul 2>&1
)
exit /b !EXIT_CODE!
