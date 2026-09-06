#pragma once
#include <cstdint>
#include <cstddef>

// A value scanner, in the tool rather than in Binary Ninja.
//
// Most of what is left to find - fuel, condition progress, the token balance on
// a new build - is a small number the game shows on screen and changes when you
// do something. Finding those statically means walking a UI string up through
// several call hops, and this binary has no usable string xrefs, so each hop
// costs a 20-minute .text scan. Scanning for the value while the game runs takes
// two minutes and needs no analysis at all.
//
// Reads go through ReadProcessMemory on our own process, so a page freed between
// the VirtualQuery and the read fails that read instead of faulting the game.
namespace features::scanner {

enum class ValueType { Int32, Float };

enum class Compare {
    Exact,      // equals the value typed in
    Changed,    // differs from the previous scan
    Unchanged,
    Increased,
    Decreased,
};

struct Hit {
    uintptr_t addr = 0;
    int32_t   raw  = 0;   // last value seen, as raw bits
};

extern ValueType type;
extern bool      scanning;
extern uint64_t  scanned_mb;
extern size_t    result_count;
extern bool      truncated;      // hit the result cap
extern char      status[128];

// Absolute tolerance for float "exact" matches. A displayed value is rounded,
// so a strict comparison never matches the stored float.
extern float     tolerance;

// raw is the bit pattern of the value being searched for (int32 or float bits).
void first_scan(int32_t raw);
void next_scan(Compare cmp, int32_t raw);
void reset();
void cancel();          // also joins the worker; safe when idle

size_t copy_results(Hit* out, size_t max);

// Frozen addresses are rewritten every frame from the render thread.
void   freeze(uintptr_t addr, int32_t raw);
void   unfreeze(uintptr_t addr);
bool   is_frozen(uintptr_t addr);
size_t copy_frozen(Hit* out, size_t max);
void   set_frozen_value(uintptr_t addr, int32_t raw);

// Reads one address right now, for display. False if unreadable.
bool peek(uintptr_t addr, int32_t& out);

// Reads a block for the struct explorer. False if any of it is unreadable.
bool read_block(uintptr_t addr, void* out, size_t len);

// Writes a hex + int + float dump of a block to the log, for pasting back.
void dump_to_log(uintptr_t addr, size_t len);

void tick();   // once per rendered frame: reapply frozen values

} // namespace features::scanner
