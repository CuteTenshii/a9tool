# a9tool — agent manual

DLL-injection harness for a D3D12 racing game: an ImGui overlay plus client-side
modifications, built to test what the server actually validates. Read `README.md`
for the feature/architecture view and `docs/feature-guide.md` for the end-to-end
"add a feature" walkthrough; this file is the working manual. When something does
not work, exhaust alternative approaches before concluding it cannot work — every
hard-won fix below came from that rule.

## Build (Linux cross-compile)

The root `CMakeLists.txt` auto-applies `cmake/mingw-w64.cmake` on a Linux host,
so plain CMake just works:

    cmake -S . -B build && cmake --build build -j 8

Outputs: `build/cheat/a9cheat.dll`, `build/injector/a9inject.exe`. The MinGW
cross-build links `-static`; verify neither import table leaks a MinGW runtime
DLL (`x86_64-w64-mingw32-objdump -p <binary> | grep 'DLL Name'`) — those DLLs
do not exist inside the game process. Windows builds use Visual Studio (MSVC,
not MinGW): `.\scripts\build.ps1` finds VS via `vswhere`, and the root CMakeLists pins
the static CRT (`CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`) for the same
no-runtime-DLL reason. MSVC output lands in `build/<target>/Release/`.

## Inject (Steam Proton)

    ./scripts/inject-proton.sh            # game already running
    ./scripts/inject-proton.sh --launch   # starts the game, waits up to 240 s for it
    ./scripts/inject-proton.sh --dry-run  # prints the resolved env + command

The script auto-detects appid, compat prefix, and the exact Proton build from
Steam's own files (appmanifests, `libraryfolders.vdf`, `compatdata/<appid>/config_info`).
Modern Proton hard-requires `STEAM_COMPAT_CLIENT_INSTALL_PATH` — a KeyError in
`setup_prefix` means it is missing.

Vtable discovery probe (no process wait, no injection — the fast diagnostic for
any Proton/driver change):

    env STEAM_COMPAT_DATA_PATH=<compat> STEAM_COMPAT_CLIENT_INSTALL_PATH=~/.steam/steam \
        SteamAppId=1815780 WINEDLLOVERRIDES="dxgi,d3d11,d3d12,d3d12core=n,b" \
        <proton> runinprefix build/injector/a9inject.exe --probe

Always use Proton's `runinprefix`, never `run`: `run` deletes the prefix's `S:` drive,
which the game reads its files from, and a game that is still loading then crashes on
`Failed to open '/shaders/...'`. `runinprefix` skips Proton's DLL overrides, hence
`WINEDLLOVERRIDES`: without it the injector measures Wine's dxgi.dll instead of DXVK's.

Never overlap two launches: a second `steam -applaunch` while the first
instance is still booting makes the game exit on its second-instance signal
(no crash dump, the wrappers just vanish). `--launch` therefore refuses while
the game is running or starting. A bare `pgrep -f` also matches the reaper/bwrap
wrappers, which embed the exe path; only the game has it as `argv[0]`, which is
what the script's `game_running` checks. The injector then waits up to 60 s for
the game to load its D3D12 modules. Hard-killing a live session can orphan
Proton's xalia crash handler; check for leftovers before blaming the injector.

## Logs — the evidence chain

- Injector: `a9inject_log.txt` in the repo root (Proton routes console apps into
  a wineconsole window, so the injector mirrors its output to a file — there is
  no other way to see it from the host).
- DLL: the game process's working directory — under Proton that is
  `compatdata/<appid>/pfx/drive_c/users/<user>/AppData/Local/Temp/a9cheat_debug.txt`
  (the script tails it). On Windows: `%TEMP%`.
- Crashes: the VEH handler appends a register dump and writes
  `a9cheat_crash_<pid>.dmp` next to the log. Start every failure investigation
  here, not in theories.

## Non-negotiable invariants

- **All game addresses live in `offsets.h`.** No raw hex in feature or hook code.
  Anything unresolved stays 0 and its consumers stand down via gates like
  `GET_GARAGE_LEVEL_RVA != 0` — never guess an RVA.
- **`logger::write()` is the only logging path** (printf-formatted, append-atomic).
  Never add a `wvsprintfA` helper: it silently mishandles `%p`/`%f`.
- **Wine guard:** the DLL refuses in-process D3D12 vtable discovery when
  `ntdll!wine_get_version` exists — probing DXGI inside the game is fatal under
  Proton. Do not remove it; fix injector-side pre-discovery instead.
- **One instance:** the DLL owns the named mutex `a9tool_a9cheat_active` and
  refuses a second start; the injector checks it before mapping. Manual-mapped
  images are invisible to `EnumProcessModules` — the mutex is the only reliable
  already-injected tell.
- **Cross-process addresses are rebased:** the injector resolves every IAT
  import and every vtable hint through the owning module's *target-process*
  base (wine maps system DLLs at different bases per process). Hand-written COM
  GUIDs must be checked against the MinGW SDK headers — two were wrong for
  months and only surfaced under Proton.
- MinGW (the Linux cross-build) has case-sensitive headers: use `<windows.h>`,
  not `<Windows.h>` — irrelevant under MSVC on Windows.
- `utils/comptr.h` instead of `<wrl/client.h>` (unreliable under MinGW).
- The view-projection matrix is row-major (DirectX).

## Hooks & lifecycle facts

- All feature logic runs inside the `Race::Update` trampoline on the game
  thread; the overlay runs in `Present`. Every hook body opens with
  `hookguard::Scope`, and shutdown drains that count before freeing anything —
  or stays resident-but-inert, because a manual-mapped image cannot be unmapped.
- INSERT toggles the menu, END unloads (and releases the one-instance mutex, so
  END → re-inject is legal). Known issue: `GetAsyncKeyState` polling is
  unreliable under wine — if hotkeys stop responding, reroute them through the
  WndProc subclass (installed during imgui init).
- The DLL's `[build]` log line must match `EXPECTED_*` in `offsets.h` or the
  race hooks are skipped by design — a guard firing is the first thing to check
  after a game update.

## Re-deriving offsets after a game update

RVAs always move; struct offsets sometimes do (the 2026-11-20 update moved the
racer vector +8). Three techniques:

1. **AOB matching.** `RACE_UPDATE_PATTERN` in `offsets.h` resolves at runtime,
   no Binary Ninja needed. For other anchors, byte-scan the new exe on disk for
   old-build function bytes (`tools/rederive_rvas.py` has the section parser).
2. **Serialiser decoding.** Find the serialiser via its field-name strings, then
   walk the name/offset lea pairs — current field-lea shape is
   `48 8D 46 <imm8>` (older builds used `49 8D 4x <imm8>`; the decoder accepts
   both). `python3 tools/decode_racer_state.py [exe]` does this end to end, and
   readable field names out the far side is the proof the function is real.
3. **Salt-function xrefs** for the encrypted accessors. They come in families,
   one per salt function, so prologue matching ties between siblings; instead
   `bn_function_xrefs_to` on the family's salt fn lists exactly its members.
4. **Check what a struct is for before writing to it.** `racer+0x28` was taken
   for a nitro container for two builds. It is the per-car violation detector:
   its updates compare values with limits and call `0x46c5140` to record a code
   and a timestamp. The matching "nitro segments" are track sections, and the
   "fraction" is the car's position in one. Never write to any of them.
   `0x46c5140` is also the records' only writer, and `features/evidence.cpp`
   keeps it from recording. The same file hooks `0x43f5ac00` as a second layer:
   the one serialiser every race-end request writes its anticheat section
   through (career, daily, special, party, endurance, gauntlet, roguelike and
   the championship rounds all call it) gets the section's "evidences" vector
   pointed at an empty one for the call, and logs the count it would have
   carried. The stats a finish request takes end in that section
   ("quarantineData"): the records at `stats+0x120` (`RACE_STATS_EVIDENCES`),
   "tamperedHoneyPots" at +0x138, an 8-byte "encryptedEvidencesHash" at +0x150.
   MultiplayerSeries, Tournament, Tutorial, SplitScreen and the autoplay
   finishes send no anticheat section at all. The profile's own "evidences"
   (with `evidenceThreshold` and `evidenceWeightMultiplier`) are the server's
   accumulated record mirrored back for matchmaking; no request in the game's
   inventory sends them, so they are left alone, and so are the honeypots.

## Binary Ninja MCP

Registered in `opencode.json` as `binary-ninja` (streamable HTTP at
127.0.0.1:24642; BN must be running). Files opened in the UI are not active for
MCP until `bn_binary_view_set_active` — pick the **PE** view, not Raw. RVA =
VA − `0x140000000`, and watch the digit count. `bn_memory_read` reads the file
image, so `.data` bytes come back as zeroes. Useful tools:
`bn_function_il` (hlil), `bn_function_disassembly`, `bn_function_xrefs_to`,
`bn_function_list` (start/length ranges), `bn_string_list` (query substring).
`tools/bn.py` is a standalone CLI client for the same server;
`tools/rederive_rvas.py` still expects one under the name `bn.sh`.

## Current build state

Game build linked 2026-12-14, delivered 2026-12-19:
`TimeDateStamp=0x6b20191d`, `SizeOfImage=0x072fe000`.

Pinned: `Race::Update 0x46de0f0` (AOB), serialiser `0x463a1d0` (every `RS_*`
offset unchanged), racer vector at `race+0x178..0x180`,
garage level getter `0x37ddc90` (`profile+0x298`). The
`RACER_*` slots are unchanged. The local
player is the only racer with a drive controller (`RACER_DRIVE_CONTROLLER`). `PA_MARK` is
only the fallback: it is 1 for AI cars, but 2, 3 or 4 for the player depending on the race.
Check the `[race] the player's car is racer …` log line after every update.

The state serialiser's caller chain turned out to be the "raw_observations"
recorder: the state it is handed is a copy inside a recording vector, not the
live object. The hook is diagnostic
only; resolve() never uses its pointer as a write target.

The race features go through the car interface at `racer+0x50` (`CAR_VT_*`,
`game/car.cpp`), not through a RacerState: position, velocity and nitro are its
getters, and nitro is refilled with the game's own gain call. Invulnerability
hooks the wreck-state setter `0x47d9440`, and finds the local physics through a
forwarding wrapper (`PHYSICS_WRAPPER_VTABLE_RVA`); the speed hack repeats the race step
`0x5682d0` within a frame, because the AI steers once per step and drives badly on long
ones. Auto-pilot sets the drive mode of the local player's controller
(`racer+0x20`, queried with `DRIVE_CONTROLLER_ID`), the call the `EnableAutopilot` tutorial
script ends in, but with mode 2: the script's mode 1 leaves nitro to the player. Unloading
puts the old mode back. Speedrun driving (`features/speedrun.cpp`) hooks `AI_APPLY_NITRO_RVA`,
which gets the nitro level the AI wants on every step; nitro fired any other way is switched off
again one step later. A shockwave (level 3) only comes from a completely full bar, and must not
start in the air. Plain nitro hardly adds speed. `features/rivals.cpp` spoils the
result of the AI's steering (`AI_STEER_RVA`) for every car but the player's, which the same
function steers on auto-pilot. The steering result also says whether to drift
(`AI_STEERING_DRIFT`), which speedrun driving only allows where the road turns.
With infinite nitro it also ends a burn before corners: `route::ahead` follows the roads the AI has
planned, and `features/corners.cpp` gets a safe speed from their shape. Its cornering (28 m/s²) and
coasting (5 m/s²) come from logged runs. To compare changes, count the `[drive] hit` and `[drive] wreck`
lines, not only the times.
`features/route.cpp` hooks the AI's choice at a fork (`AI_CHOOSE_ROAD_RVA`): unless told to pick
at random, the AI takes the track's default road. The car's route calls it for every road it
plans ahead, whenever the car enters a new one. It compares roads by length plus 0.5 m per degree
of turning, a cost fitted to the `[drive]` lines of 43 logged runs. A wreck adds to the road that was chosen, not to
the one the game has the car on, which can already be the neighbour (`a9tool_roads.bin`).
`features/pickups.cpp` steers at the items of events (gingerbread men, pizzas). Tracks hold them as
collectibles of the types `0xc` to `0xe`. An event can swap one type for another, such as `0xd` for
`0xc`, and an item is only available while the car is within 300 m. After the finish a car drives on
behind the results screen, so ignore what is logged from then on. The race has no list of them, so the constructor and the
destructor are hooked. The steering is the AI's own `AI_STEER_TO_POINT_RVA`, with the target
replaced for that one call.
`features/countdown.cpp` turns on the game's own skip flag (`COUNTDOWN_SKIP_FLAG_RVA`) while the
countdown starts. Do not end it later: on tracks with a start scene the countdown's update slot is
empty, the scene runs it, and the race's skip method (vtable slot 0x18) starts the cars while the
scene plays on. The AI's times vary by up to 2 s in the same
event, so compare averages, with "Log driving data" on. Race goals override the end-of-race
check
`GOAL_MET_RVA` and the display states from `GOAL_LIVE_STATES_RVA`; to find them again,
look for the 0x22-case switch that returns one race stat per case. Career races use neither:
they send a RaceStats through `CAREER_FINISH_RACE_RVA` (it holds the string
`CareerFinishRace`), and the flag shows the profile's answer. The hook there raises only the
stats the race's goals need. The id in that request is new for every attempt; the event id
comes from the start request before it (`CAREER_START_RACE_RVA`). The event's definition has a
vector of goals, and each goal is itself a vector of conditions plus an id. Both are 0x20
bytes, so they are easy to mix up. The pause menu's restart cancels the attempt from inside
`PAUSE_ASK_RESTART_RVA`, loads the menu and sends a new start request, which costs fuel again.
`features/restart.cpp` holds both requests back and replays the first start's answer; the
attempt id in it is the one the finish request sends. Daily events do the same with their own
requests. A cancel may only be dropped when its callback ignores the result, so check that again
when the log says "the cancel has to be sent". `features/best_time.cpp` restarts by itself: it
opens the pause menu through the race HUD's slot `HUD_VT_PAUSE`, then makes the calls the game
makes after its popup. It counts the race time from the start request on, because
`race_running()` takes a pause, or a frame longer than 500 ms, for a new race. A daily event's best
time comes from the event itself (`DAILY_EVENT_VT_BEST_TIME`, in microseconds). Auto-claim runs from
`UPDATE_REWARD_BADGE_RVA`, which already walks every claimable reward on the main thread, and
calls the claim services directly; they hold the strings `ClaimDailyTasks` and
`ClaimAllMissionReward`. The credits multiplier hooks the end-race screen where its offer
panel finishes appearing (`ENDRACE_PANEL_SHOWN_RVA`), and once the screen is in its
claimable state calls the CLAIM button's own click handler. The needle's position decides the
multiplier, so the hook stops the gauge and moves the needle to the best segment first. Card packs run from the same
menu refresh as auto-claim and send the requests themselves (`BUY_PACK_RVA` and the two
after it), because the popups' handlers block until the server answers. Beware the
look-alikes in those popups: the model's slots `0x30` and `0x38` only finish the pack
tutorials. Legend Season rewards (`features/season.cpp`) use that menu refresh too: the
provider's season system hands out the current season, and one request claims every pending
tier. Its service also holds the request that buys tiers, one slot earlier. Event passes are
the same class, told apart by `SEASON_VT_EVENT`; the season system keeps them all in
`SEASONS_LIST`. The "Collector Rewards" of special events (`features/collector.cpp`) are goals
of the special event, listed by the daily events object (`DAILY_EVENTS_SPECIAL_BACK`).
`A24_COLLECTOR_REWARDS_SCREEN` is unrelated: it shows the results of a Collector mode race.
Both also start from the event's own pages, see `claims::screen_shown`. Career map
rewards (`features/map_rewards.cpp`, "satellites" in the game's names) belong to career
events: the walk goes career, seasons, events, and `ClaimSatelliteReward` takes the event's
id. The career service's later slots are cheat requests, never call them. Star-ups
(`features/star_up.cpp`) are the request `UnlockUpgradeTier`, with the tier from the car's stats.
`UnlockAssemblyStage` next to it looks like the star-up but is refused for a car you own. The
ready check is the garage's own: blueprints owned against needed, both from the car's stats
object. The "You have enough blueprints" popup lists cars by kind (`SHOW_CAR_NEWS_RVA`) and does not open
for an empty list, so the same file leaves the star-ups out. The Triumph reward screen needs no request: its CLAIM button only closes it, so `features/triumph.cpp`
skips it at `SHOW_TRIUMPH_REWARD_RVA`, one of four handlers `sub_14281dce0` picks from.
The career farm (`features/farm.cpp`) presses the game's own buttons: every screen passes
`SCREEN_OPENED_RVA`, and each click calls the handler behind the button. Opening a screen runs
a nested main loop that returns when the screen closes, so clicks are made while the game
dispatches a message (`LOOP_DEPTH_RVA`), never from a frame hook. The window's own messages
arrive on another thread. The map opens a car list first, and START is on the screen after
it. The value behind `LISTED_CAR_VT_STATS` slot `0xa8` is the car's rank, not its id. The
car also hands out its fuel (`LISTED_CAR_VT_FUEL`), so the farm skips empty cars in the list. Some events lend cars you do not own ("FREE TRY", `LISTED_CAR_VT_FREE_TRY`). The
car selection swaps START for a "skip maintenance" button when the tank is empty. It opens the
refill popup, which pays tokens only when it answers 0 (its token button). The free claim is a
separate widget in it (`REFILL_CLAIM_WIDGET`), the same class as the credits multiplier's. Daily events ("TLE") use the same car list and START classes under other
vtables, with a hub screen in place of the map. Each solo reward card on it holds its goal,
which knows its conditions, its limit and how often it was won (`game/daily_event.cpp`). Special
events (the Showroom, "Vault" in the game's names) use the same classes again, with one hub per
stage (`game/special_event.cpp`) and their own start and finish requests. The buttons next to
NEXT there cost tokens or start an autoplay. Both hubs open their ticket popup in vtable slot
`HUB_VT_REFILL_TICKETS`. It has the fuel popup's free claim widget, but stays open after a
claim. Events made of several races ("Activation") send
the daily events' requests from their own hubs (`ACTIVATION_HUB_VTABLE_RVAS`), with the daily
events' START screen and ticket popup. The two hubs differ only in the car list they open. The
token buttons (`farm.cpp`, `pay`) are the only thing in this tool that spends tokens. Their price
is read first (`game/refill_popup.cpp`) and held against the user's limit and the real balance, not
the spoofed one. Above a price set by the server the game asks "Please confirm" from inside the
button's handler (`SPEND_POPUP_VTABLE_RVA`). To
find a screen's NEXT button, read its key handler in vtable slot `0xa8`.
Career fuel ("maintenance" in the game's names) is booked by the server when a race starts: telling the client that the season pass gives unlimited fuel was tested, and
the fuel still drained. The daily limit on
the credits multiplier is the server's too: with the client's count (`adsReplacementRemaining`)
faked, the offer appeared, but the claim was refused. To name slots after an update, find a `::scripting::Racer::*`
string: in the registration code the handler is loaded just *before* its name, and it ends
in the vtable slot.

Never drop a request to the server: they are numbered, and the one after a gap leaves the game
stuck on "being synchronized with the server". `features/analytics.cpp` therefore sends the
activity reports without their events.

Respawns belong to the manager at `racer+0x18` (`RESPAWN_*`): its update counts 2 s after a wreck, then
calls its own respawn with reason 1. `features/respawn.cpp` makes that call at once. The respawn is
only queued, the next physics step carries it out.

The replay after a race runs in the engine: a component of the race records every car, a second one
plays the recording back on its own clock (`REPLAY_CLOCK_UPDATE_RVA`). The cars read that clock only
when the replay starts and then move with the race step, so changing the clock alone does nothing.
`features/replay.cpp` seeks by stopping the replay, setting the time and starting it, as the game does
when it loops. Pause and speed act on the race step, in `features/speedhack.cpp`.
The race HUD stays in memory during a replay, but the game hides it (`game::hud::set_visible`), and the
replay screen covers the race's screen. The UI of a covered screen is neither updated nor drawn: both
ask `SCREEN_SHOWN_RVA`, which `game/hud.cpp` answers for the HUD's screen. The ESP boxes are placed with
the pose of the race camera in replays, so they do not need the HUD.
The game shows no names above cars unless the race state is 3, which it no longer is in a replay, so
`features/car_names.cpp` skips that condition there.
The "replay" files named in the exe's error strings are particle effects.

The game's own UI can be changed: a text label's slot `LABEL_VT_SET_TEXT` takes any string made with
`CREATE_STRING_RVA` (`game::text::set_label`). `features/result_ping.cpp` does that in the
multiplayer results. The game spells the icons there `lattency_icon_*`; `connection_icon` elsewhere
only means "online".

The names above cars are the "flying HUD" in the game's names. `UPDATE_TAGS_RVA` decides every frame
which ones show, by the position in the race and the distance; the opacity is set separately, when a
tag is drawn. `features/car_names.cpp` overrides both. The name is written by the same "user info"
class as in the multiplayer results, so its label takes any text (`game::text::set_label`). The same
update hands out the race camera, which projects world positions to the screen (`game/hud.cpp`); the
world ESP uses it.

The game knows every player's exact platform and shows a generic icon unless it matches your own
(`SHOW_PLATFORM_ICON_RVA`). `features/platform_icon.cpp` loads the exact icon in place of the generic
one, and the generic one when that fails. The file names in the `.pack` files are hashes, so which
icons exist only shows in game.

The device ID ("HDIDFV") is a random UUID in the game's encrypted store, which is one entry in
Windows' Credential Manager (`Gameloft_LSS_<exe name>`) and also holds other keys, so
`features/device_id.cpp` removes only that key. `HDIDFV.bin` is a fallback the game reads when the
key is missing. The `deviceId` in `Documents/Gameloft/.../device_launch_info` is a different number.

The credits and token spoof replaces one entry in the wallet's vtable (`WALLET_VTABLE_RVA`)
instead of hooking the getter: the linker merged that getter with identical ones of unrelated
classes. Such an entry must be put back on unload, `MH_DisableHook` does not know about it.

Zeroed on purpose: `Race::Setup` (Debug readout only).

## Verification

There is no test suite. A change is done when the cross-build is green and
warning-free, `bash -n scripts/inject-proton.sh` passes, and the in-game log shows the
expected lines: `[build] matches the build these offsets were derived from`,
`Race::Update hook FIRED`, `[car] racer[i] ... pos=...` with plausible values. The DLL
log is the acceptance test.
