#include "daily_event.h"
#include "../offsets.h"
#include "../utils/memory.h"

namespace {

constexpr game::solo_rewards::Layout layout_with(uintptr_t hub_cards) {
    return { hub_cards, offsets::EVENT_CARD_GOAL, offsets::EVENT_GOAL_VT_LIMIT,
             offsets::EVENT_GOAL_VT_CLAIMED, offsets::EVENT_GOAL_VT_CONDITIONS };
}

constexpr game::solo_rewards::Layout kLayout           = layout_with(offsets::EVENT_HUB_CARDS);
constexpr game::solo_rewards::Layout kActivationLayout = layout_with(offsets::ACTIVATION_HUB_CARDS);

uintptr_t s_base = 0;

// The displacement every virtual method of a virtual base starts by applying.
uintptr_t adjusted(const void* object) {
    const uintptr_t base = reinterpret_cast<uintptr_t>(object);
    return base - mem::read<int32_t>(base - sizeof(int32_t));
}

// Null when it could not be read.
void* event_of(const void* hub) {
    const bool activation = game::daily_event::is_activation_hub(hub);
    if (!activation && !game::daily_event::is_hub(hub)) return nullptr;
    const uintptr_t field = activation ? offsets::ACTIVATION_HUB_EVENT : offsets::EVENT_HUB_EVENT;
    void* event = nullptr;
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(hub) + field, &event, sizeof(event)) ||
        !mem::has_vtable(event, s_base + offsets::DAILY_EVENT_VTABLE_RVA))
        return nullptr;
    return event;
}

} // namespace

void game::daily_event::init(uintptr_t base) { s_base = base; }

bool game::daily_event::is_hub(const void* screen) {
    return s_base && mem::has_vtable(screen, s_base + offsets::EVENT_HUB_VTABLE_RVA);
}

bool game::daily_event::is_activation_hub(const void* screen) {
    return s_base && mem::has_vtable(screen, s_base + offsets::ACTIVATION_HUB_VTABLE_RVA);
}

std::vector<void*> game::daily_event::goals(const void* hub) {
    if (is_activation_hub(hub)) return solo_rewards::goals(s_base, hub, kActivationLayout);
    return is_hub(hub) ? solo_rewards::goals(s_base, hub, kLayout) : std::vector<void*>{};
}

game::daily_event::Progress game::daily_event::progress(void* goal) {
    return solo_rewards::progress(goal, kLayout);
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
