#include "solo_rewards.h"
#include "optional.h"
#include "../utils/log.h"
#include "../utils/memory.h"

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
            !mem::has_methods(reinterpret_cast<const void*>(goal), base,
                              { layout.vt_conditions, layout.vt_limit, layout.vt_claimed })) {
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
