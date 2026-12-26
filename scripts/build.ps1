$ErrorActionPreference = 'Stop'

$root  = Split-Path -Parent $PSScriptRoot
$build = "$root\build"

# --- Locate Visual Studio (full IDE or Build Tools) via vswhere ---
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    Write-Error "vswhere not found. Install Visual Studio 2022 (or the Build Tools) with the 'Desktop development with C++' workload."
    exit 1
}

$vsPath = & $vswhere -latest -products * `
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
    -property installationPath
if (-not $vsPath) {
    Write-Error "No Visual Studio installation with the MSVC toolset found. Add the 'Desktop development with C++' workload."
    exit 1
}
Write-Host "[*] Visual Studio: $vsPath"

# --- CMake ---
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    $cmakeDirs = @(
        'C:\Program Files\CMake\bin'
        'C:\Program Files (x86)\CMake\bin'
    )
    $cmakeDir = $cmakeDirs | Where-Object { Test-Path "$_\cmake.exe" } | Select-Object -First 1
    if (-not $cmakeDir) {
        Write-Error "cmake not found. Install it from https://cmake.org/download/"
        exit 1
    }
    Write-Host "[*] Found cmake at $cmakeDir"
    $env:PATH = "$cmakeDir;$env:PATH"
}

# A previous MinGW configure leaves a cache that pins the wrong compiler.
Remove-Item -Force -ErrorAction SilentlyContinue "$build\CMakeCache.txt"
Remove-Item -Recurse -Force -ErrorAction SilentlyContinue "$build\CMakeFiles"

# No -G: with VS installed, CMake's default generator is the newest Visual
# Studio one; -A selects the x64 platform. The generator is multi-config, so
# the build step below picks the Release config explicitly.
cmake -S $root -B $build -A x64 @args
if ($LASTEXITCODE) { exit $LASTEXITCODE }

$cxx = (Select-String -Path "$build\CMakeCache.txt" -Pattern '^CMAKE_CXX_COMPILER:').Line -replace '^[^=]+=', ''
if ($cxx -notmatch 'cl\.exe') {
    Write-Error "Wrong compiler selected: $cxx - expected MSVC (cl.exe)"
    exit 1
}
Write-Host "[*] Compiler: $cxx"

cmake --build $build --config Release --parallel
if ($LASTEXITCODE) { exit $LASTEXITCODE }

$dll = "$build\cheat\Release\a9cheat.dll"

# The injected DLL must carry no CRT DLL dependencies: it is manual-mapped into
# a process that has no reason to have them loaded. The root CMakeLists pins the
# static CRT (/MT) for MSVC, so any of these imports means a broken configure.
$dumpbin = Get-ChildItem "$vsPath\VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe" `
    -ErrorAction SilentlyContinue | Select-Object -First 1
if ($dumpbin) {
    $badDeps = & $dumpbin.FullName /DEPENDENTS $dll |
        Select-String '\.dll' |
        Where-Object { $_ -match 'vcruntime|msvcp|ucrtbase|concrt' }
    if ($badDeps) {
        Write-Error "DLL has CRT DLL dependencies - injection would fail:"
        $badDeps | ForEach-Object { Write-Error "  $_" }
        exit 1
    }
    Write-Host "[*] Dependency check OK (no CRT DLL imports)"
} else {
    Write-Warning "dumpbin not found under $vsPath - skipped the CRT dependency check"
}

Write-Host ""
Write-Host "[+] Done:"
Write-Host "    DLL:      $dll"
Write-Host "    Injector: $build\injector\Release\a9inject.exe"
