#pragma once
#include <cstdint>
#include <functional>

// Walks the career's events. Every object's class is checked before it is used.
// Everything here calls game code: use it on the game thread only.
namespace game::career {

void init(uintptr_t base);

// Takes the main menu's game modes object. Stops when visit returns false. Returns false
// when the career is not laid out as expected, in which case visit may have run for some
// of the events.
bool for_each_event(void* game_modes, const std::function<bool(void* event)>& visit);

struct Reward {
    uint8_t type;
    int32_t id;
    int32_t amount;
};

// The reward on the map behind this event. False when the event has none.
bool map_reward(void* event, Reward& out);

} // namespace game::career
