#pragma once
#include <cstdint>
#include <vector>

// The hub screen of a daily event, "TLE" (time limited event) in the game's names.
namespace game::daily_event {

struct Progress {
    int32_t claimed;
    int32_t limit;   // 0 when the reward can be won without end

    bool finished() const { return limit > 0 && claimed >= limit; }
};

struct Tickets {
    uint32_t owned;
    uint32_t cost;
};

void init(uintptr_t base);

bool is_hub(const void* screen);

// The goals behind the solo reward cards. Empty when they could not be read.
std::vector<void*> goals(const void* hub);
Progress progress(void* goal);

// The goal's vector of conditions, laid out like the ones of career goals.
const void* conditions(void* goal);

// False when they could not be read.
bool tickets(const void* hub, Tickets& out);

// The id the race requests carry. Null when it could not be read.
const void* event_id(const void* hub);

// The best time the game has for the player, in microseconds. 0 when there is none, or when it
// could not be read.
int64_t best_time_us(const void* hub);

} // namespace game::daily_event
