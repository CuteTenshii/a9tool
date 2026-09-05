#pragma once
#include <cstdint>

// Locating the RacerState struct at runtime.
//
// The RS_* offsets in offsets.h are confirmed correct *for a RacerState* — the
// serializer at sub_145e2f9a0 pairs every field name with its offset, so the
// layout is not in doubt. What was wrong is where the code looked for one: it
// used *(racer + RACER_ENTITY) directly, and that object cannot be a RacerState.
// Race::Update calls through it (`mov rax,[rbx]` / `call [rax+0x48]`), so its
// first eight bytes are a vtable pointer, which would overlap the float at +0x04.
//
// Rather than guess a new offset, this searches for the struct: a RacerState has
// seventeen consecutive bools at +0x08..+0x18 and normalised floats at known
// places, which together make a fingerprint that is cheap to test and hard to hit
// by accident. The probe runs once, logs what it finds, and the Debug tab shows it.
namespace game::racer_state {

enum class Mode {
    Unknown,        // not probed yet
    NotFound,       // probe ran, nothing matched
    EntityOffset,   // entity + off
    EntityPointer,  // *(entity + off)
    RacerOffset,    // racer + off
    RacerPointer,   // *(racer + off)
};

extern Mode      mode;
extern uintptr_t found_offset;

// True when the memory at `addr` matches the RacerState fingerprint.
bool fingerprint(uintptr_t addr);

// The racer's RacerState, or 0 if it could not be located. Probes on first use
// and whenever the cached location stops fingerprinting.
uintptr_t resolve(uintptr_t racer, uintptr_t entity);

const char* status_text();

} // namespace game::racer_state
