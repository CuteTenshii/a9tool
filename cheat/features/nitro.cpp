#include "features.h"
#include "../game/car.h"
#include "../utils/log.h"

bool features::nitro::enabled = false;

// Refilling at every drained point would raise a gain event each frame.
static constexpr float kRefillBelow = 0.9f;
// A shockwave only comes from a completely full bar.
static constexpr float kRefillIdleBelow = 0.999f;

void features::nitro::tick(uintptr_t car) {
    if (!enabled) return;

    const game::car::Nitro n = game::car::nitro(car);
    const float below = n.firing ? kRefillBelow : kRefillIdleBelow;
    if (!(n.max > 0.0f) || !(n.points < n.max * below)) return;

    static int s_logged = 0;
    if (s_logged < 5) {
        ++s_logged;
        logger::write("[nitro] refilling: %.2f of %.2f\n", n.points, n.max);
    }
    game::car::add_nitro(car, n.max - n.points);
}
