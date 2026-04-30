#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
BUILD="$ROOT/build"

if ! command -v x86_64-w64-mingw32-g++ &>/dev/null; then
    echo "[-] mingw-w64-gcc not found. Install it:"
    echo "    sudo pacman -S mingw-w64-gcc      # Arch"
    echo "    sudo apt install mingw-w64          # Ubuntu/Debian"
    exit 1
fi

# Always clear the CMake compiler cache so it re-detects the MinGW toolchain.
# A stale cache with the host GCC baked in will silently ignore -DCMAKE_TOOLCHAIN_FILE.
rm -f "$BUILD/CMakeCache.txt"
rm -rf "$BUILD/CMakeFiles"

cmake -B "$BUILD" \
    -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/mingw-w64.cmake" \
    -DCMAKE_BUILD_TYPE=Release \
    "$@"

# Verify the right compiler was selected before wasting time on a bad build
CXX=$(grep -m1 "^CMAKE_CXX_COMPILER:" "$BUILD/CMakeCache.txt" | cut -d= -f2)
if [[ "$CXX" != *"mingw"* ]]; then
    echo "[-] Wrong compiler selected: $CXX"
    echo "    Expected x86_64-w64-mingw32-g++"
    exit 1
fi
echo "[*] Compiler: $CXX"

cmake --build "$BUILD" --parallel

echo ""
echo "[+] Done:"
echo "    DLL:      $BUILD/cheat/a9cheat.dll"
echo "    Injector: $BUILD/injector/a9inject.exe"
