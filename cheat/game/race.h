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

// A career race, daily event or special event was started and has not finished yet. Reported by
// the requests that start and finish one. Any thread.
bool solo_race();
void set_solo_race(bool running);

struct RaceStep {
    uintptr_t car;          // the player's; 0 when there is none, like the two below
    uintptr_t physics;
    uintptr_t controller;
    int64_t   delta_us;
    bool      new_race;
};

// Run after every step of the race, on the game thread.
struct RaceCallbacks {
    // Only when the player's car was found, before the snapshots of the cars behind it in the list.
    void (*local_car)(uintptr_t racer, uintptr_t car, int64_t delta_us, bool new_race);
    void (*race_step)(const RaceStep& step);
};

void install_race_hooks(uintptr_t base, const RaceCallbacks& callbacks);

} // namespace game
