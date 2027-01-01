#pragma once
#include "../game/camera_pose.h"
#include "../utils/math.h"
#include <cstdint>
#include <string>
#include <vector>

namespace features {

namespace speedhack {
    // Whole-simulation speedup: repeats the race step so the physics, AI and the
    // timer all run faster. This is what drifts the multiplayer clock.
    extern bool  enabled;
    extern float multiplier;

    // Raises the top speed and the acceleration of the player's car alone, so the race
    // timer stays at 1x.
    extern bool  velocity_enabled;
    extern float velocity_multiplier;

    constexpr float MIN_MULTIPLIER = 1.0f;
    constexpr float MAX_MULTIPLIER = 10.0f;

    void install_hook(uintptr_t base);

    // Call once per race frame with the player's car and its physics, or 0 for neither.
    void set_local_car(uintptr_t car, uintptr_t physics);
}

namespace fov {
    // Widens or narrows the race camera; the garage and menus keep theirs.
    extern bool    enabled;
    extern int32_t percent;

    constexpr int32_t MIN_PERCENT = 60;
    constexpr int32_t MAX_PERCENT = 180;

    void install_hook(uintptr_t base);

    // False when the camera could not be hooked on this build.
    bool available();
}

namespace nitro {
    extern bool enabled;

    // Tops up the local car. Game thread only.
    void tick(uintptr_t car);
}

namespace invuln {
    extern bool enabled;

    // Which car's wrecks to refuse; 0 refuses none.
    void set_local_physics(uintptr_t physics);
    void install_hook(uintptr_t base);
}

namespace respawn {
    // Puts the player's car back on the road as soon as it is wrecked.
    extern bool instant_enabled;

    void init(uintptr_t base);

    // Once per race step with the player's racer and its car. Game thread only.
    void tick(uintptr_t racer, uintptr_t car);
}

namespace replay {
    // Pauses, slows down, speeds up and seeks the replay the game shows after a race.

    void install_hook(uintptr_t base);

    // Whether a replay is running, paused ones included.
    bool playing();

    float time_seconds();
    float duration_seconds();
    void  seek(float seconds);

    // Every new replay starts at 1 and not paused.
    float speed();
    void  set_speed(float speed);
    bool  paused();
    void  set_paused(bool paused);

    // How fast the next race step has to run while playing(); 0 skips it. Game thread only.
    float next_step_speed();
}

namespace replay_hud {
    // Shows the game's own race HUD during replays, which the game hides.
    extern bool enabled;
    // A nitro bar below every car but the player's.
    extern bool nitro_bars_enabled;

    // Call with every pose of the race camera. Game thread only.
    void update(const game::CameraPose& pose);
    void render();
}

namespace speedrun {
    // Uses shockwaves and 360s while the auto-pilot drives. The AI hoards its nitro.
    extern bool enabled;

    void install_hook(uintptr_t base);

    // Call once per race step with the player's car, or 0 when there is none. Game thread only.
    void tick(uintptr_t controller, uintptr_t car, int64_t delta_us, bool new_race);

    // Call with every steering decision of an AI driver, before filter_drift().
    void look_ahead(uintptr_t driver, uintptr_t car);

    // In m/s, for the corners ahead of the player's car. 0 when there is no limit or it is not known.
    float safe_speed();

    // Whether the AI may drift now. Changes nothing for other cars or while turned off.
    bool filter_drift(uintptr_t driver, uintptr_t car, bool wanted);

    // False when the AI's nitro choice could not be hooked on this build.
    bool available();
}

namespace route {
    // The auto-pilot takes the road that should be fastest at every fork, turns and wrecks included.
    extern bool fastest_enabled;

    void install_hook(uintptr_t base);

    // Call once per race step with the player's car, or 0 when there is none. Game thread only.
    void tick(uintptr_t car, bool new_race);

    // The road from the car on, along the way the AI has planned. Empty when it is not known.
    // Only from the AI's steering of the player's car.
    std::vector<Vec3> ahead(uintptr_t driver, const Vec3& position, float meters);

    // The player's car was wrecked; the road it was on gets a worse estimate from now on.
    void wrecked();

    // False when the AI's choice of roads could not be hooked on this build.
    bool available();
}

namespace evidence {
    // Keeps every race-end request's "evidences" list empty, from the detector's only writer
    // to the serialiser all of them share. No toggle: a mid-race flip would send half a race.
    void install_hook(uintptr_t base);
}

namespace pickups {
    // The auto-pilot drives through the items an event hides on its tracks, such as pizzas.
    extern bool enabled;

    void install_hook(uintptr_t base);

    // Call once per race step with the player's car, or 0 when there is none. Game thread only.
    void tick(uintptr_t car, bool new_race);

    // Replaces the AI's steering while an item is within reach of the player's car.
    bool steer(uintptr_t driver, uintptr_t car, float& value);

    // The car still has to move over to the item ahead, a bad moment for more speed.
    bool lining_up();

    void set_wrecked(bool wrecked);

    // Reported by the finish requests.
    void race_over();

    // Turned on, with the auto-pilot or the farm driving.
    bool active();

    // The items next to a road, and how many of such a list can still be picked up.
    std::vector<uintptr_t> along(const std::vector<Vec3>& points);
    int32_t left(const std::vector<uintptr_t>& collectibles);

    // False when the items or the AI's steering could not be hooked on this build.
    bool available();
}

namespace rivals {
    // The AI cars of career races and daily events steer badly and never use nitro.
    extern bool    dumb_enabled;
    extern int32_t dumbness;   // percent

    constexpr int32_t MIN_DUMBNESS = 10;
    constexpr int32_t MAX_DUMBNESS = 100;

    void install_hook(uintptr_t base);

    // False when the AI could not be hooked on this build.
    bool available();

    // Never true for the player's car, nor before it is known. Safe from any thread.
    bool is_dumb(uintptr_t car);

    // Reported by the race requests, so that other kinds of races are left alone.
    void race_starting();
    void race_over();

    // A career race, daily event or special event was started and has not finished yet.
    bool solo_race();

    // Call once per race step with the player's car, or 0 when there is none. Game thread only.
    void tick(uintptr_t player_car, int64_t delta_us);
}

namespace countdown {
    // Starts career races and daily events without the 3-2-1.
    extern bool skip_enabled;

    void install_hook(uintptr_t base);

    // False when the race could not be hooked on this build.
    bool available();
}

namespace drive_log {
    // Writes the player's speed, nitro use and race time to the log.
    extern bool enabled;

    void init(uintptr_t base);

    // Call once per race step of delta_us microseconds. Game thread only.
    void tick(uintptr_t controller, uintptr_t car, int64_t delta_us, bool new_race);

    // Takes the RaceStats the game is about to report.
    void race_finished(const uint8_t* stats);
}

namespace autopilot {
    // Lets the game's own AI driver steer the local car.
    extern bool enabled;

    void init(uintptr_t base);

    // Takes the local racer's player object. Game thread only.
    void tick(uintptr_t player);

    // Waits for the game thread to hand the car back. Call while the hooks are live.
    void release();
}

namespace wallet {
    // Largest int32 a float holds exactly. Anything closer to INT32_MAX can round up to 2^31,
    // which the game shows as a negative number.
    constexpr int32_t MAX_AMOUNT = 2147483520;

    // Shows amount as the balance of one currency. The server keeps the real one.
    struct Spoof {
        bool    enabled = false;
        int32_t amount  = 999999;
    };
    extern Spoof credits;
    extern Spoof tokens;

    void clamp_amounts();
    void install(uintptr_t base);

    // Puts the game's own getter back. Call before waiting for the hook bodies to finish.
    void remove();

    // False when the wallet was not recognised on this build.
    bool available();

    struct Balance {
        int32_t real;
        int32_t shown;   // what the game's own checks get to see
    };
    // Ask the wallet now. Take the data provider. Game thread only.
    bool read_tokens(void* provider, Balance& out);
    bool read_credits(void* provider, Balance& out);

    // Logs both real balances for a feature whose requests should cost nothing. Game thread only.
    void log_balances(const char* feature, void* provider, const char* when);

    // Balances the game last read before spoofing, or -1 if it has not asked yet.
    int32_t real_credits();
    int32_t real_tokens();
}

namespace car_spoof {
    // Shows every car as owned. The server keeps the real list, and so does
    // game::garage::is_owned, which the features that send requests use.
    extern bool enabled;

    void install(uintptr_t base);

    // Puts the game's own check back. Call before waiting for the hook bodies to finish.
    void remove();

    // False when the car was not recognised on this build.
    bool available();
}

namespace rank_spoof {
    // Shows another league and division as the current multiplayer rank. The event keeps the
    // real one, and so does the server.
    extern bool    enabled;
    extern int32_t league;    // 0 is Bronze
    extern int32_t division;  // 1 is division I, the highest

    constexpr int32_t LEAGUE_COUNT = 6;
    constexpr int32_t MIN_DIVISION = 1;
    constexpr int32_t MAX_DIVISION = 5;

    struct Rank {
        int32_t league   = -1;  // -1 until the game has asked for the rank
        int32_t division = 0;
    };

    void clamp_rank();
    void install(uintptr_t base);

    // Puts the game's own getters back. Call before waiting for the hook bodies to finish.
    void remove();

    // False when the series event was not recognised on this build.
    bool available();

    Rank real();
}

namespace garage {
    extern bool    enabled;
    extern int32_t level;

    // 60 is the highest level the game offers.
    constexpr int32_t MIN_LEVEL = 1;
    constexpr int32_t MAX_LEVEL = 60;

    void clamp_level();
    void install_hook(uintptr_t base);

    // False when the getter could not be hooked on this build.
    bool available();

    // Level the game last returned before spoofing, or -1 if it has not asked yet.
    int32_t real_level();
}

namespace goals {
    // Counts every condition of a race's goals as completed.
    extern bool enabled;

    void install_hook(uintptr_t base);

    // Kept to look up a finished career race's goals. Takes the main menu's game modes object, or
    // null once it is gone. Game thread only.
    void set_game_modes(void* game_modes);

    // False when the career result could not be hooked on this build.
    bool available();
    // The same for the races of special events.
    bool special_events_available();
}

namespace underpowered {
    // Starts a career race without the "underpowered car" warning.
    extern bool ignore_enabled;

    void install_hook(uintptr_t base);

    // False when the warning could not be hooked on this build.
    bool available();
}

namespace hints {
    // Starts a race without the screen that explains its mode.
    extern bool skip_enabled;

    void install_hook(uintptr_t base);

    // False when the explanations could not be hooked on this build.
    bool available();
}

namespace analytics {
    // Keeps the game from telling its server which screens you open and what you do there.
    extern bool block_enabled;

    void install_hook(uintptr_t base);

    // False when the request could not be hooked on this build.
    bool available();
}

namespace reconnect {
    // Restarts the game's session from the splash screen, where it connects to its server again.
    void init(uintptr_t base);

    // False when the game's function was not found on this build.
    bool available();

    // The game is in its menus: no race, and no loading screen before one.
    bool in_menus();

    // True while it can be done, which is only in the menus.
    bool ready();
    void request();

    // Runs a reconnect that was asked for. Call on the game thread, before a frame.
    void tick();
}

namespace result_ping {
    // Shows each player's ping next to the name in the results of a multiplayer race.
    extern bool enabled;

    void install_hook(uintptr_t base);

    // False when the results could not be hooked on this build.
    bool available();
}

namespace car_names {
    // Shows the names above all cars, not just above those close ahead.
    extern bool always_enabled;
    // Adds the distance to the player's car below each name.
    extern bool distance_enabled;

    void install_hook(uintptr_t base);
    void before_hud_update(uintptr_t hud);
    void after_hud_update(uintptr_t hud);

    // False when the names could not be hooked on this build.
    bool available();
    // False when their text cannot be changed on this build.
    bool distance_available();
}

namespace platform_icon {
    // Shows which platform the other players are on instead of just mobile, PC or console.
    extern bool real_enabled;

    void install_hook(uintptr_t base);

    // False when the icons could not be hooked on this build.
    bool available();
}

namespace device_id {
    void init(uintptr_t base);

    // Deletes the saved device ID. The game makes a new one at its next start and uses the old
    // one until then. Any thread: the game's store has its own lock.
    bool reset();

    // False when the store cannot be used on this build.
    bool available();
}

namespace claims {
    // Claims finished daily goals and challenges whenever the main menu refreshes.
    extern bool enabled;

    void install_hook(uintptr_t base);

    // Claims everything that is ready, packs, season and map rewards included. Game thread only.
    void claim_ready();

    // Claims event rewards from an event's own pages too. Takes any screen that was just shown.
    // Game thread only.
    void screen_shown(void* screen);

    // Call once the hooks are off: a claim still in flight then starts no other.
    void stop();

    // False when the menu could not be hooked on this build.
    bool available();
}

namespace ads_block {
    // Keeps the free claims open on an account once linked to a platform that has ads.
    extern bool ignore_enabled;

    void install_hook(uintptr_t base);

    // False when the check could not be hooked on this build.
    bool available();
}

namespace packs {
    // The free Premium Pack of each garage level, and the Bonus Packs.
    extern bool card_enabled;
    // The Classic Pack, once its timer has run out.
    extern bool free_enabled;
    // The daily pack of your VIP level.
    extern bool vip_enabled;

    void init(uintptr_t base);

    // Claims what is ready. Takes the main menu's data provider; ads_offered says whether
    // the game would show an ad for a Bonus Pack. Game thread only.
    void claim_ready(void* provider, bool ads_offered);

    // False when the claims cannot be sent on this build.
    bool available();
}

namespace season {
    // Claims the Legend Season tier rewards that are ready, and skips their popup.
    extern bool enabled;

    // The same for the passes of special events.
    extern bool event_passes_enabled;

    // Claims the Legend Season's rewards for completed mission episodes.
    extern bool missions_enabled;

    void init(uintptr_t base);

    // Takes the main menu's data provider. Game thread only.
    void claim_ready(void* provider);

    // False when the claim cannot be sent on this build.
    bool available();
}

namespace collector {
    // Claims the "Collector Rewards" special events give for completed conditions.
    extern bool enabled;

    void init(uintptr_t base);

    // Takes the main menu's data provider and game modes object. Game thread only.
    void claim_ready(void* provider, void* game_modes);

    // False when the claim cannot be sent on this build.
    bool available();
}

namespace car_unlock {
    // Unlocks cars that have all their blueprints, one after another.
    extern bool enabled;

    void init(uintptr_t base);

    // Takes the main menu's data provider. Game thread only.
    void claim_ready(void* provider);

    // False when the request cannot be sent on this build.
    bool available();
}

namespace car_assembly {
    // Assembles the ready parts of cars built from parts, one after another.
    extern bool enabled;

    void init(uintptr_t base);

    // Takes the main menu's data provider. Game thread only.
    void claim_ready(void* provider);

    // False when the request cannot be sent on this build.
    bool available();
}

namespace car_news {
    // Leaves the cars that car_unlock, car_assembly and star_up handle out of the "You have enough
    // blueprints" and "Part ready to build" popup.
    void install_hook(uintptr_t base);
}

namespace star_up {
    // Gives owned cars their next star once they have the blueprints for it.
    extern bool enabled;

    void init(uintptr_t base);

    // Takes the main menu's data provider. Game thread only.
    void claim_ready(void* provider);

    // False when the request cannot be sent on this build.
    bool available();
}

namespace auto_upgrade {
    // Buys upgrade stages with credits for the owned cars that match the filters, cheapest first.
    extern bool enabled;

    constexpr int CLASS_COUNT = 5;   // in the game's order: A, B, C, D, S
    constexpr int STAT_COUNT  = 4;   // top speed, acceleration, handling, nitro
    constexpr int PART_RARITY_COUNT = 3;   // uncommon, rare, epic
    constexpr int32_t MIN_STARS = 1;
    constexpr int32_t MAX_STARS = 6;

    extern bool    classes[CLASS_COUNT];
    extern bool    stats[STAT_COUNT];
    extern int32_t min_stars;
    extern int32_t max_stars;
    extern int32_t min_rank;
    extern int32_t max_rank;       // 0: no limit. Checked before each stage, which can pass it
    extern int32_t max_stage;      // 0: as far as the stars allow
    extern int32_t keep_credits;
    extern bool    include_lent;   // cars an event lends ("FREE TRY"), once seen on a screen
    // Import parts, highest rank first, once no stage is affordable. Owned cars only, no wildcards.
    extern bool    apply_parts;
    extern bool    part_rarities[PART_RARITY_COUNT];

    void clamp_filters();
    void init(uintptr_t base);

    // Takes the main menu's data provider. Game thread only.
    void claim_ready(void* provider);

    // Remembers the lent cars of a car list or a car's page. Takes any screen. Game thread only.
    void note_lent_cars(void* screen);

    // Goes on after a refused upgrade.
    void resume();

    // Why the last check bought nothing.
    enum class Idle { None, NoCars, NothingToBuy, CreditLimit, NoBalance };

    struct Status {
        int32_t bought;    // stages, since the tool was loaded
        int32_t parts;     // import parts applied
        int64_t spent;
        bool    stopped;   // by a refused upgrade
        Idle    idle;
        int32_t price;     // of the stage or part the credit limit holds back
        int32_t balance;   // the real one
    };
    Status status();

    // False when the request cannot be sent on this build.
    bool available();
    bool parts_available();

    // "3 stages and 1 import part for 24000 credits". Leaves out what is zero.
    std::string describe(int32_t stages, int32_t parts, int64_t spent);
}

namespace map_rewards {
    // Claims the unlocked rewards on the career map, such as "10 Tokens".
    extern bool enabled;

    void init(uintptr_t base);

    // Shows rewards claimed off the map as claimed on it. Takes any screen that was just shown.
    // Game thread only.
    void screen_shown(void* screen);

    // Notes which rewards are ready. Takes the main menu's game modes object, which may not
    // outlive the menu. Game thread only.
    void collect(void* game_modes);

    // Claims the next one noted. Takes the main menu's data provider. Game thread only.
    void claim_ready(void* provider);

    // False when the claim cannot be sent on this build.
    bool available();
}

namespace screen_log {
    // Logs the name of each screen the game opens.
    void install_hook(uintptr_t base);
}

namespace reward_screens {
    // Skips the screens that only list rewards already granted, and "TRIUMPH REWARD UNLOCKED".
    // Card pack openings have their own screen and still play.
    extern bool skip_enabled;

    void install_hook(uintptr_t base);

    // False when the screens could not be hooked on this build.
    bool available();
}

namespace multiplier {
    // Claims the "multiply your credits" offer shown after a race.
    extern bool enabled;

    void install_hook(uintptr_t base);

    // A claim was sent and the server has not answered yet.
    bool claiming();

    // False when the offer could not be hooked on this build.
    bool available();
}

namespace restart {
    // Restarting a career race or daily event from the pause menu goes on with the attempt already paid for.
    extern bool enabled;

    void install_hook(uintptr_t base);

    // A race of a kind that cannot be restarted for free. Game thread only.
    void other_race_starting();

    // Reported by the race requests. True when the start request must not be sent: the callback
    // was taken over and gets its answer from tick(). Game thread only.
    bool career_starting(int32_t event_id, int32_t car_id, int32_t option, void* callback);
    bool daily_event_starting(const void* event_id, int32_t car_id, int32_t option,
                              void* callback);
    void race_finishing(int32_t attempt_id);

    // Call while the game dispatches a message, where it may open a screen. Game thread only.
    void tick();

    // A restart now would be free. Game thread only.
    bool ready();

    // Restarts from the open pause menu without its warning. Call only when ready, and where
    // tick() may be called.
    void confirm(void* pause_screen);

    // False when the requests or the pause menu could not be hooked on this build.
    bool available();
}

namespace farm {
    // Drives races of one kind one after another, beginning with the one that is running when it
    // is turned on, or else the next one started. Multiplayer begins at the hub, where the farm starts every match itself.
    // SpecialEvent also covers events made of several races, which use the daily events' requests.
    enum class Mode { Career, DailyEvent, SpecialEvent, Multiplayer };
    enum class Phase { WaitingForRace, Racing, Results, CarSelection, Starting };

    struct Status {
        Phase   phase;
        int32_t event_id;   // the stage in a special event, 0 in a daily event
        int32_t races;
        int32_t tokens_spent;
        Mode     mode;
        bool     running;
        // GetTickCount64 times, 0 until they happen. The wait for the first race does not count.
        uint64_t started_at;
        uint64_t last_finish_at;
        uint64_t ended_at;
        // On the race's own clock, kept after the finish until the next race starts.
        int64_t  race_time_us;
        char     end_reason[192];   // empty while there is no ended run to show
    };

    // Career: moves on to the next event with flags left to win, or repeats the first one.
    extern bool next_event;

    // Refills an empty tank with the popup's free CLAIM button.
    extern bool claim_refills;
    // The same for the tickets of daily and special events, once too few are left for a race.
    extern bool claim_tickets;
    // Once no free claim is left, lets the two above pay tokens, up to token_limit in one run.
    extern bool    pay_tokens;
    extern int32_t token_limit;

    // Races to finish before stopping, 0 for no limit.
    extern int32_t race_limit;
    extern bool stop_on_promotion;
    extern bool stop_on_series_rewards;
    extern bool stop_at_time_enabled;
    extern int32_t stop_at_hour;
    extern int32_t stop_at_minute;

    void install_hook(uintptr_t base);
    // Turning one mode on turns the others off.
    void set_enabled(Mode mode, bool on);
    void disable();
    bool enabled(Mode mode);
    bool enabled();
    Status status();
    // Forgets why the last run ended.
    void dismiss_summary();

    // The open daily event hub, also while a race runs above it, or null. Game thread only.
    void* event_hub();
    // The same for the hub of a special event's stage.
    void* special_event_hub();

    // The screen in front, or null while it takes no input or another one opens or closes.
    // Game thread only.
    void* front_screen();

    // Writes the open screens to the log, front to back, with what decides if they are clickable.
    void log_screens(uintptr_t slot);

    // The topmost screen that takes input, was shown at least shown_ms ago and has this function
    // in its vtable, or null. Game thread only.
    void* clickable_screen(uintptr_t slot, uintptr_t function_rva, uint64_t shown_ms);

    // The current race belongs to the farm, so the auto-pilot should drive it.
    bool driving();

    // Call once per race step with the player's car. Game thread only.
    void race_tick(uintptr_t car, int64_t delta_us);

    // Reported by the race requests. Daily events have no number and pass 0,
    // special events pass the stage. Game thread only.
    void race_started(Mode mode, int32_t event_id, int32_t car_id);
    void race_finished();
    void race_cancelled();
    void multiplayer_matchmaking_started();
    void multiplayer_matchmaking_cancelled();
    void multiplayer_rewards_claim_requested();

    // False when the screens could not be hooked on this build.
    bool available();
}

namespace farm_hud {
    // Shows the farm's progress in a small window, also while the menu is closed.
    extern bool enabled;

    // What the farm is doing, or what it needs from you to begin.
    const char* step(const farm::Status& status);
    void render();
}

} // namespace features
