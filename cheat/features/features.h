#pragma once
#include <cstdint>

namespace features {

namespace speedhack {
    extern bool  enabled;
    extern float multiplier;

    constexpr float MIN_MULTIPLIER = 1.0f;
    constexpr float MAX_MULTIPLIER = 10.0f;

    // Race::Update's delta is in MICROSECONDS: a live capture logged 16665 ticks,
    // which is 1/60 s. So one second is 1e6, and this bound is a quarter-second
    // frame - anything longer is a stall the game itself would not step.
    constexpr int64_t kMaxPlausibleDelta = 250000LL;

    // Returns the tick delta Race::Update should be given this frame. Passes it
    // through unchanged when disabled, or when it is not a plausible frame delta.
    int64_t scale_delta(int64_t dt);
}

namespace nitro {
    extern bool enabled;
}

namespace invuln {
    extern bool enabled;
    // Holds the local player's isInvulnerable flag set. `state` is a located
    // RacerState (see game::racer_state), not the racer or its entity.
    void apply(uintptr_t state);
}

namespace tokens {
    extern bool    enabled;
    extern int32_t fixed_value;

    // Resolved pointer chain: global -> AppManager -> ProfileManager -> ProfileStruct.
    struct Chain {
        uintptr_t app_mgr     = 0;
        uintptr_t profile_mgr = 0;
        uintptr_t profile_obj = 0;
    };

    // Fills as much of the chain as is currently live; returns true only when
    // profile_obj resolved, i.e. the token field is safe to read or write.
    bool resolve(uintptr_t base, Chain& out);

    void tick(uintptr_t base);
}

namespace garage {
    extern bool    enabled;
    extern int32_t level;

    // 60 is the highest level the game offers.
    constexpr int32_t MIN_LEVEL = 1;
    constexpr int32_t MAX_LEVEL = 60;

    void clamp_level();
    void install_hook(uintptr_t base);

    // False when the getter could not be hooked on this build.
    bool available();

    // Level the game last returned before spoofing, or -1 if it has not asked yet.
    int32_t real_level();
}

} // namespace features
