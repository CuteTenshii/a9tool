#pragma once
#include <cstdint>

// Locating the RacerState struct at runtime.
//
// The RS_* offsets in offsets.h are confirmed correct *for a RacerState* — the
// serializer at sub_14463a1d0 pairs every field name with its offset, so the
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

// Which object the location is relative to. The racer's sub-object slots are
// included — the 2026-11-20 racer grew new ones (+0x20/+0x38/+0x40, plus the
// second entity at +0x50) — because the state has to hang off one of the
// objects the game itself reaches from the wrapper, so the probe covers all
// the slots the new Race::Update walk touches.
enum class Base { Racer, Entity, PA, PB, PD, P20, P38, P40, P50 };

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

// Stops a running deep search and waits for it. Shutdown-only: once called the
// stop flag stays set and deep_search refuses to start, so no sweep can
// outlive the shutdown sequence.
void cancel_deep_search();

// Hook on the state serialiser. Diagnostic only: its caller chain is the
// "raw_observations" recorder (sub_144639a60 — strings "abs_time_s" /
// "car_state" / "raw_observations"), so the state it is handed is a COPY
// embedded at entry+0x110 of a recording vector, not the live object. The
// first-call dump proves the RS_* layout against real field values, but
// resolve() must never treat the pointer as a live write target.
void install_serialiser_hook(uintptr_t base);

extern uintptr_t serialiser_last_state;  // third argument, last call
extern long      serialiser_calls;
extern bool      serialiser_on_stack;    // transient buffer rather than an object
extern bool      serialiser_hooked;

} // namespace game::racer_state
