@echo off
rem ============================================================
rem  BuildProject.bat - GAM300-CROWDCRUSH (Unreal Engine 5.8)
rem
rem  Compiles the editor target (Gam300Editor) with the editor
rem  closed. Needed after changes Live Coding can't apply: new
rem  module dependencies in Gam300.Build.cs, fragment / USTRUCT
rem  layout changes, new UDeveloperSettings pages.
rem
rem  Usage:  BuildProject.bat [Development or DebugGame] [/N]
rem            Development   default configuration
rem            DebugGame     unoptimised game code, for debugging
rem            /N            dry run - show the build command only
rem            /H            show this help
rem
rem  The engine is found in this order (first one that exists):
rem    1. UE_PATH environment variable (engine root folder)
rem    2. Epic Games Launcher install for the .uproject's
rem       EngineAssociation version (registry)
rem    3. Source build registered under that EngineAssociation
rem    4. %ProgramFiles%\Epic Games\UE_<version>
rem ============================================================

setlocal EnableDelayedExpansion
rem Saved before the options are parsed: shift moves %0 along with the options
set "ROOT=%~dp0"
set "SELF=%~nx0"
cd /d "%ROOT%"

set "CONFIG=Development"
set "DRY=0"

:parseargs
if "%~1"=="" goto endparse
set "MATCHED=0"
if /i "%~1"=="Development" ( set "CONFIG=Development" & set "MATCHED=1" )
if /i "%~1"=="DebugGame"   ( set "CONFIG=DebugGame"   & set "MATCHED=1" )
if /i "%~1"=="/N"          ( set "DRY=1"              & set "MATCHED=1" )
if /i "%~1"=="/?"          goto usage
if /i "%~1"=="/H"          goto usage
if "!MATCHED!"=="0" (
    echo Unknown option: %~1
    echo.
    goto usage
)
shift
goto parseargs
:endparse

rem Double-clicked from Explorer: keep the window open at the end so the result can be read
set "PAUSE_AT_END=0"
echo !CMDCMDLINE! | findstr /i /c:"!SELF!" >nul && set "PAUSE_AT_END=1"

rem --- The project file next to this script ---
set "PROJECT_PATH="
for %%u in ("!ROOT!*.uproject") do (
    set "PROJECT_PATH=%%~fu"
    set "TARGET=%%~nu"
)
if not defined PROJECT_PATH (
    echo ERROR: no .uproject file found in
    echo        %CD%
    echo This script must sit in the Unreal project root.
    set "RC=1"
    goto finish
)
rem Editor target of the project's game module, e.g. Gam300Editor
set "TARGET=!TARGET!Editor"

rem --- Engine version from "EngineAssociation": "5.8", ---
rem (a plain for splits on spaces and commas, and %%~x drops the quotes)
set "VERSION="
for /f "tokens=2 delims=:" %%v in ('findstr /c:"EngineAssociation" "!PROJECT_PATH!"') do (
    for %%x in (%%v) do set "VERSION=%%~x"
)
if not defined VERSION (
    echo ERROR: no EngineAssociation in !PROJECT_PATH!
    set "RC=1"
    goto finish
)

rem --- Find the engine ---
set "ENGINE="
set "TRIED="
call :tryengine "%UE_PATH%"

if not defined ENGINE (
    set "REGDIR="
    for /f "tokens=2,*" %%a in ('reg query "HKLM\SOFTWARE\EpicGames\Unreal Engine\!VERSION!" /v InstalledDirectory 2^>nul ^| findstr /i "InstalledDirectory"') do set "REGDIR=%%b"
    call :tryengine "!REGDIR!"
)

if not defined ENGINE (
    set "REGDIR="
    for /f "tokens=2,*" %%a in ('reg query "HKCU\Software\Epic Games\Unreal Engine\Builds" /v "!VERSION!" 2^>nul ^| findstr /i /c:"!VERSION!"') do set "REGDIR=%%b"
    call :tryengine "!REGDIR!"
)

if not defined ENGINE call :tryengine "%ProgramFiles%\Epic Games\UE_!VERSION!"

if not defined ENGINE (
    echo ERROR: Unreal Engine !VERSION! not found. Looked in:
    echo !TRIED!
    echo Install it, or set UE_PATH to the engine folder.
    set "RC=1"
    goto finish
)

rem --- The editor locks the module DLLs (and Live Coding blocks the editor target) ---
tasklist /fi "imagename eq UnrealEditor.exe" /nh 2>nul | find /i "UnrealEditor.exe" >nul
if not errorlevel 1 (
    if "!DRY!"=="1" (
        echo WARNING: Unreal Editor is running - close it before building for real.
        echo.
    ) else (
        echo ERROR: Unreal Editor is running. Close it ^(every open project^) and run this again.
        set "RC=1"
        goto finish
    )
)

set "BUILD_BAT=!ENGINE!\Engine\Build\BatchFiles\Build.bat"

echo ============================================================
echo  Building !TARGET! Win64 !CONFIG!
echo  Project: !PROJECT_PATH!
echo  Engine:  !ENGINE!
echo ============================================================
echo.

if "!DRY!"=="1" (
    echo [dry-run] would run:
    echo "!BUILD_BAT!" !TARGET! Win64 !CONFIG! "-Project=!PROJECT_PATH!" -WaitMutex
    set "RC=0"
    goto finish
)

set "STARTED=%TIME%"
call "!BUILD_BAT!" !TARGET! Win64 !CONFIG! "-Project=!PROJECT_PATH!" -WaitMutex
set "RC=!ERRORLEVEL!"

echo.
echo ============================================================
if "!RC!"=="0" (
    echo  Build succeeded. Started !STARTED!, finished !TIME!.
    echo  The project can be opened now.
) else (
    echo  Build FAILED ^(exit code !RC!^). Scroll up for the first error.
    echo  If UBT complains about Gam300.uproject, check its "Plugins"
    echo  list for an entry with two "Name" keys ^(a bad merge^).
)
echo ============================================================

:finish
if "!PAUSE_AT_END!"=="1" pause
exit /b !RC!


rem ------------------------------------------------------------
rem Accept %1 as the engine root if Build.bat exists in it, which
rem proves it is an engine folder and not just a path that exists.
:tryengine
if "%~1"=="" exit /b 0
set "TRIED=!TRIED!    %~1"
if exist "%~1\Engine\Build\BatchFiles\Build.bat" set "ENGINE=%~1"
exit /b 0

rem ------------------------------------------------------------
:usage
echo Usage:  BuildProject.bat [Development or DebugGame] [/N]
echo.
echo   Development  Default configuration.
echo   DebugGame    Unoptimised game code, for debugging.
echo   /N           Dry run. Show the build command, build nothing.
echo   /H           This help. (/? also works)
echo.
echo   Close Unreal Editor first. Set UE_PATH to use a specific engine.
exit /b 0
