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

} // namespace game::daily_event
