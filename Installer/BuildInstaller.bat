@echo off
rem ============================================================
rem  BuildInstaller.bat - makes the Windows installer (Inno Setup 7 or 6)
rem  from a game packaged by PackageProject.bat.
rem
rem  Usage:  BuildInstaller.bat [Release or Development] [version]
rem            Release       Packaged\Release\Windows (default)
rem            Development   Packaged\Development\Windows
rem            version       e.g. 1.0.0 (default: today's date)
rem
rem  Output: Packaged\Installer\CrowdCrush-Setup-<version>.exe
rem
rem  Inno Setup is found through INNO_PATH (its folder), then the
rem  usual install folders, then PATH.
rem ============================================================

setlocal EnableDelayedExpansion
set "HERE=%~dp0"

set "CONFIG=Release"
if /i "%~1"=="Development" set "CONFIG=Development"
if /i "%~1"=="Dev"         set "CONFIG=Development"
if /i "%~1"=="Shipping"    set "CONFIG=Release"

set "DEFINES=/DConfig=!CONFIG!"
if not "%~2"=="" set "DEFINES=!DEFINES! /DAppVersion=%~2"

set "ISCC="
if defined INNO_PATH if exist "%INNO_PATH%\ISCC.exe" set "ISCC=%INNO_PATH%\ISCC.exe"
if not defined ISCC for %%v in (7 6) do (
    if not defined ISCC if exist "%ProgramFiles%\Inno Setup %%v\ISCC.exe" set "ISCC=%ProgramFiles%\Inno Setup %%v\ISCC.exe"
    if not defined ISCC if exist "%ProgramFiles(x86)%\Inno Setup %%v\ISCC.exe" set "ISCC=%ProgramFiles(x86)%\Inno Setup %%v\ISCC.exe"
    if not defined ISCC if exist "%LOCALAPPDATA%\Programs\Inno Setup %%v\ISCC.exe" set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup %%v\ISCC.exe"
)
if not defined ISCC for %%i in (ISCC.exe) do if not "%%~$PATH:i"=="" set "ISCC=%%~$PATH:i"
if not defined ISCC (
    echo ERROR: Inno Setup 7 or 6 not found. Install it from https://jrsoftware.org/isdl.php
    echo        or set INNO_PATH to the folder that holds ISCC.exe.
    exit /b 1
)

if not exist "!HERE!..\Packaged\!CONFIG!\Windows\Gam300.exe" (
    echo ERROR: no packaged game in Packaged\!CONFIG!\Windows.
    echo        Run PackageProject.bat !CONFIG! first.
    exit /b 1
)

echo Building the !CONFIG! installer with !ISCC!
"!ISCC!" !DEFINES! "!HERE!CrowdCrush.iss"
set "RC=!ERRORLEVEL!"
if "!RC!"=="0" (
    echo.
    echo Installer written to Packaged\Installer
) else (
    echo.
    echo Inno Setup FAILED ^(exit code !RC!^).
)
exit /b !RC!
