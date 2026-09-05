#pragma once
#include <cstdint>

namespace features {

namespace speedhack {
    extern bool  enabled;
    extern float multiplier;

    constexpr float MIN_MULTIPLIER = 1.0f;
    constexpr float MAX_MULTIPLIER = 10.0f;

    // Returns the delta time Race::Update should be given this frame. Passes dt
    // through unchanged when disabled, or when dt is not a plausible frame time.
    float scale_delta(float dt);
}

namespace nitro {
    extern bool enabled;
}

namespace invuln {
    extern bool enabled;
    // Holds the local player's isInvulnerable flag set. `entity` is the racer
    // entity (RacerState) pointer, not the racer itself.
    void apply(uintptr_t entity);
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
