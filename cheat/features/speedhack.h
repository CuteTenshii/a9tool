#pragma once

namespace features::speedhack {
    extern bool  enabled;
    extern float multiplier;  // 1.0 = normal, 2.0 = double, etc.

    void apply();  // call once per frame
}
