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
    Unknown,   // not probed yet
    NotFound,  // probe ran, nothing matched
    Direct,    // base + off
    Indirect,  // *(base + off)
};

// Which object the location is relative to. The racer's sub-objects are included
// because a first attempt that searched only the racer and its entity came up
// empty on a live build.
enum class Base { Racer, Entity, PA, PB, PD };

extern Mode      mode;
extern Base      base;
extern uintptr_t found_offset;

// True when the memory at `addr` matches the RacerState fingerprint.
bool fingerprint(uintptr_t addr);

// The racer's RacerState, or 0 if it could not be located. Probes on first use
// and whenever the cached location stops fingerprinting.
uintptr_t resolve(uintptr_t racer, uintptr_t entity);

const char* status_text();

// Last resort: sweep every writable page for the fingerprint, then sweep again
// for pointers to whatever was found.
//
// Probing outward from the racer assumes the struct is near it. When that keeps
// failing there are two possibilities and they need different fixes - the struct
// is somewhere unrelated, or the fingerprint is wrong - and only a full sweep
// tells them apart. Finding nothing anywhere means the fingerprint is wrong;
// finding it and then learning who points at it gives the path to hardcode.
void deep_search(uintptr_t racer, uintptr_t entity);
extern bool deep_running;

// Hook on the state serialiser. Its third argument IS a live RacerState at the
// moment of the call, by construction - which settles by observation what the
// fingerprint sweep could not: whether one exists in the live path at all, where
// it comes from, and whether it survives the call or is a transient built on the
// stack for the wire and then dropped.
void install_serialiser_hook(uintptr_t base);

extern uintptr_t serialiser_last_state;  // third argument, last call
extern long      serialiser_calls;
extern bool      serialiser_on_stack;    // transient buffer rather than an object
extern bool      serialiser_hooked;

} // namespace game::racer_state
