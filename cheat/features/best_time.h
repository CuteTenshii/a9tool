#pragma once
#include <cstddef>
#include <cstdint>

// The time to beat in each career race and daily event, kept between sessions. It is the player's
// best time, unless another one was typed in.
namespace features::best_time {

// Restarts a race that can no longer beat the best time. Needs Free restart.
extern bool    restart_enabled;
extern int32_t max_restarts;

constexpr int32_t MIN_RESTARTS = 1;
constexpr int32_t MAX_RESTARTS = 1000;

struct Status {
    bool    event_known;   // a daily event was opened or a race started, and it could be told apart
    int32_t best_ms;       // the time to beat, 0 when there is none
    bool    typed;         // best_ms was typed in
    int32_t restarts;
};

void load();

// Reported by the race requests, restarts included. Game thread only.
void career_starting(int32_t event_id);
void daily_event_starting(const void* event_id);

// Takes the RaceStats before any spoofing. Game thread only.
void race_finished(const uint8_t* stats);

// Call once per race step with the player's car. Game thread only.
void tick(uintptr_t car, int64_t delta_us);

// True while a restart waits for the pause menu. The finish line can be less than a frame away
// by then, so the race has to be slowed down. Game thread only.
bool restart_pending();

// Call while the game dispatches a message, where it may open a screen. Game thread only.
void tick_screens();

// Safe from any thread. set_best changes the event last opened or started; 0 forgets
// what was typed or saved, which leaves the game's own best time where it is known.
Status status();
void   set_best(int32_t time_ms);

void format(int32_t time_ms, char* out, size_t size);

// Accepts "1:10.250" and "70.25".
bool parse(const char* text, int32_t& time_ms);

} // namespace features::best_time
