@echo off
rem Quartz (Rust internal) launcher.
rem Starts the game (if not already running) and injects quartz_rs.dll into it.
rem Pass extra args through, e.g.  run.bat --wait 60
setlocal
cd /d "%~dp0"
set "INJ=%~dp0target\release\quartz-cli.exe"
if not exist "%INJ%" (
    echo [run] Injector not built yet. Build it first:
    echo        cargo build --release
    pause
    exit /b 1
)
"%INJ%" --launch %*
echo.
echo [run] Alt-tab into the game. Look for the "Quartz - internal" window.
pause
