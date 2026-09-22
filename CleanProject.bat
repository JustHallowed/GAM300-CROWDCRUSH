@echo off
rem ============================================================
rem  CleanProject.bat - GAM300-CROWDCRUSH (Unreal Engine 5.8)
rem
rem  Deletes generated build / temporary / cache files, leaving
rem  only what is required to open the project.
rem
rem  Usage:  CleanProject.bat [/N] [/Y]
rem            /N    dry run - list what would be removed, delete nothing
rem            /Y    skip the confirmation prompt
rem            /H    show this help
rem ============================================================

setlocal EnableDelayedExpansion
cd /d "%~dp0"

set "DRY=0"
set "ASSUMEYES=0"
set "FAILED=0"

:parseargs
if "%~1"=="" goto endparse
set "MATCHED=0"
if /i "%~1"=="/N"   ( set "DRY=1"       & set "MATCHED=1" )
if /i "%~1"=="/Y"   ( set "ASSUMEYES=1" & set "MATCHED=1" )
if /i "%~1"=="/?"   goto usage
if /i "%~1"=="/H"   goto usage
if "!MATCHED!"=="0" (
    echo Unknown option: %~1
    echo.
    goto usage
)
shift
goto parseargs
:endparse

rem --- Safety guard: refuse to run anywhere that is not the project root ---
if not exist "*.uproject" (
    echo ERROR: no .uproject file found in
    echo        %CD%
    echo.
    echo This script must sit in the Unreal project root, next to the
    echo .uproject file. Nothing was deleted.
    exit /b 1
)

echo ============================================================
echo  Cleaning Unreal project
echo  %CD%
echo ============================================================
echo.
echo These will be REMOVED (all regenerated automatically):
echo     Binaries\            compiled game/editor DLLs
echo     Intermediate\        object files, generated headers, UBT temp
echo     DerivedDataCache\    cooked/derived asset cache
echo     Saved\               logs, autosaves, local editor prefs, staged builds
echo     .vs\                 Visual Studio IntelliSense database
echo     Plugins\*\Binaries, Plugins\*\Intermediate
echo     *.sln *.slnx          generated VS solution files
echo     stray *.suo *.sdf *.opensdf *.VC.db *.VC.opendb .vsconfig
echo.
echo These will be KEPT (required to open the project):
echo     *.uproject, Config\, Content\, Source\, Plugins\ source,
echo     .git\, .gitignore, .gitattributes, README.md
echo.

if "!DRY!"=="1" echo *** DRY RUN - nothing will actually be deleted ***
if "!DRY!"=="1" echo.

if "!ASSUMEYES!"=="0" if "!DRY!"=="0" (
    set "ANS="
    set /p "ANS=Proceed? [y/N] "
    if /i not "!ANS!"=="y" (
        echo Aborted. Nothing was deleted.
        exit /b 1
    )
    echo.
)

call :freespace BEFORE

echo Removing directories...
call :nukedir "Binaries"
call :nukedir "Intermediate"
call :nukedir "DerivedDataCache"
call :nukedir "Saved"
call :nukedir ".vs"

if exist "Plugins\" (
    for /d /r "Plugins" %%d in (Binaries Intermediate) do call :nukedir "%%d"
)

echo.
echo Removing stray generated files...
call :nukefiles "*.sln"
call :nukefiles "*.slnx"
call :nukefiles "*.suo"
call :nukefiles "*.sdf"
call :nukefiles "*.opensdf"
call :nukefiles "*.VC.db"
call :nukefiles "*.VC.opendb"
call :nukefiles ".vsconfig"

call :freespace AFTER

echo.
echo ============================================================
if "!DRY!"=="1" (
    echo  Dry run complete - nothing was deleted.
    echo  Re-run without /N to actually clean.
    goto :report_end
)
if "!FAILED!"=="1" (
    echo  Finished WITH ERRORS - some files were locked.
    echo  Close Unreal Editor and Visual Studio, then re-run.
) else (
    echo  Clean complete.
)
call :freed
echo.
echo  Next steps:
echo    1. Right-click Gam300.uproject and choose
echo       "Generate Visual Studio project files"
echo    2. Open the project. The first launch recompiles shaders and
echo       rebuilds the DDC, so expect it to be slow once.
:report_end
echo ============================================================
exit /b 0


rem ------------------------------------------------------------
:nukedir
if not exist "%~1\" exit /b 0
if "!DRY!"=="1" (
    echo   [dry-run] would remove  %~1
    exit /b 0
)
echo   removing  %~1
rd /s /q "%~1" 2>nul
if exist "%~1\" (
    echo   ** FAILED: %~1 is in use - close Unreal Editor / Visual Studio
    set "FAILED=1"
)
exit /b 0

rem ------------------------------------------------------------
rem Delete files matching a pattern - ONE AT A TIME, after confirming
rem each hit's real extension.
rem
rem Why: cmd wildcards match 8.3 short names as well as long names.
rem "Gam300.slnx" has the short name GAM300~1.SLN, so a bare
rem "del *.sln" deletes it too - verified, it wipes every .slnx in the
rem folder. Keeping the check means each file is reported under the
rem pattern that really matches it, and stops a pattern like *.sdf from
rem reaching an unrelated *.sdfx.
:nukefiles
setlocal EnableDelayedExpansion
set "_pat=%~1"
set "_want=%~x1"
for /f "delims=" %%f in ('dir /b /a-d "!_pat!" 2^>nul') do (
    if /i "%%~xf"=="!_want!" (
        if "!DRY!"=="1" (
            echo   [dry-run] would delete  %%f
        ) else (
            echo   deleting  %%f
            del /f /q "%%f" 2>nul
        )
    )
)
endlocal
exit /b 0

rem ------------------------------------------------------------
rem Free space on the project's drive, in whole MB (string math,
rem because set /a is 32-bit and byte counts overflow it).
:freespace
set "_raw="
for /f "tokens=3" %%a in ('dir /-c "%~d0\" 2^>nul ^| findstr /c:"bytes free"') do set "_raw=%%a"
set "%~1="
if "!_raw!"=="" exit /b 0
if not "!_raw:~6!"=="" ( set "%~1=!_raw:~0,-6!" ) else ( set "%~1=0" )
exit /b 0

rem ------------------------------------------------------------
:freed
if "!BEFORE!"=="" exit /b 0
if "!AFTER!"=="" exit /b 0
set /a "DELTA=!AFTER!-!BEFORE!" 2>nul
if not defined DELTA exit /b 0
if !DELTA! LEQ 0 exit /b 0
echo  Reclaimed roughly !DELTA! MB.
exit /b 0

rem ------------------------------------------------------------
:usage
echo Usage:  CleanProject.bat [/N] [/Y]
echo.
echo   /N     Dry run. List what would be removed, delete nothing.
echo   /Y     Skip the confirmation prompt.
echo   /H     This help. (/? also works)
exit /b 0
