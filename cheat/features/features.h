#pragma once
#include <cstdint>

namespace features {

namespace speedhack {
    extern bool  enabled;
    extern float multiplier;
    void apply();
}

namespace nitro {
    extern bool enabled;
}

namespace invuln {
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
