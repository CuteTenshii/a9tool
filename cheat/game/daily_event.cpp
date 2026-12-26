#include "daily_event.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"

namespace {

struct OptionalInt {
    int32_t value;
    bool    present;
};

uintptr_t s_base = 0;

// The displacement every virtual method of a virtual base starts by applying.
uintptr_t adjusted(const void* object) {
    const uintptr_t base = reinterpret_cast<uintptr_t>(object);
    return base - mem::read<int32_t>(base - sizeof(int32_t));
}

bool has_goal_getters(uintptr_t goal) {
    uintptr_t vtable = 0;
    if (!goal || !mem::safe_read(goal, &vtable, sizeof(vtable))) return false;
    for (const uintptr_t slot : { offsets::EVENT_GOAL_VT_CONDITIONS, offsets::EVENT_GOAL_VT_LIMIT,
                                  offsets::EVENT_GOAL_VT_CLAIMED }) {
        uintptr_t getter = 0;
        if (!mem::safe_read(vtable + slot, &getter, sizeof(getter)) ||
            !mem::is_executable_address(s_base, getter))
            return false;
    }
    return true;
}

// Null when it could not be read.
void* event_of(const void* hub) {
    if (!game::daily_event::is_hub(hub)) return nullptr;
    void* event = nullptr;
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(hub) + offsets::EVENT_HUB_EVENT, &event,
                        sizeof(event)) ||
        !mem::has_vtable(event, s_base + offsets::DAILY_EVENT_VTABLE_RVA))
        return nullptr;
    return event;
}

} // namespace

void game::daily_event::init(uintptr_t base) { s_base = base; }

bool game::daily_event::is_hub(const void* screen) {
    return s_base && mem::has_vtable(screen, s_base + offsets::EVENT_HUB_VTABLE_RVA);
}

std::vector<void*> game::daily_event::goals(const void* hub) {
    constexpr uintptr_t kMaxCards = 32;
    if (!is_hub(hub)) return {};
    uintptr_t range[2] = {};
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(hub) + offsets::EVENT_HUB_CARDS, range,
                        sizeof(range)) ||
        range[1] < range[0] || range[1] - range[0] > kMaxCards * sizeof(void*))
        return {};

    std::vector<void*> goals;
    for (uintptr_t entry = range[0]; entry < range[1]; entry += sizeof(void*)) {
        uintptr_t card = 0, goal = 0;
        if (!mem::safe_read(entry, &card, sizeof(card)) ||
            !mem::safe_read(card + offsets::EVENT_CARD_GOAL, &goal, sizeof(goal)) ||
            !has_goal_getters(goal)) {
            logger::write("[event] a solo reward card has no readable goal\n");
            return {};
        }
        goals.push_back(reinterpret_cast<void*>(goal));
    }
    return goals;
}

game::daily_event::Progress game::daily_event::progress(void* goal) {
    OptionalInt limit{};
    mem::vcall<void*>(goal, offsets::EVENT_GOAL_VT_LIMIT, &limit);
    return { mem::vcall<int32_t>(goal, offsets::EVENT_GOAL_VT_CLAIMED),
             limit.present ? limit.value : 0 };
}

const void* game::daily_event::conditions(void* goal) {
    return mem::vcall<const void*>(goal, offsets::EVENT_GOAL_VT_CONDITIONS);
}

bool game::daily_event::tickets(const void* hub, Tickets& out) {
    void* const event = event_of(hub);
    if (!event) return false;
    const uintptr_t context =
        mem::read<uintptr_t>(reinterpret_cast<uintptr_t>(hub) + offsets::SCREEN_CONTEXT);
    void* modes = nullptr;
    if (!mem::safe_read(context + offsets::CONTEXT_GAME_MODES, &modes, sizeof(modes)) ||
        !mem::has_vtable(modes, s_base + offsets::MODES_VTABLE_RVA))
        return false;

    void* events = nullptr;
    mem::vcall<void*>(modes, offsets::MODES_VT_DAILY_EVENTS, &events);
    if (!mem::has_vtable(events, s_base + offsets::DAILY_EVENTS_VTABLE_RVA)) return false;

    int32_t cost = 0;
    mem::vcall<void*>(event, offsets::DAILY_EVENT_VT_COST, &cost);
    out = { mem::read<uint32_t>(adjusted(events) - offsets::DAILY_EVENTS_TICKETS_BACK),
            static_cast<uint32_t>(cost) };
    return cost >= 0;
}

const void* game::daily_event::event_id(const void* hub) {
    void* const event = event_of(hub);
    return event ? reinterpret_cast<const void*>(adjusted(event) - offsets::DAILY_EVENT_ID_BACK)
                 : nullptr;
}

int64_t game::daily_event::best_time_us(const void* hub) {
    void* const event = event_of(hub);
    if (!event) return 0;
    int64_t time_us = 0;
    mem::vcall<void*>(event, offsets::DAILY_EVENT_VT_BEST_TIME, &time_us);
    return time_us;
}
