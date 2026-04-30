#!/usr/bin/env bash
# Inject a9cheat.dll into a game running under Steam Proton.
#
# Usage:
#   ./inject.sh <GameExeName.exe> <SteamAppID>
#   ./inject.sh MyGame.exe 1234567
#
# Override detection with env vars:
#   WINEPREFIX=/path/to/pfx  WINE_BIN=/path/to/wine64  ./inject.sh ...

set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

GAME_EXE="${1:?Usage: $0 <GameExeName.exe> <SteamAppID>}"
APPID="${2:?Usage: $0 <GameExeName.exe> <SteamAppID>}"

DLL="$SCRIPT_DIR/build/cheat/a9cheat.dll"
INJECTOR="$SCRIPT_DIR/build/injector/a9inject.exe"
STEAM_ROOT="/run/media/tenshii/Games/SteamLibrary"

# ---- locate prefix ----
if [[ -z "${WINEPREFIX:-}" ]]; then
    WINEPREFIX="$STEAM_ROOT/steamapps/compatdata/$APPID/pfx"
fi

[[ ! -d "$WINEPREFIX" ]] && {
    echo "[-] Wine prefix not found: $WINEPREFIX"
    echo "    Has the game been launched at least once?"
    exit 1
}

# ---- locate wine ----
# The wine binary MUST match the wineserver version already running for the
# game's prefix. Using a different Proton version produces a version mismatch.
# Strategy: find the wineserver process that owns this prefix, then derive
# the wine64 path from its binary path.
find_wine_from_running_server() {
    for pid in $(pgrep wineserver 2>/dev/null); do
        local prefix
        prefix=$(tr '\0' '\n' < "/proc/$pid/environ" 2>/dev/null \
                 | grep '^WINEPREFIX=' | cut -d= -f2-) || continue
        if [[ "$prefix" == "$WINEPREFIX" ]]; then
            local srv_exe
            srv_exe=$(readlink -f "/proc/$pid/exe" 2>/dev/null) || continue
            local wine64="${srv_exe%wineserver}wine64"
            [[ -x "$wine64" ]] && { echo "$wine64"; return 0; }
        fi
    done
    return 1
}

if [[ -z "${WINE_BIN:-}" ]]; then
    if WINE_BIN=$(find_wine_from_running_server); then
        echo "[*] Matched running wineserver → $WINE_BIN"
    else
        # Game not running yet or wineserver not found — fall back to newest Proton
        echo "[!] No running wineserver found for prefix, falling back to newest Proton"
        WINE_BIN=$(find "$STEAM_ROOT/steamapps/common" \
                        -path "*/Proton*/files/bin/wine64" 2>/dev/null \
                   | sort -V | tail -1 || true)
        [[ -z "$WINE_BIN" ]] && WINE_BIN=$(command -v wine64 2>/dev/null || command -v wine 2>/dev/null || true)
        [[ -z "$WINE_BIN" ]] && {
            echo "[-] No wine found. Launch the game first, or set WINE_BIN=/path/to/wine64"
            exit 1
        }
    fi
fi

[[ ! -f "$DLL" ]] && {
    echo "[-] a9cheat.dll not built. Run: ./build.sh"
    exit 1
}

# Convert Linux path → Wine Z: drive path (Z:\home\user\...)
WIN_DLL="Z:${DLL//\//\\}"

echo "[*] Wine:   $WINE_BIN"
echo "[*] Prefix: $WINEPREFIX"
echo "[*] DLL:    $WIN_DLL"
echo "[*] Target: $GAME_EXE"
echo ""

WINEPREFIX="$WINEPREFIX" "$WINE_BIN" "$INJECTOR" "$GAME_EXE" "$WIN_DLL"
