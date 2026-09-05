#pragma once
#include <cstdint>

// Finds the game's view-projection matrix at runtime.
//
// There is no VP matrix offset in offsets.h and no way to derive one without the
// binary, so instead of hardcoding an address this searches for it: every racer
// world position is already known from the Race::Update snapshot, so a candidate
// float[16] is simply one that projects those known positions to plausible screen
// coordinates. A match has to survive several frames of the cars actually moving
// before it is trusted, which is what rules out coincidences.
namespace features::camera {

    enum class State {
        Idle,       // never searched
        Scanning,   // walking the address space
        Verifying,  // a candidate matched, confirming it across frames
        Found,      // confirmed and in use
        NotFound,   // full pass, nothing survived verification
    };

    extern State     state;
    extern uintptr_t address;     // confirmed matrix address, 0 when unknown
    extern bool      transposed;  // stored column-major; get() hands back row-major

    // Progress readout for the menu.
    extern uint64_t scanned_mb;
    extern uint32_t candidates_found;

    void start_scan();
    void stop_scan();     // also joins the worker; safe to call when idle

    // Once per rendered frame: verifies a pending candidate, or re-checks the
    // confirmed matrix and drops it if it stops projecting sensibly.
    void tick(int screen_w, int screen_h);

    // Copies the live matrix in row-major order. False when none is confirmed.
    bool get(float out[16]);

    const char* status_text();

} // namespace features::camera
