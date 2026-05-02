#pragma once
#include "../utils/math.h"
#include <cstdint>

namespace game {

constexpr int MAX_RACERS = 12;

struct RacerSnapshot {
    Vec3  pos;
    Vec3  velocity;
    float nitroNorm;  // 0..1
    bool  valid;
};

extern RacerSnapshot g_racers[MAX_RACERS];
extern int           g_racer_count;
extern void*         g_race;

void install_hooks();

} // namespace game
