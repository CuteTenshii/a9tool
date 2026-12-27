#pragma once
#include <cstdint>
#include <vector>

// The solo reward cards on an event's hub screen, and the goal behind each of them.
namespace game::solo_rewards {

struct Progress {
    int32_t claimed;
    int32_t limit;   // 0 when the reward can be won without end

    bool finished() const { return limit > 0 && claimed >= limit; }
};

struct Tickets {
    uint32_t owned;
    uint32_t cost;
};

// Where a kind of event keeps its cards, and the goal getters in the goal's vtable.
struct Layout {
    uintptr_t hub_cards;
    uintptr_t card_goal;
    uintptr_t vt_limit;
    uintptr_t vt_claimed;
    uintptr_t vt_conditions;
};

// Empty when they could not be read.
std::vector<void*> goals(uintptr_t base, const void* hub, const Layout& layout);
Progress progress(void* goal, const Layout& layout);

} // namespace game::solo_rewards
