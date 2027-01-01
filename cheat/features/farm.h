#pragma once
#include <cstdint>

namespace features::farm {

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

void init(uintptr_t base);
// Turning one mode on turns the others off.
void set_enabled(Mode mode, bool on);
void disable();
bool enabled(Mode mode);
bool enabled();
Status status();
// Forgets why the last run ended.
void dismiss_summary();

// Does the next step once the screen in front is ready for it. Call between two messages of the
// game's loop, where a screen may be opened. Game thread only.
void tick();

// Logs it while the farm is on.
void screen_changed(uintptr_t vtable, const char* what, int32_t state);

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

} // namespace features::farm
