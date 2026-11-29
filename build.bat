@echo off
setlocal
cd /d "%~dp0"
set "W64BIN=C:\Tools\w64devkit\bin"
if exist "%W64BIN%\g++.exe" (
    set "PATH=%W64BIN%;%PATH%"
    set "GPP=%W64BIN%\g++.exe"
    set "WINDRES=%W64BIN%\windres.exe"
) else (
    where g++.exe >nul 2>nul
    if %errorlevel%==0 (
        set GPP=g++.exe
        set WINDRES=windres.exe
    ) else (
        echo [build] ERROR: C:\Tools\w64devkit\bin\g++.exe not found and g++ is not in PATH.
        exit /b 1
    )
)

echo [build] Compiling resources...
"%WINDRES%" src\Quartz.rc -O coff -o src\Quartz.res.o
if %errorlevel% neq 0 (
    echo [build] FAILED compiling resources.
    exit /b %errorlevel%
)

echo [build] Compiling Quartz.exe...
"%GPP%" -O2 -std=c++17 -static -mwindows -Wall -Wextra ^
    src\main.cpp ^
    src\Loader.cpp ^
    src\ProcessReader.cpp ^
    src\MonoHelper.cpp ^
    src\Overlay.cpp ^
    src\ControlPanel.cpp ^
    src\Shared.cpp ^
    src\Quartz.res.o ^
    -o Quartz.exe ^
    -lgdiplus -lgdi32 -luser32 -lkernel32 -lwinmm -lcomdlg32 -lole32

if %errorlevel% neq 0 (
    echo [build] FAILED with exit code %errorlevel%.
    exit /b %errorlevel%
)

echo [build] SUCCESS: Quartz.exe created.
