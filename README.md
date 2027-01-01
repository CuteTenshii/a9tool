# a9tool

A proof-of-concept cheat for Asphalt 9. It injects an ImGui overlay into the running game and
changes values on the client.

Only the Steam version of the game is supported for now, on Windows and on Linux through
Proton.

## Features

### Driving

| Feature | What it does |
|---|---|
| Speed hack | Runs the race simulation 1x to 10x faster |
| Speed hack (car only) | Speeds up only your car and leaves the race timer at 1x, so the clock no longer drifts and disqualifies you in multiplayer |
| Infinite nitro | Refills your nitro whenever it drops below 90% |
| Invulnerability | Stops collisions from wrecking your car |
| Instant respawn | Puts your car back on the road right after a wreck; the game waits 2 seconds. Wrecks still count. |

### Auto-pilot

| Feature | What it does |
|---|---|
| Auto-pilot | Lets the game's own AI drive your car |
| Speedrun driving | Option of the auto-pilot and the farm: fires a shockwave whenever the nitro bar is full and does 360s in jumps. It only drifts where the road really turns. With Infinite nitro it fires as often as it can, but not when the car is too fast for a corner ahead, and it drifts sooner at high speed. In one career event it cut the average time from 99.3 s to 95.7 s, over 3 races each |
| Take straighter roads | Option of the auto-pilot and the farm, off by default: wherever the road forks, picks the way that should be fastest, counting its length, its turns and how often the car was wrecked there. |
| Collect event items | Option of the auto-pilot and the farm, off by default: drives through the items an event puts on its tracks, such as gingerbread men or pizzas, and takes the road with the most of them at a fork. Can cost time: in one race it took detours at four forks and finished 18 s later. Items in a sharp turn can be missed. Confirmed in game with event items, a race without any is not tested yet |

### Races

| Feature | What it does |
|---|---|
| Race goals | Reports the finishing position or stats a career race or the solo reward of a daily or special event asks for. A reward for a fast time also changes your best time in that event |
| Free restart | Restarting a career race or daily event from the pause menu goes on with the attempt you already paid for, so it uses no more fuel or tickets, and works with none left. Unloading the tool in the middle of a race forgets that attempt |
| Restart if slower than my best | Option of Free restart, off by default: once a career race or daily event takes longer than your best time there, it restarts before the finish line, up to a number of times you set. Daily events use the BEST TIME the game shows; career races use the best one raced with the tool on. You can also type in a time to beat. Pauses while an auto-farm is on. |
| Dumb rivals | The AI cars in career races, daily events and special events weave across the road and never use nitro. Those close ahead of you drive straight until you have passed them. Your own car is left alone, on auto-pilot too. Off by default, with a slider for how badly they steer |
| Skip countdown | Starts career races, daily events and special events without the 3-2-1. The camera fly-by before it still plays. Off by default. Confirmed in game |
| Skip race mode explanations | Starts a race without the screen that explains its mode (Collector, Drift, Takedown and so on). Off by default, always on during an auto-farm. Confirmed in game |
| Ignore underpowered car warning | Starts a career race without the warning about your car's rank |

Race goals change the position and stats a career race reports, only as far as its goals ask.
A server that checks the race itself can still refuse them. Goals about the car you drive
(class, tier, model) stay as they are. Winning and stat goals are confirmed in game for
classic races, and winning for one other race type. Inject before starting the race: its
goals are looked up from the event it was started with.

### Auto-farm

| Feature | What it does |
|---|---|
| Auto-farm career race | Plays the career for you: starts with the race you start, then takes the next event on the map with flags left, switching to another of your cars when one is out of fuel. Can also repeat one event. Stops at a race limit or at a popup it does not know. Only spends tokens with the option below. Moving on to the next event and switching cars are confirmed in game, repeating one event is not yet |
| Auto-farm daily event | Repeats the daily event you start a race in until its solo rewards are won. Stops when tickets or fuel run out, at a race limit or at a popup it does not know. Only buys tickets with "Then pay with tokens" on. Repeating an event until its rewards are won is confirmed in game, running out of tickets or fuel is not yet |
| Auto-farm special event | Repeats the stage of a Showroom event, or the race of an event made of several races such as "Jingle all the way", until its rewards are won. Stops when tickets or fuel run out, when a race wins nothing new with Race goals on, at a race limit or at a popup it does not know. Never uses autoplay or skips conditions, and only pays for tickets with "Then pay with tokens" on. Repeating a stage or race, winning its rewards and running out of tickets are confirmed in game, finishing a stage or running out of fuel is not yet |
| Auto-farm Multiplayer Series | Plays Multiplayer Series matches one after another: on the Multiplayer Series page it presses GET READY, chooses a fuelled car, drives the match and goes through the results, including promotions and the rewards at the end of a series. Can stop at a race limit, a local time, a promotion or a series reward claim. Stops when no usable car has fuel. Confirmed in game, including promotions and the end of a series |
| Claim free fuel refills | Option of the auto-farms, off by default: refills an empty tank with the refill popup's free Claim button while the game still offers one, then races on with the same car. Confirmed in game |
| Claim free ticket refills | Option of the daily and special event farms, off by default: once too few tickets are left for a race, claims more with the ticket popup's free Claim button while the game still offers one. Confirmed with daily event tickets; the Showroom popup is not tested yet |
| Then pay with tokens | Option of the two above, off by default: once no free claim is left, spends your real tokens with the popup's token button, up to a limit per farm run (100 unless you change it). Fuel is only paid for when none of your usable cars has any. Tickets are always refilled completely, so every missing one is paid for. The farm stops, and shows the price, when a refill would go over the limit. Confirmed in game with event tickets, fuel is not tested yet |
| Farm status window | On by default: a small window with what the farm is doing, the races, the run time, the average time per race and the tokens spent. Ignores clicks while the menu is closed; with the menu open you can drag it and stop the farm from it. When a run ends, it stays up with the reason until you close it or start another run. Not tested in game yet |

### Rewards and garage

| Feature | What it does |
|---|---|
| Auto-claim | Claims finished daily goals and challenges in the main menu |
| Auto-claim card packs | Claims the Premium Pack when it is free and the Bonus Packs you have left. Never spends tokens |
| Auto-claim free pack | Claims the Classic Pack once its timer has run out |
| Auto-claim VIP pack | Claims the free daily pack of your VIP level once its timer has run out |
| Auto-claim Legend Season | Claims the season tiers you have reached, like the CLAIM NOW button. Skips the "tier unlocked" popup, never buys tiers, and leaves mission rewards alone |
| Auto-claim event passes | The same for the passes of special events, such as "Jingle all the way". Claims when the main menu or an event's page opens, and never buys a pass. While a farm runs, the "tier unlocked" popups are skipped even with this off, because the farm would stop at them. Confirmed in game |
| Auto-claim collector rewards | Claims the "Collector Rewards" of special events such as "Jingle all the way", given for completed conditions, when the main menu or the event's page opens. Not for Showroom events. Confirmed in game |
| Auto-claim career map rewards | Claims the unlocked rewards between career events, such as "10 Tokens" |
| Credits multiplier | Claims the "multiply your credits" offer after a race, while you have some left, with the needle on the highest multiplier |
| Ignore linked ads platform | Skips the "Free Bonus Credits unavailable" block on accounts once linked to a platform that has ads, so the free claims can be sent. The server can still refuse them |
| Skip Triumph reward screen | Shows a short message instead of the "Triumph reward unlocked" screen, whose CLAIM button only closes it. Not confirmed in game yet |
| Auto-unlock cars | Unlocks new cars when the main menu opens and you have all their blueprints, like the UNLOCK CAR button, one car at a time. Leaves cars sold for credits or tokens and cars built from parts alone. Unlocking is confirmed in game. Also skips the "You have enough blueprints" screen for new cars; that part is not tested in game yet |
| Auto-assemble cars | Assembles cars built from parts, such as the LEGO Technic Lamborghini Revuelto, when the main menu opens and a part is ready, like the ASSEMBLE button, one part at a time. Assembling is confirmed in game. Also skips the "Part ready to build" screen; that part is not confirmed yet |
| Auto-star up cars | Gives your cars their next star when the main menu opens and they have enough blueprints, like the STAR UP button, one car at a time. Uses up the blueprints and cannot be undone. Never unlocks new cars or buys upgrades. Also skips the "You have enough blueprints" screen for star-ups; that part is not tested in game yet. |
| Auto-upgrade cars | Buys upgrade stages with credits for your cars that match the filters, cheapest first, one at a time, when the main menu opens. Filters: class, stars, rank, which stats, and the highest stage. Stops before your real balance drops below the credits to keep (1,000,000 unless you change it), or when the game refuses an upgrade. Cannot be undone. Never spends tokens. "Apply import parts" also uses up the import parts you have, by rarity, on your own cars once no stage can be bought: the highest rank first, for credits, and never wildcard parts (epic parts are not tested in game yet). Off by default. "Include FREE TRY cars" adds the cars an event lends you, once you have opened its car list or the car's page; you may lose those upgrades when the event ends. The menu says why nothing is bought. Buying stages is confirmed in game, FREE TRY cars included. Stopping after a refusal is not tested yet |

Every successful auto-claim shows a short message on screen.

### Display and replays

| Feature | What it does |
|---|---|
| Minimap and world ESP | Shows the other cars on a minimap panel, or as boxes on track |
| Custom FOV | Scales the race camera's field of view from 60% to 180% |
| Always show names on cars | Keeps the names above all other cars on during a race. The game only shows them on cars up to 3 places ahead of you and within 60 m, and fades them out with the distance |
| Show distance on cars | Adds how far each car is from yours, in metres, below the player's name above it |
| Show ping in race results | Adds each player's ping in milliseconds next to the name in the results of a multiplayer race. The game only shows a colored icon for it |
| Show real platform icons | Shows which platform each player is on (Android, Xbox, PlayStation and so on) instead of just mobile, PC or console. Icons this version of the game does not have stay generic |
| Replay controls | A window with a time bar, pause and speeds from 0.1x to 4x, shown with the menu while the replay after a race plays. It can also show the game's race HUD with the names above cars, and the other cars' nitro. |

### Spoofed values

| Feature | What it does |
|---|---|
| Credits and token spoof | Shows balances you choose. The server keeps the real ones |
| Garage level spoof | Makes the client read a garage level you choose |
| Show all cars as owned | Shows every car as owned in this client. The server keeps your real cars, and the farm, auto-unlock and auto-star up still go by them. If you start a race or upgrade a car you do not own, the game sends that request to the server. Not tested in game yet |
| Multiplayer rank spoof | Shows a league and division you choose, such as Bronze III, as your multiplayer rank. The server and other players keep seeing the real one, and your points stay real |

The HUD caches the numbers it shows. A changed value can be live in the game logic while
the screen still shows the old one, until the next update from the server.

### Data sent to the server

| Feature | What it does |
|---|---|
| Block analytics | On by default: empties the reports about what you do that the game sends to its server (`SendClientTrackingEvents`). An empty report still goes out, because the game hangs when one is missing |
| Block evidences | Always on, two layers: the violation detector's only writer is blocked, so nothing is ever recorded, and the serialiser every race-end request shares (career, daily, special, party, endurance, gauntlet, roguelike, championship) sends its "evidences" list empty besides. Each finish logs what its request carries. The "tamperedHoneyPots" next to them, and the evidences the server already holds on your profile, are not this tool's records and are left alone |
| Reconnect | Goes back to the splash screen and connects to the server again, as Retry on the game's connection error does. Turns the farm off. Only works in the menus, not in a race. Not tested in game yet |
| Reset device ID | Deletes the random ID that tells the game's server which device this is, after asking you to confirm. The game makes a new one when you restart it. The old ID cannot be restored, and you may have to log in again. Deleting it works in game; the new ID after a restart is not confirmed yet |

### Debugging

| Feature | What it does |
|---|---|
| Value scanner | Finds, inspects and freezes values in memory |
| Driving log | Debug option: writes your car's speed, nitro use and race time to the log |

## Supported game build

The addresses in `cheat/offsets.h` belong to one build of the game:

| Field | Value |
|---|---|
| `TimeDateStamp` | `0x6b20191d` (linked 2026-12-14) |
| `SizeOfImage` | `0x072fe000` |

On any other build, a9tool skips the race hooks and shows a warning at the top of the
menu. The overlay and the value scanner still work. To support a new build, follow
"Re-deriving offsets after a game update" in [AGENTS.md](AGENTS.md).

## Build

Fetch the submodules (Dear ImGui and MinHook) first:

```sh
git submodule update --init
```

### Windows

You need [CMake](https://cmake.org/download/) 3.20 or newer, and Visual Studio 2022 or its
[Build Tools](https://visualstudio.microsoft.com/downloads/#build-tools-for-visual-studio-2022)
with the "Desktop development with C++" workload.

```powershell
.\scripts\build.ps1
```

This writes `build\cheat\Release\a9cheat.dll` and `build\injector\Release\a9inject.exe`.

### Linux

You need CMake 3.20 or newer and the MinGW-w64 cross-compiler (`x86_64-w64-mingw32-g++`).
CMake picks the toolchain file on its own.

```sh
cmake -S . -B build && cmake --build build -j
```

This writes `build/cheat/a9cheat.dll` and `build/injector/a9inject.exe`.

## Run

### Windows

```powershell
.\scripts\inject.ps1
```

The script starts the game through Steam if it isn't running, then injects. The injector
waits up to 60 seconds for the game to load Direct3D. If it reports "access denied", run
the script as Administrator.

### Linux (Steam Proton)

Launch the game from Steam at least once so its Proton prefix exists. Then:

```sh
./scripts/inject-proton.sh            # start the game if needed, then inject
./scripts/inject-proton.sh --dry-run  # print the command without running it
```

The script finds the game, its prefix and its Proton version from Steam's own files. Use
`--proton` to pick another Proton version.

## Use

| Key | Action |
|---|---|
| `INSERT` | Open or close the menu |
| `END` | Unload a9tool |

After `END` you can inject again without restarting the game.

Settings, window sizes and window positions save to `a9tool_settings.ini` in
`%LOCALAPPDATA%`, within a few seconds of a change and again when you unload.

### Value scanner

1. In the Scan tab, choose a type, enter the number the game shows and click **First scan**.
2. Change that number in the game.
3. Enter the new number and click **Next: exact**. If you can't read it, use **Changed**,
   **Increased** or **Decreased**.
4. Repeat until a few addresses are left, then click one to inspect the memory around it,
   or **freeze** it to rewrite its value every frame.

The HUD rounds decimals, so use the Float type with a tolerance for those.

## Troubleshooting

| File | Written by | Where |
|---|---|---|
| `a9inject_log.txt` | Injector | The folder you ran it from (the repo root with the inject scripts) |
| `a9cheat_debug.txt` | DLL | `%TEMP%` |
| `a9cheat_crash_<pid>.dmp` | DLL, after a crash | `%TEMP%` |

Under Proton, `%TEMP%` is inside the game's prefix:
`steamapps/compatdata/1815780/pfx/drive_c/users/<user>/AppData/Local/Temp`.

- If the race features do nothing, look for the `[build]` lines in `a9cheat_debug.txt`. A
  `MISMATCH` line means the game has updated.
- If the injector says a9cheat is already running, press `END` in the game first.

## How it works

1. The injector creates a throwaway Direct3D 12 device in its own process and reads the
   addresses of the functions to hook. Creating a second device inside the game can crash it.
2. It maps the DLL into the game by hand instead of calling `LoadLibrary`, and passes
   those addresses along.
3. The DLL hooks `Present`, `ResizeBuffers` and `ExecuteCommandLists` to draw the overlay,
   and `Race::Update` to run the race features on the game's own thread.
4. Before it hooks a game function, it checks the build and confirms that the address
   points at executable code.

```
cheat/       the injected DLL: hooks, game structures, features, utilities
injector/    a9inject.exe
scripts/     build.ps1 and inject.ps1 (Windows), inject-proton.sh (Linux injection)
tools/       Python helpers for finding offsets
docs/        feature guide, notes on the game's internals
vendor/      Dear ImGui and MinHook submodules
```

## Contributing

[docs/feature-guide.md](docs/feature-guide.md) walks through adding a feature, from finding
the offset to the menu control. [docs/game-internals.md](docs/game-internals.md) describes how
the game works behind each feature. [AGENTS.md](AGENTS.md) covers the project's rules, the
Proton details and how to update the offsets.
