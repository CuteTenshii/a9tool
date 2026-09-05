#include "features.h"
#include "../utils/log.h"

bool  features::speedhack::enabled    = false;
float features::speedhack::multiplier = 2.0f;

// Race::Update's second argument is an int64_t* tick delta, NOT a float* in
// seconds. Verified in the disassembly of sub_1448caef0:
//
//   mov  rax, qword [rdx]          ; 64-bit load from arg2
//   ...
//   add  qword [rbx+0x2c8], rax    ; integer add into the per-racer time accumulator
//
// Scaling that value makes the whole race simulation - physics, opponents,
// timers - advance faster; there is no single "car speed" field to write.
// The tick unit is not identified, but a plain multiplier does not need it: the
// first observed value is logged so it can be checked against a known frame time.
int64_t features::speedhack::scale_delta(int64_t dt) {
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        logger::write("[speedhack] first observed delta = %lld ticks\n",
                      static_cast<long long>(dt));
    }

    if (!enabled) return dt;

    // A frame delta is positive and well under a second in any plausible unit
    // (nanoseconds, 100 ns, microseconds). Anything else means a stalled frame or
    // that arg2 is not what we think it is, so leave it alone rather than guess.
    if (dt <= 0 || dt > kMaxPlausibleDelta) return dt;

    float m = multiplier;
    if (m < MIN_MULTIPLIER) m = MIN_MULTIPLIER;
    if (m > MAX_MULTIPLIER) m = MAX_MULTIPLIER;

    int64_t scaled = static_cast<int64_t>(static_cast<double>(dt) * m);
    if (scaled < dt)                 scaled = dt;   // overflow / rounding guard
    if (scaled > kMaxPlausibleDelta) scaled = kMaxPlausibleDelta;
    return scaled;
}
