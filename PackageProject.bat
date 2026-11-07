@echo off
rem ============================================================
rem  PackageProject.bat - GAM300-CROWDCRUSH (Unreal Engine 5.8)
rem
rem  Builds, cooks and packages the game into a standalone
rem  Windows .exe (RunUAT BuildCookRun).
rem
rem  Usage:  PackageProject.bat [Development or Release] [/O folder] [/C] [/N]
rem            Development   logs, console and debug views; for testing
rem            Release       Shipping configuration: optimised, no console,
rem                          no debug views, no .pdb files; for handing out
rem            /O folder     output folder (default: Packaged\<config>
rem                          next to this script)
rem            /C            clean build: rebuild and recook everything
rem            /N            dry run - show the command only
rem            /H            show this help
rem
rem  With no configuration given (e.g. double-clicked) it asks.
rem
rem  The editor may stay open: the game target is built separately
rem  and the editor isn't recompiled while it runs. Close it if the
rem  C++ changed since it was last built, so the cooker is current.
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

set "CONFIG="
set "OUTDIR="
set "CLEAN=0"
set "DRY=0"

:parseargs
if "%~1"=="" goto endparse
set "MATCHED=0"
if /i "%~1"=="Development" ( set "CONFIG=Development" & set "MATCHED=1" )
if /i "%~1"=="Dev"         ( set "CONFIG=Development" & set "MATCHED=1" )
if /i "%~1"=="Release"     ( set "CONFIG=Shipping"    & set "MATCHED=1" )
if /i "%~1"=="Shipping"    ( set "CONFIG=Shipping"    & set "MATCHED=1" )
if /i "%~1"=="/C"          ( set "CLEAN=1"            & set "MATCHED=1" )
if /i "%~1"=="/N"          ( set "DRY=1"              & set "MATCHED=1" )
if /i "%~1"=="/?"          goto usage
if /i "%~1"=="/H"          goto usage
if /i "%~1"=="/O" (
    if "%~2"=="" (
        echo /O needs a folder.
        echo.
        call :usage
        exit /b 1
    )
    set "OUTDIR=%~f2"
    set "MATCHED=1"
    shift
)
if "!MATCHED!"=="0" (
    echo Unknown option: %~1
    echo.
    call :usage
    exit /b 1
)
shift
goto parseargs
:endparse

rem Double-clicked from Explorer: keep the window open at the end so the result can be read
set "PAUSE_AT_END=0"
echo !CMDCMDLINE! | findstr /i /c:"!SELF!" >nul && set "PAUSE_AT_END=1"

rem --- No configuration on the command line: ask ---
if not defined CONFIG (
    echo ============================================================
    echo  Package the game for Windows
    echo ============================================================
    echo.
    echo   1  Development  - logs, console and debug views; for testing
    echo   2  Release      - Shipping build; optimised, for handing out
    echo   Q  Quit
    echo.
    choice /c 12Q /n /m "Choose 1, 2 or Q: "
    if errorlevel 3 (
        set "RC=0"
        goto finish
    )
    if errorlevel 2 ( set "CONFIG=Shipping" ) else ( set "CONFIG=Development" )
    echo.
)

if "!CONFIG!"=="Shipping" ( set "LABEL=Release" ) else ( set "LABEL=Development" )
if not defined OUTDIR set "OUTDIR=!ROOT!Packaged\!LABEL!"

rem --- The project file next to this script ---
set "PROJECT_PATH="
for %%u in ("!ROOT!*.uproject") do (
    set "PROJECT_PATH=%%~fu"
    set "GAME=%%~nu"
)
if not defined PROJECT_PATH (
    echo ERROR: no .uproject file found in
    echo        %CD%
    echo This script must sit in the Unreal project root.
    set "RC=1"
    goto finish
)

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

set "UAT=!ENGINE!\Engine\Build\BatchFiles\RunUAT.bat"

rem --- Command-line flags ---
set "FLAGS=-platform=Win64 -clientconfig=!CONFIG! -build -cook -stage -pak -archive"
set "FLAGS=!FLAGS! -utf8output -unattended -noP4"

rem The editor locks its DLLs (and Live Coding blocks the editor target):
rem cook with the editor binaries as they are instead of rebuilding them.
set "EDITOR_OPEN=0"
tasklist /fi "imagename eq UnrealEditor.exe" /nh 2>nul | find /i "UnrealEditor.exe" >nul
if not errorlevel 1 (
    set "EDITOR_OPEN=1"
    set "FLAGS=!FLAGS! -nocompileeditor"
)

rem Release: ship the UE prerequisites installer, leave the .pdb files out
if "!CONFIG!"=="Shipping" set "FLAGS=!FLAGS! -prereqs -nodebuginfo"

if "!CLEAN!"=="1" set "FLAGS=!FLAGS! -clean"

echo ============================================================
echo  Packaging !GAME! for Windows - !LABEL! ^(!CONFIG!^)
echo  Project: !PROJECT_PATH!
echo  Engine:  !ENGINE!
echo  Output:  !OUTDIR!\Windows
if "!EDITOR_OPEN!"=="1" (
    echo  Note:    Unreal Editor is open - the editor itself won't be
    echo           rebuilt. If the C++ changed since it was built, close
    echo           it and run this again, or the cook may use old code.
)
if "!CLEAN!"=="1" echo  Clean:   yes - everything is rebuilt and recooked
echo ============================================================
echo.

if "!DRY!"=="1" (
    echo [dry-run] would run:
    echo "!UAT!" BuildCookRun "-project=!PROJECT_PATH!" !FLAGS! "-archivedirectory=!OUTDIR!"
    set "RC=0"
    goto finish
)

set "STARTED=%TIME%"
call "!UAT!" BuildCookRun "-project=!PROJECT_PATH!" !FLAGS! "-archivedirectory=!OUTDIR!"
set "RC=!ERRORLEVEL!"

echo.
echo ============================================================
if "!RC!"=="0" (
    echo  Packaging succeeded. Started !STARTED!, finished !TIME!.
    echo  Game: !OUTDIR!\Windows\!GAME!.exe
    echo  Hand out the whole Windows folder, not just the .exe.
) else (
    echo  Packaging FAILED ^(exit code !RC!^). Scroll up for the first
    echo  "Error:" line. The full log is in
    echo  %APPDATA%\Unreal Engine\AutomationTool\Logs
    echo  If UBT complains about Gam300.uproject, check its "Plugins"
    echo  list for an entry with two "Name" keys ^(a bad merge^).
)
echo ============================================================

:finish
if "!PAUSE_AT_END!"=="1" pause
exit /b !RC!


rem ------------------------------------------------------------
rem Accept %1 as the engine root if RunUAT.bat exists in it, which
rem proves it is an engine folder and not just a path that exists.
:tryengine
if "%~1"=="" exit /b 0
set "TRIED=!TRIED!    %~1"
if exist "%~1\Engine\Build\BatchFiles\RunUAT.bat" set "ENGINE=%~1"
exit /b 0

rem ------------------------------------------------------------
:usage
echo Usage:  PackageProject.bat [Development or Release] [/O folder] [/C] [/N]
echo.
echo   Development  Logs, console and debug views; for testing.
echo   Release      Shipping build: optimised, no console, no debug
echo                views, no .pdb files; for handing out.
echo   /O folder    Output folder. Default: Packaged\^<config^> here.
echo   /C           Clean build: rebuild and recook everything.
echo   /N           Dry run. Show the command, package nothing.
echo   /H           This help. (/? also works)
echo.
echo   With no configuration given it asks. Set UE_PATH to use a
echo   specific engine.
exit /b 0
