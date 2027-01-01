# Game internals

What we know about the game behind each feature: how it works, what was tried, and what to
watch out for. Offsets named in capitals are in `cheat/offsets.h`; file paths are relative
to `cheat/`. The project's rules are in [AGENTS.md](../AGENTS.md).

- [Cars and racers](#cars-and-racers)
- [Driving and AI](#driving-and-ai)
- [Race goals and restarts](#race-goals-and-restarts)
- [Rewards and claims](#rewards-and-claims)
- [Farms](#farms)
- [Replay](#replay)
- [Game UI](#game-ui)
- [Network and identity](#network-and-identity)
- [Wallet](#wallet)
- [Anticheat records](#anticheat-records)

## Cars and racers

### Finding the player

The local player is the only racer with a drive controller (`RACER_DRIVE_CONTROLLER`).
`PA_MARK` is only the fallback: it is 1 for AI cars, but 2, 3 or 4 for the player depending
on the race.

### Car interface

The race features go through the car interface at `racer+0x50` (`CAR_VT_*`, `game/car.cpp`),
not through a RacerState. Position, velocity and nitro are its getters, and nitro is refilled
with the game's own gain call.

The state serialiser's caller chain turned out to be the "raw_observations" recorder: the
state it is handed is a copy inside a recording vector, not the live object. The hook is
diagnostic only; `resolve()` never uses its pointer as a write target.

### Invulnerability

Hooks the wreck-state setter `0x47d9440`, and finds the local physics through a forwarding
wrapper (`PHYSICS_WRAPPERS`).

### Speed hack

Two modes, both in `features/speedhack.cpp`:

- The original repeats the race step `0x5682d0` within a frame, because the AI steers once
  per step and drives badly on long ones. This speeds up the physics, AI and the race timer
  alike, which is why the clock drifts and the game is disqualified in multiplayer.
- "Speed hack (car only)" leaves the timer at 1x and works inside the physics step
  `0x47c88a0`. Each step asks `0x47c2d70` for the top speed and scales the velocity of the
  rigid body (`physics+0x18`) down to it, so a velocity written from outside does not last.
  The feature multiplies that limit for the player's car, and adds the acceleration after the
  game's own speed assist `0x47bb830`, through the body's velocity setter.

The position and velocity the car getters return are copies. Writing to them does nothing: a
car "moved" that way at 10x covered exactly its normal distance.

`game::car::physics()` follows the view at `0x2008` before the car, through vbtable entry `0x0c`.
The view at `0x2018`, through entry `0x08`, leads to the interface that publishes those copies
(vtable `0x6547758`). The wreck hook never sees that object, so using it breaks invulnerability
as well.

Multiplayer uses other classes on the way there. The player's car (vtable `0x65dfa48`) contains
the plain car `0x108` bytes further back, and its forwarding wrapper is `0x65e0bf0`. The physics
itself has four interface vtables (`PHYSICS_INTERFACES`), all in front of the same object. When
the log says `unexpected vtable`, look at what that vtable's first thunks subtract and add it.

### Respawns

They belong to the manager at `racer+0x18` (`RESPAWN_*`). Its update counts 2 s after a
wreck, then calls its own respawn with reason 1. `features/respawn.cpp` makes that call at
once. The respawn is only queued; the next physics step carries it out.

## Driving and AI

### Comparing changes

The AI's times vary by up to 2 s in the same event, so compare averages, with "Log driving
data" on. Count the `[drive] hit` and `[drive] wreck` lines too, not only the times. After
the finish a car drives on behind the results screen, so ignore what is logged from then on.

### Auto-pilot

Sets the drive mode of the local player's controller (`racer+0x20`, queried with
`DRIVE_CONTROLLER_ID`). This is the call the `EnableAutopilot` tutorial script ends in, but
with mode 2: the script's mode 1 leaves nitro to the player. Unloading puts the old mode
back.

### Speedrun driving

`features/speedrun.cpp` hooks `AI_APPLY_NITRO_RVA`, which gets the nitro level the AI wants
on every step. Nitro fired any other way is switched off again one step later.

- A shockwave (level 3) only comes from a completely full bar, and must not start in the air.
- Plain nitro hardly adds speed.
- The AI's steering result also says whether to drift (`AI_STEERING_DRIFT`). Speedrun driving
  only allows that where the road turns.
- With infinite nitro, speedrun driving also ends a burn before corners. `route::ahead`
  follows the roads the AI has planned, and `features/corners.cpp` gets a safe speed from
  their shape. Its cornering (28 m/s²) and coasting (5 m/s²) come from logged runs.

### Rivals

`game/ai_steering.cpp` hooks the AI's steering (`AI_STEER_RVA`) for everything that
changes it. `features/rivals.cpp` spoils the result for every car but the player's, which the
same function steers on auto-pilot.

### Route

`features/route.cpp` hooks the AI's choice at a fork (`AI_CHOOSE_ROAD_RVA`). Unless told to
pick at random, the AI takes the track's default road. The car's route calls the function for
every road it plans ahead, whenever the car enters a new one.

`game/road.cpp` reads the roads. The hook compares them by length plus 0.5 m per degree of
turning, a cost fitted to the `[drive]` lines of 43 logged runs. A wreck adds to the road that
was chosen (`features/road_history.cpp`, saved in `a9tool_roads.bin`), not to the one the game
has the car on, which can already be the neighbour.

### Event items

`features/pickups.cpp` steers at the items of events (gingerbread men, pizzas).

- Tracks hold them as collectibles of the types `0xc` to `0xe`. An event can swap one type
  for another, such as `0xd` for `0xc`.
- An item is only available while the car is within 300 m.
- The race has no list of them, so the constructor and the destructor are hooked.
- The steering is the AI's own `AI_STEER_TO_POINT_RVA`, with the target replaced for that one
  call.

### Countdown

`features/countdown.cpp` turns on the game's own skip flag (`COUNTDOWN_SKIP_FLAG_RVA`) while
the countdown starts. Do not end the countdown later: on tracks with a start scene its update
slot is empty and the scene runs it, and the race's skip method (vtable slot 0x18) starts the
cars while the scene plays on.

## Race goals and restarts

### Goals

Race goals override the end-of-race check `GOAL_MET_RVA` and the display states from
`GOAL_LIVE_STATES_RVA`. To find them again, look for the 0x22-case switch that returns one
race stat per case.

Career races use neither. They send a RaceStats through `CAREER_FINISH_RACE_RVA` (it holds
the string `CareerFinishRace`), and the flag shows the profile's answer. `game/requests.cpp`
hooks it with the other start and finish requests, and `features/goals.cpp` raises only the
stats the race's goals need. That has to come last in `lifecycle.cpp`: the best times and the
drive log need the real stats.

- The id in that request is new for every attempt. The event id comes from the start request
  before it (`CAREER_START_RACE_RVA`).
- The event's definition has a vector of goals, and each goal is itself a vector of conditions
  plus an id. Both are 0x20 bytes, so they are easy to mix up.

### Restarting without paying fuel again

The pause menu's restart cancels the attempt from inside `PAUSE_ASK_RESTART_RVA`, loads the
menu and sends a new start request, which costs fuel again. `features/restart.cpp` holds both
requests back and replays the first start's answer; the attempt id in it is the one the finish
request sends. Daily events do the same with their own requests.

A cancel may only be dropped when its callback ignores the result. Check that again when the
log says "the cancel has to be sent".

### Best time

`features/best_time.cpp` restarts by itself: it opens the pause menu through the race HUD's
slot `HUD_VT_PAUSE`, then makes the calls the game makes after its popup.

- It counts the race time from the start request on, because `race_running()` takes a pause,
  or a frame longer than 500 ms, for a new race.
- A daily event's best time comes from the event itself (`DAILY_EVENT_VT_BEST_TIME`, in
  microseconds).

## Rewards and claims

### Auto-claim

Runs from `UPDATE_REWARD_BADGE_RVA`, the menu refresh that already walks every claimable
reward on the main thread. It calls the claim services directly; they hold the strings
`ClaimDailyTasks` and `ClaimAllMissionReward`.

### Credits multiplier

Hooks the end-race screen where its offer panel finishes appearing
(`ENDRACE_PANEL_SHOWN_RVA`). Once the screen is in its claimable state, it calls the CLAIM
button's own click handler. The needle's position decides the multiplier, so the hook stops
the gauge and moves the needle to the best segment first.

Once the server accepts, the panel works out the extra credits itself and the screen keeps them
in `ENDRACE_BONUS_CREDITS`, before `ENDRACE_CLAIM_RESULT_RVA` runs. They exclude the race's own
credits, and an offer without a needle can cap them.

The daily limit is the server's: with the client's count (`adsReplacementRemaining`) faked,
the offer appeared, but the claim was refused.

### Card packs

They run from the same menu refresh as auto-claim and send the requests themselves
(`BUY_PACK_RVA` and the two after it), because the popups' handlers block until the server
answers. Beware the look-alikes in those popups: the model's slots `0x30` and `0x38` only
finish the pack tutorials.

### Legend Season and event passes

`features/season.cpp` uses that menu refresh too. The provider's season system hands out the
current season, and one request claims every pending tier. **Its service also holds the request
that buys tiers, one slot earlier.**

Event passes are the same class, told apart by `SEASON_VT_EVENT`. The season system keeps them
all in `SEASONS_LIST`.

The server's answer to a claim does not say what was won, so `features/season_rewards.cpp` reads
the tiers that are ready just before the request goes out. Each tier in `SEASON_TIERS` has a free
and a paid track with a state and a list of rewards. The reward types have their own numbers
(`TIER_REWARD_*`). Types 6, 13, 16 and 18 are not identified and count as "more", like the pass
bonuses 10 to 12; the `[season] reward` log lines have their raw values. That the first field of a
card pack is its id is an assumption. **The list is not tested in game yet.**

The season missions come in episodes (`SEASON_EPISODES`), and each has one reward. The CLAIM
button shows at state 1 and "claimed" at 2. It sends `CLAIM_EPISODE_RVA` with the episode's id,
which starts at 0 while the page counts from 1. The reward for finishing every episode has its own
state on the season and its own request, `CLAIM_ALL_EPISODES_RVA`. Both follow the tier claim in
the service. A refused episode waits a minute so the others still get their turn. Event passes
can have episodes too, but those are not claimed. **The claim for every episode is not tested in
game yet.**

Season, event pass and Collector Rewards claims also start from the event's own pages, see
`claims::screen_shown`.

### Collector Rewards

The "Collector Rewards" of special events (`features/collector.cpp`) are goals of the special
event, listed by the daily events object (`DAILY_EVENTS_SPECIAL_BACK`).
`A24_COLLECTOR_REWARDS_SCREEN` is unrelated: it shows the results of a Collector mode race.

### Career map rewards

These rewards (`features/map_rewards.cpp`, "satellites" in the game's names) belong to career
events. The walk goes career, seasons, events, and `ClaimSatelliteReward` takes the event's id.
The event's slot `0x50` returns the reward: a type, an amount and the id of the car or currency.
The map's label gets its text from `sub_142417be0`, which has one function per type; those name
the types in `offsets.h`. A card pack's name comes from the packs object (`PACKS_VT_FIND`), such
as "Chapter 1 Card Pack" for id 72. The notification falls back to the event's number for types
without a name, and the log line has the raw values.

The game creates the map screen once and then only hides and shows it. It draws the rewards at
creation (`sub_140bf3940`), so one claimed off the map keeps looking unclaimed until the game
restarts. `redraw_claimed` sets those with the function the game uses. It leaves the events
alone, because the unlock animation works on them.

**The career service's later slots are cheat requests, never call them.**

### Car ownership

Every car of the garage is of one class (`LISTED_CAR_VTABLE_RVA`), and the game asks its slot
`LISTED_CAR_VT_OWNED` whether you own it. The check looks the car up in the profile, and nothing
calls it directly. `features/car_spoof.cpp` replaces that one entry, which must be put back on
unload.

**Our own code must ask `game::garage::is_owned`, never the slot.** It calls the game's check
directly, so star-ups, car unlocks and the farm keep the real answer while the spoof is on.

When the garage loads (the check at `0x1af2617`), the game also copies the
owned cars into a second list at `garage+0x268`. A spoof switched on later does not change that
list. After a reconnect with the spoof on, it should hold every car until the next one with it off.

### Car unlocks

An unlock costs no credits or tokens.

`features/car_unlock.cpp` sends `BuyCar`, the request of the garage's UNLOCK CAR button. It only
takes the car's id, so the server decides what the car costs. **Never send it for a car without a
blueprint price** (`LISTED_CAR_VT_UNLOCK_BLUEPRINTS`), which may be sold for credits or tokens.
The ready check is the game's own (`sub_1412ddb30`): not owned, and as many blueprints as the
price.

### Cars built from parts

Assembling a part costs no credits or tokens.

`features/car_assembly.cpp` sends `UnlockAssemblyStage`, the request of the ASSEMBLE button. It
only takes the car's id. Each part has a blueprint threshold. The profile keeps the blueprints you
own and `unlockedAssemblyBlueprints`, the threshold of the last part assembled. The game's own
ready check (`LISTED_CAR_VT_PART_READY`) is whether your blueprints reach the next threshold, so it
turns false again after each part unless the next one is ready too. It does not tell whether a car
is built from parts at all.

Whether the last part also unlocks the car is not known yet.

### Star-ups

`features/star_up.cpp` sends the request `UnlockUpgradeTier`, with the tier from the car's
stats. `UnlockAssemblyStage` next to it looks like the star-up but is refused for a car you own.
The ready check is the garage's own: blueprints owned against needed, both from the car's stats
object.

### Upgrades

Each stage costs the price read beforehand. The game raises the stage before the server answers.

`features/auto_upgrade.cpp` sends `UpgradeCarStatLevel`, the request of the UPGRADE button
(`sub_142516000`), with the stat's current stage. The car's stats object hands out one object per
stat (`CAR_STATS_VT_STAT`), which knows its stage and the price of the next one.
`CAR_STATS_VT_CAN_UPGRADE` is the game's own check that the stars allow another stage.

**The button reads the price's currency, so never assume credits.** A stage without a price is
skipped: the button sends the request for it without asking.

**A car an event lends ("FREE TRY") can be upgraded too**, with the UPGRADE
button. Whether the upgrades stay after the event is not known. The garage's own car
refuses it: its stage limit (`CAR_STATS_VT_STAGE_LIMIT`) is 0 for every car you do not own. Event
car lists wrap each car in another class (`EVENT_CAR_VTABLE_RVA`), whose stats have the real limit
and whose check ignores ownership. Only that class answers `LISTED_CAR_VT_FREE_TRY`; a garage car
always says no. The wrappers do not outlive the screen, so `note_lent_cars` keeps ids and limits.

An event with only one car jumps straight to that car's page. Its list then never reaches the shown
state, so `note_lent_cars` reads the page's car too. This also works for
a lent car built from parts (wrenches instead of stars).

Classes are numbered in the order A, B, C, D, S. A car's stars are its upgrade tier, from 1.

### Import parts

Epic parts are not tested in game yet.

The APPLY button sends `InstallUpgradeItem` (`APPLY_PART_RVA`) through the garage's slot `0x228`
(`sub_141af4160`), which takes the slot's tier and part id from the stat object
(`CAR_STAT_VT_NEXT_PART_SLOT`). The stat object also knows the parts owned, the free slots at the
current stage and the price.

Uncommon parts fit every car and rare ones every car of a class, both per stat. Epic parts belong to
one car. The request's flag uses a wildcard in place of an epic part, so auto-upgrade always sends
false. `CAR_STAT_VT_CAN_APPLY_PART` counts wildcards as owned parts: check
`CAR_STAT_VT_PARTS_OWNED` too. It refuses cars you do not own, so lent cars get no parts.

**Never use the car service's slot `0x40` for this.** It sends a request of the same name, and what
it does differently is not known.

### "You have enough blueprints" popup

It lists cars by kind (`SHOW_CAR_NEWS_RVA`) and does not open for an empty list.
`features/car_news.cpp` leaves out the kinds that car unlocks, car assembly and star-ups handle.
The popup's button (`sub_142610dc0`) sends a different request for each kind: `BuyCar` for a new
car, `UnlockUpgradeTier` for a star-up, `UnlockAssemblyStage` for a car built from parts.

### Rewards screens

`features/reward_screens.cpp` skips the screens that list rewards the server has already granted.
Nearly every one opens through `sub_140b3bdc0`, which calls `SHOW_CAR_NEWS_RVA`. That function calls
`SHOW_REWARDS_RVA` once for each of the three groups of rewards that is not empty, then opens the
"enough blueprints" popup. The hook returns the result the game itself starts from, closed without
an error, so everything after the screen still runs.

The message names the rewards from the entries at `NEW_REWARDS_GROUPS`. Their types are not those of
the map rewards (`REWARD_*`). `sub_1416c5b50` builds the entries from the server's answer, with one
branch per kind of change, and `sub_1422981f0` compares both kinds of types. Only the types in
`offsets.h` are known. The others are counted as "more", and the log line has their raw values.

A card pack entry also holds what was inside the pack, as a vector at `NEW_REWARD_PACK_ITEMS`. The
message lists those items instead of the pack, and adds up equal ones across packs. The items have
their own type numbers (`PACK_ITEM_*`), but `sub_142615360` passes each to the same converter as the
matching entry type, so the data is laid out the same way. The pack's own id is no help: looking up
its name returned nothing for the packs of a daily event.

The rewards object has a display mode at `+0x10`. Mode 3 is the game's own way to show no screen.
Mode 2 opens a plain list (`A24_REWARDS_SCREEN_generic`) instead, which is not skipped. Card pack
openings use `A24_OPEN_BOX_SCREEN_v3` and are left alone.

The Triumph screen needs no request either: its CLAIM button only closes it. It is skipped at
`SHOW_TRIUMPH_REWARD_RVA`, one of four handlers `sub_14281dce0` picks from.

## Farms

`features/farm.cpp` presses the game's own buttons.

### Screens and clicks

`game/screens.cpp` keeps track of the open screens for every feature, the farm included.

Every screen passes `SCREEN_OPENED_RVA`, and each click calls the handler behind the button.
Opening a screen runs a nested main loop that returns when the screen closes, so clicks are
made while the game dispatches a message (`LOOP_DEPTH_RVA`), never from a frame hook. The
window's own messages arrive on another thread.

A screen under a popup takes input again as soon as the popup starts to leave (state 3), up to a
second before it is gone (state 4). A click in that time is not safe: RACE opened a car list that
closed at once, and after START the loading screen never appeared. So the farm waits until no
screen is changing.

To find a screen's NEXT button, read its key handler in vtable slot `0xa8`.

### Taking over a running race

The start requests are recorded while the farm is off too, so turning it on during a race of the
selected kind takes that race over. A finish request or any request whose name ends in
`CancelRace` clears the record. A cancel held back by Free restart never reaches the queue, so the
record stays. The Showroom's cancel request has not been seen in a log yet, so that it has this
ending is an assumption. A race started before the DLL was injected is not recognised.

### Career

The map opens a car list first, and START is on the screen after it.

- The value behind `LISTED_CAR_VT_STATS` slot `0xa8` is the car's rank, not its id.
- The car also hands out its fuel (`LISTED_CAR_VT_FUEL`), so the farm skips empty cars in the
  list.
- Some events lend cars you do not own ("FREE TRY", `LISTED_CAR_VT_FREE_TRY`).

### Fuel, tickets and tokens

Career fuel ("maintenance" in the game's names) is booked by the server when a race starts.
Telling the client that the season pass gives unlimited fuel was tested, and the fuel still
drained.

The car selection swaps START for a "skip maintenance" button when the tank is empty. It opens
the refill popup, which pays tokens only when it answers 0 (its token button). The free claim
is a separate widget in it (`REFILL_CLAIM_WIDGET`), the same class as the credits multiplier's.
The token button closes the popup first and sends `MaintenanceSkipRefillWithTokens` after that, so
the car selection still shows an empty tank until the server answers.

The token buttons (`farm.cpp`, `pay`) are the only thing in this tool that spends tokens. Their
price is read first (`game/refill_popup.cpp`) and held against the user's limit and the real
balance, not the spoofed one. Above a price set by the server the game asks "Please confirm"
from inside the button's handler (`SPEND_POPUP_VTABLE_RVA`).

### Daily events

Daily events ("TLE") use the same car list and START classes under other vtables, with a hub
screen in place of the map. Each solo reward card on it holds its goal, which knows its
conditions, its limit and how often it was won (`game/daily_event.cpp`).

### Special events

Special events (the Showroom, "Vault" in the game's names) use the same classes again, with one
hub per stage (`game/special_event.cpp`) and their own start and finish requests. The buttons
next to NEXT there cost tokens or start an autoplay.

Daily and special event hubs both open their ticket popup in vtable slot
`HUB_VT_REFILL_TICKETS`. It has the fuel popup's free claim widget, but stays open after a
claim.

### Events made of several races

These events ("Activation") send the daily events' requests from their own hubs
(`ACTIVATION_HUB_VTABLE_RVAS`), with the daily events' START screen and ticket popup. The two
hubs differ only in the car list they open.

### Multiplayer Series

The farm watches the `MultiplayerSeriesStartMatchmaking`, `StartRace`, `FinishRace` and
cancellation requests in the queue hook. It clicks GET READY, picks a fuelled car using the
shared car-list functions and starts matchmaking. The observed result flow reaches the main
menu after each match, then the Multiplayer hub becomes visible again.

The vtables of the hub, car selection, results, promotion and end-of-series reward screens are
recorded in `offsets.h` from the 2026-12-29 run. The car list and the START screen have the
career's base classes, so the `CAR_LIST_*` and `CAR_SELECTION_*` offsets hold.

The hub is only a frame: the button belongs to a panel in its `hub_container`, of another
class for each kind of series (Classic, Cops and Robbers). `game/multiplayer.cpp` finds the
panel as the game does, through the container's children and a cast by type id. The button's
callback is a thunk to the panel's vtable slot `SERIES_PANEL_VT_PLAY`, which every kind
overrides.

A car can need a higher division than yours, even within the same league. The START screen then
shows that division in place of the button. The series names the lowest division that allows a
car (`SERIES_VT_CAR_DIVISION`), and the farm compares it with your real one, not the spoofed one.

Promotions, the demotion popup and the rewards at the end of a series have a key handler that
presses their only button while it is shown. The results screen's handler does something else
while NEXT is inactive, so check the button first.

## Replay

The replay after a race runs in the engine: a component of the race records every car, and a
second one plays the recording back on its own clock (`REPLAY_CLOCK_UPDATE_RVA`). The "replay"
files named in the exe's error strings are particle effects.

### Seeking, pause and speed

The cars read that clock only when the replay starts and then move with the race step, so
changing the clock alone does nothing. `features/replay.cpp` seeks by stopping the replay,
setting the time and starting it, as the game does when it loops. Pause and speed act on the
race step, in `features/speedhack.cpp`.

### HUD, ESP and names

- The race HUD stays in memory during a replay, but the game hides it
  (`game::hud::set_visible`), and the replay screen covers the race's screen. The UI of a
  covered screen is neither updated nor drawn: both ask `SCREEN_SHOWN_RVA`, which
  `game/hud.cpp` answers for the HUD's screen.
- The ESP boxes are placed with the pose of the race camera in replays, so they do not need the
  HUD.
- The game shows no names above cars unless the race state is 3, which it no longer is in a
  replay, so `features/car_names.cpp` skips that condition there.

## Game UI

### Widgets

`game/ui.cpp` works on the widgets of any screen, so a feature only has to find its widget. The
library is called Gin in the game's strings.

- **Interfaces.** A widget has several, at different addresses. The table at `WIDGET_BASES` leads
  to the cast, which takes a type id (`game::ui::as`).
- **Text.** A label's slot `LABEL_VT_SET_TEXT` takes any string made with `CREATE_STRING_RVA`
  (`game::ui::set_text`).
- **New widgets.** Every widget can copy itself (`WIDGET_VT_COPY`), and `CONTAINER_VT_ADD` gives
  the copy to a container, which then owns it and frees it with the screen. A copy keeps the font
  and color, not the place, so `game::ui::show_text_instead` takes alignment and insets from
  the widget it replaces.
- **Room for text.** Text is cut at the widget's insets. A negative inset lets it reach past
  the edge without moving other widgets.

The slots come from the vtables of the text widget (constructor `sub_1449afa40`) and of a
container (`sub_1449873d0`).

### Ping in the results

The ping column of the multiplayer results has no text, only three icons
(`RESULT_ROW_LATENCY_ICONS`), and `FILL_RESULT_ROW_RVA` shows one of them by the latency level.
`features/result_ping.cpp` shows a copy of the row's name label instead, which also has the right
color on your own white row. The game spells the icons `lattency_icon_*`; `connection_icon`
elsewhere only means "online".

### Names above cars

These are the "flying HUD" in the game's names. `UPDATE_TAGS_RVA` decides every frame which
ones show, by the position in the race and the distance; the opacity is set separately, when a
tag is drawn. `features/car_names.cpp` overrides both. The name is written by the same "user
info" class as in the multiplayer results, so its label takes any text too.

The same update hands out the race camera, which projects world positions to the screen
(`game/hud.cpp`). The world ESP uses it.

### Platform icons

The game knows every player's exact platform and shows a generic icon unless it matches your
own (`SHOW_PLATFORM_ICON_RVA`). `features/platform_icon.cpp` loads the exact icon in place of
the generic one, and the generic one when that fails. The file names in the `.pack` files are
hashes, so which icons exist only shows in game.

### Multiplayer rank

The Multiplayer Series event keeps your rank as two indices, a league and a division in it. Its
interface (`SERIES_VTABLE_RVA`) hands them out through three getters: the league object, the
division object and the bare indices. `features/rank_spoof.cpp` replaces those three vtable
entries, which must be put back on unload, and returns the game's own objects for another rank.
The indices themselves stay real, because the event updates them after a race.

Divisions are sorted by score, so index 0 is the lowest one,
while division I is the highest.

**Leave the score getter (slot `0x8`) alone:** the event looks the score up in a list of steps
(slot `0xd8`), which look like the reward milestones.

## Network and identity

### Request numbering

Requests to the server are numbered, and the one after a gap leaves the game stuck on "being
synchronized with the server". Never drop one. `features/analytics.cpp` therefore sends the
activity reports without their events.

### Players in a race

Every racer of a multiplayer race comes in its own message (`READ_RACER_RVA`), just after
`MultiplayerSeriesStartRace` is sent. It has the car, what looks like its rank, the name and 16
bytes that identify the account: the player's own stayed the same after a restart and with
another car. They are a hash of an account name (`HASH_RACER_ACCOUNT_RVA`), so they cannot be
turned back into it. `features/encounters.cpp` counts
races by them.

The player objects of the UI only give the name, so the notes next to names are found by name
among the racers of that race, and left out when two share it.

`FILL_OPPONENT_RVA` writes the names on the loading screen. The notes there work in game, and the
`[encounters] loading screen` log lines show how many racers were known at that point.

Private lobbies and tournaments also send a list of users with a `federationId` and an
`anubisCredential` (read at `0x3f18270`). The Multiplayer Series does not use it.

### Player profiles

The game finds a user by a credential, a type and a string. Type 1 is the federation ID. The server
announces it for each player when a race starts, and the game matches those players to the racers by
the hash above (`MATCH_RACER_RETURN_RVA`). `features/encounters.cpp` saves the federation ID there,
so players met before it did so have none until they are met again.

`features/player_profile.cpp` opens a profile the way a leaderboard does: it gets the user from
`CONTEXT_USERS`, then calls `OPEN_PROFILE_RVA` with the router of the screen in front. The router is
at `SCREEN_ROUTER` in some screens and in a virtual base in the others, the main menu's included;
its context getter tells whether it was found. This works in game. The users belong to the session
and must not be kept. The call only returns once the profile is closed and runs the message loop
meanwhile, so the DLL cannot unload until then and stays inert instead.

### Reconnect

`features/reconnect.cpp` ends the session with `END_SESSION_RVA` and reason 2, the call every
online error's popup ends in. The startup function then loops: it frees the online objects, makes
new ones and asks for the server again. Only call it in phase `MENUS_PHASE_MENU`, which
`game/menus.cpp` checks: the phase is 2
until the first session starts, and 3 in a race.

### Device ID

The device ID ("HDIDFV") is a random UUID in the game's encrypted store. The store is one entry
in Windows' Credential Manager (`Gameloft_LSS_<exe name>`) and also holds other keys, so
`features/device_id.cpp` removes only that key. `HDIDFV.bin` is a fallback the game reads when
the key is missing. The `deviceId` in `Documents/Gameloft/.../device_launch_info` is a different
number.

## Wallet

The credits and token spoof replaces one entry in the wallet's vtable (`WALLET_VTABLE_RVA`)
instead of hooking the getter, because the linker merged that getter with identical ones of
unrelated classes. The entry must be put back on unload; `MH_DisableHook` does not know about
it.

## Anticheat records

### Violation detector

`racer+0x28` was taken for a nitro container for two builds. It is the per-car violation
detector: its updates compare values with limits and call `0x46c5140` to record a code and a
timestamp. The matching "nitro segments" are track sections, and the "fraction" is the car's
position in one. Never write to any of them.

`0x46c5140` is also the records' only writer, and `features/evidence.cpp` keeps it from
recording.

### Race-end requests

The same file hooks `0x43f5ac00` as a second layer. It is the one serialiser every race-end
request writes its anticheat section through: career, daily, special, party, endurance,
gauntlet, roguelike and the championship rounds all call it. For the call, the hook points the
section's "evidences" vector at an empty one, and logs the count it would have carried.

The stats a finish request takes end in that section ("quarantineData"):

| Field | Offset |
|---|---|
| The records | `stats+0x120` (`RACE_STATS_EVIDENCES`) |
| "tamperedHoneyPots" | `stats+0x138` |
| "encryptedEvidencesHash", 8 bytes | `stats+0x150` |

MultiplayerSeries, Tournament, Tutorial, SplitScreen and the autoplay finishes send no
anticheat section at all.

### Left alone on purpose

The profile's own "evidences" (with `evidenceThreshold` and `evidenceWeightMultiplier`) are the
server's accumulated record mirrored back for matchmaking. No request in the game's inventory
sends them, so they are left alone, and so are the honeypots.
