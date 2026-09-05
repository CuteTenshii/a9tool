#pragma once
#include <cstdint>

namespace features {

namespace speedhack {
    extern bool  enabled;
    extern float multiplier;

    constexpr float MIN_MULTIPLIER = 1.0f;
    constexpr float MAX_MULTIPLIER = 10.0f;

    // One second in nanoseconds. Race::Update's delta is an integer tick count of
    // unidentified unit; this is an upper sanity bound that holds for nanoseconds
    // and for any coarser unit.
    constexpr int64_t kMaxPlausibleDelta = 1000000000LL;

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

namespace online {
    // Rewrites any transition to Offline / OfflineMode into Online, so the
    // offline UI gating never engages. See game::connection.
    extern bool enabled;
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

} // namespace features
