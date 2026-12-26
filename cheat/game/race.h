#pragma once
#include "../utils/math.h"
#include <cstdint>

namespace game {

constexpr int MAX_RACERS = 12;

struct RacerSnapshot {
    Vec3  pos;
    Vec3  velocity;
    Vec3  angVelocity;
    float nitroNorm;   // 0..1
    bool  nitroActive;
    bool  isLocal;
    bool  valid;
};

extern RacerSnapshot g_racers[MAX_RACERS];
extern int           g_racer_count;
extern void*         g_race;

// Why the race hooks are or are not live — shown in the menu's Debug tab.
extern const char*   g_hook_status;
extern bool          g_hooks_live;

// False once the race on screen has ended, even though its last snapshots remain.
bool race_running();

void install_hooks();

} // namespace game
