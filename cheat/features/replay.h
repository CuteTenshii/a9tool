#pragma once
#include <cstdint>

namespace features::replay {

// Pauses, slows down, speeds up and seeks the replay the game shows after a race.

void install_hook(uintptr_t base);

// Whether a replay is running, paused ones included.
bool playing();

float time_seconds();
float duration_seconds();
void  seek(float seconds);

// Every new replay starts at 1 and not paused.
float speed();
void  set_speed(float speed);
bool  paused();
void  set_paused(bool paused);

// How fast the next race step has to run while playing(); 0 skips it. Game thread only.
float next_step_speed();

} // namespace features::replay
