# a9tool: agent manual

DLL-injection harness for a D3D12 racing game: an ImGui overlay plus client-side
modifications, built to test what the server actually validates.

This file is the working manual. The rest is elsewhere:

- `README.md`: features and architecture.
- `docs/feature-guide.md`: adding a feature, from finding the offset to the menu control.
- `docs/game-internals.md`: how the game works behind each feature. **Read the matching
  section before you change a feature**; the index is [below](#game-internals-index).

When something does not work, exhaust alternative approaches before concluding it cannot
work. Every hard-won fix in these files came from that rule.

## Build

### Linux (cross-compile)

The root `CMakeLists.txt` applies `cmake/mingw-w64.cmake` on a Linux host by itself, so
plain CMake works:

    cmake -S . -B build && cmake --build build -j 8

Outputs: `build/cheat/a9cheat.dll` and `build/injector/a9inject.exe`.

The cross-build links `-static`, because the MinGW runtime DLLs do not exist inside the
game process. Verify that neither import table names one:

    x86_64-w64-mingw32-objdump -p <binary> | grep 'DLL Name'

### Windows

    .\scripts\build.ps1

This uses Visual Studio (MSVC, not MinGW), found via `vswhere`. The root `CMakeLists.txt`
pins the static CRT (`CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`) for the same reason as
above. Output lands in `build/<target>/Release/`.

## Inject

### Windows

    .\scripts\inject.ps1    # starts the game if needed, waits up to 240 s for it

### Linux (Steam Proton)

    ./scripts/inject-proton.sh            # starts the game if needed, waits up to 240 s for it
    ./scripts/inject-proton.sh --dry-run  # prints the resolved env + command

The script finds the appid, the compat prefix and the exact Proton build in Steam's own
files (appmanifests, `libraryfolders.vdf`, `compatdata/<appid>/config_info`). The injector
then waits up to 60 s for the game to load its D3D12 modules.

To diagnose a Proton or driver change quickly, probe the vtable discovery on its own. It
neither waits for the game nor injects:

    env STEAM_COMPAT_DATA_PATH=<compat> STEAM_COMPAT_CLIENT_INSTALL_PATH=~/.steam/steam \
        SteamAppId=1815780 WINEDLLOVERRIDES="dxgi,d3d11,d3d12,d3d12core=n,b" \
        <proton> runinprefix build/injector/a9inject.exe --probe

Proton pitfalls:

- **Use `runinprefix`, never `run`.** `run` deletes the prefix's `S:` drive, which the game
  reads its files from. A game that is still loading then crashes on
  `Failed to open '/shaders/...'`.
- **Set `WINEDLLOVERRIDES`.** `runinprefix` skips Proton's DLL overrides, and without them
  the injector measures Wine's dxgi.dll instead of DXVK's.
- **Set `STEAM_COMPAT_CLIENT_INSTALL_PATH`.** Modern Proton requires it. A KeyError in
  `setup_prefix` means it is missing.
- **Never overlap two launches.** A second `steam -applaunch` while the first instance is
  still booting makes the game exit on its second-instance signal: no crash dump, the
  wrappers just vanish. The script therefore only launches when the game is neither running
  nor starting.
- **A bare `pgrep -f` also matches the reaper/bwrap wrappers**, which embed the exe path.
  Only the game has it as `argv[0]`, which is what the script's `game_running` checks.
- **Hard-killing a live session can orphan Proton's xalia crash handler.** Check for
  leftovers before blaming the injector.

## Logs

Start every failure investigation here, not in theories.

| Log | Where |
|---|---|
| Injector: `a9inject_log.txt` | The repo root. Under Proton this is the only way to see its output from the host, because Proton routes console apps into a wineconsole window. |
| DLL: `a9cheat_debug.txt` | Windows: `%TEMP%`. Proton: `compatdata/<appid>/pfx/drive_c/users/<user>/AppData/Local/Temp/`. The inject scripts show its last lines. |
| Crashes: `a9cheat_crash_<pid>.dmp` | Next to the DLL log, which also gets a register dump from the VEH handler. |

## Non-negotiable invariants

### Code

- **All game addresses live in `offsets.h`.** No raw hex in feature or hook code. Anything
  unresolved stays 0 and its consumers stand down via gates like
  `GET_GARAGE_LEVEL_RVA != 0`. Never guess an RVA.
- **`logger::write()` is the only logging path** (printf-formatted, append-atomic). Never
  add a `wvsprintfA` helper: it silently mishandles `%p`/`%f`.
- **Put replaced vtable entries back on unload.** `MH_DisableHook` does not know about them.
- Use `<windows.h>`, not `<Windows.h>`: headers are case-sensitive in the MinGW
  cross-build.
- Use `utils/comptr.h` instead of `<wrl/client.h>`, which is unreliable under MinGW.
- The view-projection matrix is row-major (DirectX).

### Injection

- **Wine guard:** the DLL refuses in-process D3D12 vtable discovery when
  `ntdll!wine_get_version` exists, because probing DXGI inside the game is fatal under
  Proton. Do not remove it; fix injector-side pre-discovery instead.
- **One instance:** the DLL owns the named mutex `a9tool_a9cheat_active` and refuses a
  second start; the injector checks it before mapping. Manual-mapped images are invisible to
  `EnumProcessModules`, so the mutex is the only reliable sign of an earlier injection.
- **Cross-process addresses are rebased:** the injector resolves every IAT import and every
  vtable hint through the owning module's *target-process* base, because Wine maps system
  DLLs at different bases per process.
- **Check hand-written COM GUIDs against the MinGW SDK headers.** Two were wrong for months
  and only surfaced under Proton.

### Game and server

- **Never drop a request to the server.** They are numbered, and the one after a gap leaves
  the game stuck on "being synchronized with the server".
- **Check what a struct is for before writing to it.** `racer+0x28` was taken for a nitro
  container for two builds, but it is the per-car violation detector. Never write to it, or
  to the track sections and positions that go with it
  ([details](docs/game-internals.md#anticheat-records)).
- **Never call the career service's later slots.** They are cheat requests.
- **`pay` in `farm.cpp` is the only code that spends tokens.** It reads the price first and
  holds it against the user's limit and the real balance, not the spoofed one.

## Hooks and lifecycle

- All feature logic runs inside the `Race::Update` trampoline on the game thread; the
  overlay runs in `Present`.
- `features/lifecycle.cpp` installs, runs and stops every feature. Code in `game/` only
  reports to it through callbacks and never includes a feature.
- Every hook body opens with `hookguard::Scope`. Shutdown drains that count before freeing
  anything, or stays resident but inert, because a manual-mapped image cannot be unmapped.
- INSERT toggles the menu. END unloads and releases the one-instance mutex, so injecting
  again after END is legal.
- Hotkeys go through `utils/hotkeys.h`, fed by the WndProc subclass. Do not poll
  `GetAsyncKeyState` in features: it is unreliable under Wine, and only serves as the
  fallback until the subclass is installed.
- The DLL's `[build]` log line must match `EXPECTED_*` in `offsets.h`, or the race hooks are
  skipped by design. Check this guard first after a game update.

## Current build state

Game build linked 2026-12-14, delivered 2026-12-19:
`TimeDateStamp=0x6b20191d`, `SizeOfImage=0x072fe000`.

| Pinned | Value |
|---|---|
| `Race::Update` | `0x46de0f0` (AOB) |
| State serialiser | `0x463a1d0`, every `RS_*` offset unchanged |
| Racer vector | `race+0x178..0x180`, `RACER_*` slots unchanged |
| Garage level getter | `0x37ddc90` (`profile+0x298`) |

Zeroed on purpose: `Race::Setup` (Debug readout only).

## Re-deriving offsets after a game update

RVAs always move; struct offsets sometimes do (the 2026-11-20 update moved the racer vector
+8). Three techniques:

1. **AOB matching.** `RACE_UPDATE_PATTERN` in `offsets.h` resolves at runtime, no Binary
   Ninja needed. For other anchors, byte-scan the new exe on disk for old-build function
   bytes (`tools/rederive_rvas.py` has the section parser).
2. **Serialiser decoding.** Find the serialiser via its field-name strings, then walk the
   name/offset lea pairs. The current field-lea shape is `48 8D 46 <imm8>`; older builds
   used `49 8D 4x <imm8>`, and the decoder accepts both.
   `python3 tools/decode_racer_state.py [exe]` does this end to end. Readable field names in
   its output prove that the function is the right one.
3. **Salt-function xrefs** for the encrypted accessors. They come in families, one per salt
   function, so prologue matching ties between siblings. `bn_function_xrefs_to` on the
   family's salt function lists exactly its members.

To find specific things again:

- **Racer vtable slots:** find a `::scripting::Racer::*` string. In the registration code the
  handler is loaded just *before* its name, and it ends in the vtable slot.
- **Race goals:** look for the 0x22-case switch that returns one race stat per case.
- **A screen's NEXT button:** read the screen's key handler in vtable slot `0xa8`.

After every update, check the `[race] the player's car is racer …` log line.

## Game internals index

Sections of `docs/game-internals.md`:

| Section | Read it before touching |
|---|---|
| [Cars and racers](docs/game-internals.md#cars-and-racers) | `game/car.cpp`, `racer_state`, invulnerability, nitro, speed hack, `respawn.cpp` |
| [Driving and AI](docs/game-internals.md#driving-and-ai) | auto-pilot, `speedrun.cpp`, `corners.cpp`, `route.cpp`, `road_history.cpp`, `rivals.cpp`, `pickups.cpp`, `countdown.cpp`, `game/ai_steering.cpp`, `game/road.cpp` |
| [Race goals and restarts](docs/game-internals.md#race-goals-and-restarts) | goals, `restart.cpp`, `best_time.cpp`, `game/requests.cpp` |
| [Rewards and claims](docs/game-internals.md#rewards-and-claims) | claims, credits multiplier, card packs, `season.cpp`, `collector.cpp`, `map_rewards.cpp`, `car_unlock.cpp`, `car_assembly.cpp`, `car_spoof.cpp`, `star_up.cpp`, `auto_upgrade.cpp`, `car_news.cpp`, `reward_screens.cpp`, `reward_names.cpp` |
| [Farms](docs/game-internals.md#farms) | `farm.cpp`, `refill_popup.cpp`, `daily_event.cpp`, `special_event.cpp`, `game/screens.cpp` |
| [Replay](docs/game-internals.md#replay) | `replay.cpp`, the HUD and ESP during a replay |
| [Game UI](docs/game-internals.md#game-ui) | `result_ping.cpp`, `car_names.cpp`, `platform_icon.cpp`, `rank_spoof.cpp`, `game/hud.cpp`, `game/ui.cpp`, `game/player.cpp` |
| [Network and identity](docs/game-internals.md#network-and-identity) | `analytics.cpp`, `reconnect.cpp`, `device_id.cpp`, `encounters.cpp`, `player_profile.cpp`, `game/menus.cpp` |
| [Wallet](docs/game-internals.md#wallet) | the credits and token spoof, `game/wallet.cpp` |
| [Anticheat records](docs/game-internals.md#anticheat-records) | `evidence.cpp`, anything at `racer+0x28` |

When you learn something about the game, add it to the matching section there. Only rules
that apply to all work belong in this file.

## Verification

There is no test suite; the DLL log is the acceptance test. A change is done when:

- the cross-build is green and warning-free,
- `bash -n scripts/inject-proton.sh` passes,
- the in-game log shows `[build] matches the build these offsets were derived from`,
  `Race::Update hook FIRED`, and `[car] racer[i] ... pos=...` with plausible values.
