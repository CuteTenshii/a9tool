#include "speedhack.h"
#include "../offsets.h"
#include "../utils/memory.h"

bool  features::speedhack::enabled    = false;
float features::speedhack::multiplier = 2.0f;

void features::speedhack::apply() {
    if (!enabled) return;
    if (offsets::WORLD_PTR == 0 || offsets::LOCAL_PLAYER == 0 || offsets::CAR_SPEED == 0)
        return;

    uintptr_t world = mem::read<uintptr_t>(mem::module_base() + offsets::WORLD_PTR);
    if (!world) return;

    uintptr_t localPlayer = mem::read<uintptr_t>(world + offsets::LOCAL_PLAYER);
    if (!localPlayer) return;

    uintptr_t speedAddr = localPlayer + offsets::CAR_SPEED;
    float current = mem::read<float>(speedAddr);
    mem::write<float>(speedAddr, current * multiplier);

    // If the game caps speed client-side, blow past the cap too
    if (offsets::CAR_MAX_SPEED != 0) {
        uintptr_t maxAddr = localPlayer + offsets::CAR_MAX_SPEED;
        float maxSpeed = mem::read<float>(maxAddr);
        if (maxSpeed > 0.f && current * multiplier > maxSpeed)
            mem::write<float>(maxAddr, current * multiplier + 10.f);
    }
}
