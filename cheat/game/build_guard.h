#pragma once
#include <cstdint>

// Every RVA in offsets.h belongs to one specific build of the game. Against any
// other build they address unrelated code and data, so the guard has to be
// consulted by everything that dereferences one - not just by the hook installer.
// Fingerprint-based features (camera, racer_state) validate what they find and
// do not need it.
namespace game {

// Compares the running image against offsets::EXPECTED_*, logs the [build] line
// either way, and caches the verdict. Safe to call more than once.
bool verify_build(uintptr_t base);

extern bool        g_build_ok;      // false until verify_build says otherwise
extern const char* g_build_status;  // human-readable reason, for the menu

} // namespace game
