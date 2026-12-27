#include "solo_rewards.h"
#include "../utils/log.h"
#include "../utils/memory.h"

namespace {

struct OptionalInt {
    int32_t value;
    bool    present;
};

bool has_getters(uintptr_t base, uintptr_t goal, const game::solo_rewards::Layout& layout) {
    uintptr_t vtable = 0;
    if (!goal || !mem::safe_read(goal, &vtable, sizeof(vtable))) return false;
    for (const uintptr_t slot : { layout.vt_conditions, layout.vt_limit, layout.vt_claimed }) {
        uintptr_t getter = 0;
        if (!mem::safe_read(vtable + slot, &getter, sizeof(getter)) ||
            !mem::is_executable_address(base, getter))
            return false;
    }
    return true;
}

} // namespace

std::vector<void*> game::solo_rewards::goals(uintptr_t base, const void* hub, const Layout& layout) {
    constexpr uintptr_t kMaxCards = 32;
    uintptr_t range[2] = {};
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(hub) + layout.hub_cards, range, sizeof(range)) ||
        range[1] < range[0] || range[1] - range[0] > kMaxCards * sizeof(void*))
        return {};

    std::vector<void*> goals;
    for (uintptr_t entry = range[0]; entry < range[1]; entry += sizeof(void*)) {
        uintptr_t card = 0, goal = 0;
        if (!mem::safe_read(entry, &card, sizeof(card)) ||
            !mem::safe_read(card + layout.card_goal, &goal, sizeof(goal)) ||
            !has_getters(base, goal, layout)) {
            logger::write("[event] a solo reward card has no readable goal\n");
            return {};
        }
        goals.push_back(reinterpret_cast<void*>(goal));
    }
    return goals;
}

game::solo_rewards::Progress game::solo_rewards::progress(void* goal, const Layout& layout) {
    OptionalInt limit{};
    mem::vcall<void*>(goal, layout.vt_limit, &limit);
    return { mem::vcall<int32_t>(goal, layout.vt_claimed), limit.present ? limit.value : 0 };
}
