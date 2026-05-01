$ErrorActionPreference = 'Stop'

$root  = $PSScriptRoot
$build = "$root\build"

$msys2Paths = @(
    'C:\msys64\ucrt64\bin'
    'C:\msys2\ucrt64\bin'
    'C:\msys64\mingw64\bin'
    'C:\msys2\mingw64\bin'
)

if (-not (Get-Command g++ -ErrorAction SilentlyContinue)) {
    $found = $msys2Paths | Where-Object { Test-Path "$_\g++.exe" } | Select-Object -First 1
    if (-not $found) {
        Write-Error "g++ not found. Install MinGW-w64 via MSYS2: pacman -S mingw-w64-ucrt-x86_64-gcc"
        exit 1
    }
    Write-Host "[*] Found MinGW at $found"
    $env:PATH = "$found;$env:PATH"
}

# Resolve build tool: prefer ninja, fall back to mingw32-make
$generator = $null
if (Get-Command ninja -ErrorAction SilentlyContinue) {
    $generator = 'Ninja'
} elseif (Get-Command mingw32-make -ErrorAction SilentlyContinue) {
    $generator = 'MinGW Makefiles'
} else {
    $ninjaDir = $msys2Paths | Where-Object { Test-Path "$_\ninja.exe" } | Select-Object -First 1
    if ($ninjaDir) {
        if ($ninjaDir -ne ($env:PATH -split ';' | Select-Object -First 1)) {
            $env:PATH = "$ninjaDir;$env:PATH"
        }
        $generator = 'Ninja'
    } else {
        Write-Error "No build tool found. Install ninja via MSYS2: pacman -S mingw-w64-ucrt-x86_64-ninja"
        exit 1
    }
}
Write-Host "[*] Generator: $generator"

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

Remove-Item -Force -ErrorAction SilentlyContinue "$build\CMakeCache.txt"
Remove-Item -Recurse -Force -ErrorAction SilentlyContinue "$build\CMakeFiles"

cmake -B $build -G $generator -DCMAKE_BUILD_TYPE=Release @args
if ($LASTEXITCODE) { exit $LASTEXITCODE }

$cxx = (Select-String -Path "$build\CMakeCache.txt" -Pattern '^CMAKE_CXX_COMPILER:').Line -replace '^[^=]+=', ''
if ($cxx -notmatch 'mingw|g\+\+|c\+\+') {
    Write-Error "Wrong compiler selected: $cxx - expected a MinGW g++ targeting x86_64-windows"
    exit 1
}
Write-Host "[*] Compiler: $cxx"

cmake --build $build --parallel
if ($LASTEXITCODE) { exit $LASTEXITCODE }

$dll = "$build\cheat\a9cheat.dll"

# Verify no MinGW runtime DLLs remain (they won't exist in the game process)
$objdump = $msys2Paths |
    ForEach-Object { "$_\objdump.exe" } |
    Where-Object { Test-Path $_ } |
    Select-Object -First 1

if ($objdump) {
    $badDeps = & $objdump -p $dll |
        Select-String 'DLL Name' |
        Where-Object { $_ -match 'libstdc\+\+|libgcc|libwinpthread|msys' }
    if ($badDeps) {
        Write-Warning "DLL still has MinGW runtime dependencies - injection will fail:"
        $badDeps | ForEach-Object { Write-Warning "  $_" }
    } else {
        Write-Host "[*] Dependency check OK (no MinGW runtime imports)"
    }
}

Write-Host ""
Write-Host "[+] Done:"
Write-Host "    DLL:      $dll"
Write-Host "    Injector: $build\injector\a9inject.exe"
