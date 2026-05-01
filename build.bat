@echo off
setlocal enabledelayedexpansion

set ROOT=%~dp0
set ROOT=%ROOT:~0,-1%
set BUILD=%ROOT%\build

:: Auto-prepend MSYS2 UCRT64 bin if g++ isn't already on PATH
where g++ >nul 2>&1
if errorlevel 1 (
    for %%D in (
        C:\msys64\ucrt64\bin
        C:\msys2\ucrt64\bin
        C:\msys64\mingw64\bin
        C:\msys2\mingw64\bin
    ) do (
        if exist "%%D\g++.exe" (
            echo [*] Found MinGW at %%D
            set "PATH=%%D;!PATH!"
            goto :found_gpp
        )
    )
    echo [-] g++ not found. Install MinGW-w64 via MSYS2:
    echo     pacman -S mingw-w64-ucrt-x86_64-gcc
    echo     Or add your MinGW bin directory to PATH.
    exit /b 1
    :found_gpp
)

where cmake >nul 2>&1
if errorlevel 1 (
    echo [-] cmake not found. Install it from https://cmake.org/download/
    exit /b 1
)

if exist "%BUILD%\CMakeCache.txt" del /f /q "%BUILD%\CMakeCache.txt"
if exist "%BUILD%\CMakeFiles"     rd  /s /q "%BUILD%\CMakeFiles"

cmake -B "%BUILD%" ^
    -G "MinGW Makefiles" ^
    -DCMAKE_BUILD_TYPE=Release ^
    %*
if errorlevel 1 exit /b 1

for /f "tokens=2 delims==" %%C in ('findstr /b "CMAKE_CXX_COMPILER:" "%BUILD%\CMakeCache.txt"') do set CXX=%%C
echo !CXX! | findstr /i "mingw g++" >nul
if errorlevel 1 (
    echo [-] Wrong compiler selected: !CXX!
    echo     Expected a MinGW g++ targeting x86_64-windows
    exit /b 1
)
echo [*] Compiler: !CXX!

cmake --build "%BUILD%" --parallel
if errorlevel 1 exit /b 1

echo.
echo [+] Done:
echo     DLL:      %BUILD%\cheat\a9cheat.dll
echo     Injector: %BUILD%\injector\a9inject.exe
