#!/usr/bin/env bash
# Inject a9cheat.dll into Asphalt 9 running under Steam Proton.
#
# Runs build/injector/a9inject.exe through the game's own Proton build so it
# lands inside the same wineserver prefix and can see the game process. Every
# step is discovered from Steam's own files; override any of it with flags.
#
# Usage: ./scripts/inject-proton.sh [--appid N] [--exe NAME] [--proton PATH]
#                                   [--launch] [--force] [--dry-run] [--help]
#
#   --appid N   Steam appid (default: found by matching appmanifests)
#   --exe NAME  Game process name (default: Asphalt9_Steam_x64_rtl.exe)
#   --proton P  Proton launcher script, or its directory
#   --launch    Start the game with `steam -applaunch` first
#   --force     Skip the "game is running" pre-check
#   --dry-run   Print the resolved environment and command, run nothing

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
INJECTOR="$ROOT/build/injector/a9inject.exe"
DLL="$ROOT/build/cheat/a9cheat.dll"

APPID=""
GAME_EXE="Asphalt9_Steam_x64_rtl.exe"
PROTON_OVERRIDE=""
LAUNCH=0
FORCE=0
DRY_RUN=0

die() { echo "[-] $*" >&2; exit 1; }

usage() { sed -n '2,16p' "${BASH_SOURCE[0]}"; exit 0; }

while [[ $# -gt 0 ]]; do
    case "$1" in
        --appid)  APPID="${2:?}"; shift 2 ;;
        --exe)    GAME_EXE="${2:?}"; shift 2 ;;
        --proton) PROTON_OVERRIDE="${2:?}"; shift 2 ;;
        --launch) LAUNCH=1; shift ;;
        --force)  FORCE=1; shift ;;
        --dry-run) DRY_RUN=1; shift ;;
        --help|-h) usage ;;
        *) die "unknown option: $1 (try --help)" ;;
    esac
done

[[ -f "$INJECTOR" ]] || die "injector missing: $INJECTOR (run the build first)"
[[ -f "$DLL" ]]     || die "DLL missing: $DLL (run the build first)"

# ---- Steam root and libraries ----

if [[ -n "${STEAM_ROOT:-}" ]]; then
    :
elif [[ -d "$HOME/.steam/steam/steamapps" ]]; then
    STEAM_ROOT="$HOME/.steam/steam"
elif [[ -d "$HOME/.local/share/Steam/steamapps" ]]; then
    STEAM_ROOT="$HOME/.local/share/Steam"
elif [[ -d "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps" ]]; then
    STEAM_ROOT="$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam"
    echo "[!] Flatpak Steam detected; this script runs on the host and may not" >&2
    echo "    reach inside the sandbox." >&2
else
    die "Steam not found (set STEAM_ROOT to your Steam directory)"
fi

# compatdata and the game itself can live on any library, so walk them all.
LIBRARIES=("$STEAM_ROOT")
while IFS= read -r p; do
    [[ -d "$p/steamapps" && "$p" != "$STEAM_ROOT" ]] && LIBRARIES+=("$p")
done < <(sed -n 's/.*"path"[[:space:]]*"\([^"]*\)".*/\1/p' \
              "$STEAM_ROOT/steamapps/libraryfolders.vdf" 2>/dev/null)

# ---- Appid ----

MANIFEST=""
if [[ -z "$APPID" ]]; then
    for lib in "${LIBRARIES[@]}"; do
        m=$(grep -lis asphalt "$lib/steamapps/"appmanifest_*.acf 2>/dev/null | head -n1 || true)
        if [[ -n "$m" ]]; then
            APPID="$(basename "$m")"; APPID="${APPID#appmanifest_}"; APPID="${APPID%.acf}"
            MANIFEST="$m"
            break
        fi
    done
    [[ -n "$APPID" ]] || die "no Steam app matching 'asphalt' in the libraries - pass --appid"
    name=$(sed -n 's/.*"name"[[:space:]]*"\([^"]*\)".*/\1/p' "$MANIFEST" | head -n1)
    echo "[*] Detected appid $APPID  ($name)"
else
    for lib in "${LIBRARIES[@]}"; do
        m="$lib/steamapps/appmanifest_$APPID.acf"
        [[ -f "$m" ]] && MANIFEST="$m" && break
    done
fi

# ---- Compat prefix ----

COMPAT=""
for lib in "${LIBRARIES[@]}"; do
    d="$lib/steamapps/compatdata/$APPID"
    if [[ -d "$d/pfx" ]]; then COMPAT="$d"; break; fi
done
[[ -n "$COMPAT" ]] || die "no Proton prefix for appid $APPID - launch the game through Steam once first"

# ---- Proton build ----

resolve_proton() {
    local p="${1:?}"
    [[ -d "$p" ]] && p="$p/proton"
    [[ -f "$p" ]] || return 1
    printf '%s\n' "$p"
}

PROTON=""
if [[ -n "$PROTON_OVERRIDE" ]]; then
    PROTON=$(resolve_proton "$PROTON_OVERRIDE") || die "no proton launcher at: $PROTON_OVERRIDE"
else
    # config_info records the exact Proton files dir that built this prefix -
    # the one source that survives Steam renaming or relocating the tool.
    ci="$COMPAT/config_info"
    if [[ -f "$ci" ]]; then
        m=$(sed -n 's#.*\(/steamapps/common/[^/]*/files/\).*#\1#p' "$ci" | head -n1)
        if [[ -n "$m" ]]; then
            d="${m%/files/}"
            [[ -f "$d/proton" ]] && PROTON="$d/proton"
        fi
    fi
    if [[ -z "$PROTON" ]]; then
        # Fall back to the most recently updated Proton in any library, plus
        # anything installed under compatibilitytools.d (GE-Proton etc.).
        while IFS= read -r line; do
            PROTON="${line#* }"
            break
        done < <( { for lib in "${LIBRARIES[@]}"; do
                        find "$lib/steamapps/common" -maxdepth 2 -name proton \
                             -path '*/Proton*/*' -printf '%T@ %p\n' 2>/dev/null
                    done
                    find "$STEAM_ROOT/compatibilitytools.d" -maxdepth 2 -name proton \
                         -printf '%T@ %p\n' 2>/dev/null; } | sort -rn )
        [[ -n "$PROTON" ]] || die "no Proton found - pass --proton"
    fi
fi
echo "[*] Proton: $PROTON"

# ---- Game install dir (for the exe sanity check and the debug log hint) ----

GAME_DIR=""
if [[ -n "$MANIFEST" ]]; then
    installdir=$(sed -n 's/.*"installdir"[[:space:]]*"\([^"]*\)".*/\1/p' "$MANIFEST" | head -n1)
    for lib in "${LIBRARIES[@]}"; do
        d="$lib/steamapps/common/$installdir"
        [[ -d "$d" ]] && GAME_DIR="$d" && break
    done
fi
if [[ -n "$GAME_DIR" && ! -f "$GAME_DIR/$GAME_EXE" ]]; then
    echo "[!] $GAME_EXE not found in $GAME_DIR - wrong --exe name?" >&2
fi

# ---- Run ----

# Wrappers (reaper, bwrap, proton) carry the exe path as a later argument; only
# the game itself has it as argv[0].
game_running() {
    local pid argv0
    for pid in $(pgrep -if -- "$GAME_EXE"); do
        argv0=""
        { IFS= read -r -d '' argv0 < "/proc/$pid/cmdline"; } 2>/dev/null || continue
        argv0="${argv0##*[\\/]}"
        [[ "${argv0,,}" == "${GAME_EXE,,}" ]] && return 0
    done
    return 1
}

steam_launch_active() {
    pgrep -f -- "SteamLaunch AppId=$APPID( |\$)" >/dev/null
}

if [[ "$DRY_RUN" -eq 0 ]]; then
    # Steam shows no process for the first seconds after -applaunch, so a
    # concurrent run is only visible through this lock.
    exec 9>"$ROOT/build/.inject-proton.lock"
    flock -n 9 || die "another inject-proton.sh is still running - wait for it to finish"

    if [[ "$LAUNCH" -eq 1 ]]; then
        command -v steam >/dev/null || die "'steam' command not found for --launch"
        # A second -applaunch makes the running game exit.
        if game_running || steam_launch_active; then
            die "the game is already running or starting - retry without --launch once it is up"
        fi
        echo "[*] Launching appid $APPID..."
        # Without 9>&- a freshly started Steam would hold the lock until it quits.
        steam -applaunch "$APPID" >/dev/null 2>&1 9>&- &
        disown
        echo "[*] Waiting up to 240 s for $GAME_EXE..."
        waited=0
        until game_running; do
            [[ $waited -ge 240 ]] && die "$GAME_EXE did not start within 240 s"
            sleep 2; waited=$((waited + 2))
        done
    elif [[ "$FORCE" -eq 0 ]] && ! game_running; then
        steam_launch_active && die "$GAME_EXE is still starting - retry in a few seconds"
        die "$GAME_EXE is not running - start the game (or pass --launch), then retry"
    fi
fi

# The DLL argument is consumed by the injector via CreateFileW, so it needs a
# Windows-visible path. Z:\ is wine's mapping of /, which every prefix has.
DLL_ABS="$(realpath "$DLL")"
DLL_WIN="Z:${DLL_ABS//\//\\}"

# STEAM_COMPAT_CLIENT_INSTALL_PATH is what current Proton's setup_prefix
# requires (it locates the Steam install for steamclient.so); the older
# CLIENT_PATH spelling stays for older Proton builds. WINEDEBUG stays unset:
# default verbosity is quiet, and err-level loader messages are exactly the
# diagnostics a failed run needs.
# runinprefix skips the overrides Proton gives the game, and the injector has to
# load the same graphics DLLs as the game to find its functions.
GRAPHICS_DLLS="dxgi,d3d11,d3d12,d3d12core=n,b"
RUN_ENV=(STEAM_COMPAT_DATA_PATH="$COMPAT"
         STEAM_COMPAT_CLIENT_INSTALL_PATH="$STEAM_ROOT"
         STEAM_COMPAT_CLIENT_PATH="$STEAM_ROOT"
         SteamAppId="$APPID"
         WINEDLLOVERRIDES="$GRAPHICS_DLLS${WINEDLLOVERRIDES:+;$WINEDLLOVERRIDES}")

# Not "run": that sets the prefix up again and deletes the S: drive a game that is
# still loading reads its files from.
PROTON_VERB=runinprefix

echo "[*] Prefix : $COMPAT"
echo "[*] DLL    : $DLL_WIN"
if [[ "$DRY_RUN" -eq 1 ]]; then
    echo "[*] Would run:"
    printf '    env' ""
    printf ' %q' "${RUN_ENV[@]}" "$PROTON" "$PROTON_VERB" "$INJECTOR" "$GAME_EXE" "$DLL_WIN"
    echo
    exit 0
fi

# Run from the repo root so the injector's mirror log lands at a fixed path
# on the host. Proton hosts the injector's console in its own wineconsole
# window; the log file below is the copy we can actually read.
cd "$ROOT"
rc=0
env "${RUN_ENV[@]}" "$PROTON" "$PROTON_VERB" "$INJECTOR" "$GAME_EXE" "$DLL_WIN" 9>&- || rc=$?

INJ_LOG="$ROOT/a9inject_log.txt"
if [[ -f "$INJ_LOG" ]]; then
    echo "[*] Injector log: $INJ_LOG (last 25 lines)"
    tail -n 25 "$INJ_LOG"
else
    echo "[!] No injector log was written" >&2
fi
if [[ $rc -ne 0 ]]; then
    die "injection failed (exit $rc) - see the injector log above"
fi

# The DLL logs into the game's working directory. Under Proton that is the
# prefix's Temp dir, not the install dir, so check both. Give it a moment,
# then show the tail: the [build]/[state]/[nitro] lines say whether the
# offsets matched and the hooks armed.
sleep 2
LOG=""
for candidate in "$GAME_DIR/a9cheat_debug.txt" \
                 "$COMPAT"/pfx/drive_c/users/*/AppData/Local/Temp/a9cheat_debug.txt; do
    [[ -f "$candidate" ]] && LOG="$candidate" && break
done
if [[ -n "$LOG" ]]; then
    echo "[+] Debug log: $LOG (last 15 lines)"
    tail -n 15 "$LOG"
else
    echo "[!] a9cheat_debug.txt not found yet - re-run once the menu appears"
fi
