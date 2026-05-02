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
    void tick(uintptr_t base);
}

} // namespace features
