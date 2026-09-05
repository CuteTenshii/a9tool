#include "features.h"

bool  features::speedhack::enabled    = false;
float features::speedhack::multiplier = 2.0f;

// Race::Update takes a float* delta time as arg2. Scaling that value makes the
// entire race simulation — physics, opponents, timers — advance faster, which is
// what a speed hack is here; there is no single "car speed" field to write.
float features::speedhack::scale_delta(float dt) {
    if (!enabled) return dt;

    // A real frame time is a small positive number. Anything else (0, negative,
    // NaN, or a whole second) means either a paused/stalled frame or that arg2
    // was not the value we think it is — leave it alone rather than guess.
    if (!(dt > 0.0f) || dt >= 1.0f) return dt;

    float m = multiplier;
    if (m < MIN_MULTIPLIER) m = MIN_MULTIPLIER;
    if (m > MAX_MULTIPLIER) m = MAX_MULTIPLIER;

    // Keep the scaled step inside the same "plausible frame time" window the game
    // itself would see on a slow frame, so a 10x multiplier at 30 fps does not
    // hand the integrator a step it will clamp or blow up on.
    float scaled = dt * m;
    if (scaled > 0.5f) scaled = 0.5f;
    return scaled;
}
