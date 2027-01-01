#pragma once
#include <cstdint>

// The requests the game sends to its server. Callbacks run on the thread that sends them.
namespace game::requests {

enum class Race { Career, DailyEvent, SpecialEvent };

struct Start {
    Race        race;
    const void* event_id;   // as the game passes it: an int32_t, except in daily events
    int32_t     stage_id;   // only in special events
    int32_t     car_id;
    int32_t     option;
    void*       callback;
};

struct Finish {
    Race     race;
    int32_t  attempt_id;
    uint8_t* stats;   // RaceStats, offsets::RACE_STATS_*
};

// Requests that are only known by name. All are about multiplayer, except for RaceCancelled.
enum class Event {
    RaceCancelled,   // of any kind
    MatchmakingStarted,
    MatchmakingCancelled,   // or the race it led to
    RaceStarted,
    RaceFinished,
    RewardsClaimed,
};

struct Callbacks {
    // False when the request must not be sent. Only right when something else answers the
    // callback: the server numbers the requests and the game waits for the answer.
    bool (*race_starting)(const Start& start);
    // May change the stats that are sent. The game gets its own back afterwards.
    void (*race_finishing)(const Finish& finish);
    void (*race_finished)(const Finish& finish);
    void (*sent)(Event event);
};

// Also logs the name of every request, whether the game or this tool sent it.
void install_hooks(uintptr_t base, const Callbacks& callbacks);

// False when the end of a career race could not be hooked on this build.
bool available();
// The same for the races of special events.
bool special_events_available();

// The byte of the stats that says whether a race of this mode was won, or null when it has none.
uint8_t* won_flag(uint8_t* stats);

} // namespace game::requests
