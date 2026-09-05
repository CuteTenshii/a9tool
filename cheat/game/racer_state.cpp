#define WIN32_LEAN_AND_MEAN
#include "racer_state.h"
#include "../offsets.h"
#include "../utils/log.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

namespace game::racer_state {

Mode      mode         = Mode::Unknown;
uintptr_t found_offset = 0;

} // namespace game::racer_state

namespace {

char g_status[160] = "not probed yet";

// Search windows. A RacerState is ~0xb0 bytes, so these cover an embedded member
// well past anything plausible without making the probe expensive.
constexpr uintptr_t kDirectSpan  = 0x600;
constexpr uintptr_t kPointerSpan = 0x400;
constexpr size_t    kProbeBytes  = 0xc0;   // enough to cover every RS_* field

// Reads through ReadProcessMemory on our own process: the probe walks offsets
// that may not be mapped, and a failed read beats an access violation.
bool safe_read(uintptr_t addr, void* out, size_t len) {
    if (addr < 0x10000 || addr > 0x7FFFFFFFFFFFULL) return false;
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(addr),
                             out, len, &got) && got == len;
}

bool finite_in(float f, float lo, float hi) {
    uint32_t b; memcpy(&b, &f, 4);
    uint32_t e = (b >> 23) & 0xFF;
    if (e == 0xFF) return false;                                  // inf / nan
    if (e == 0 && (b & 0x7FFFFF) != 0) return false;              // denormal
    return f >= lo && f <= hi;
}

float f_at(const uint8_t* buf, uintptr_t off) {
    float f; memcpy(&f, buf + off, 4); return f;
}

bool fingerprint_buf(const uint8_t* b) {
    // Seventeen consecutive bools, isJumping (+0x08) through isPhysicsEnabled
    // (+0x18). This is the strong part of the test: random memory almost never
    // holds seventeen bytes that are all 0 or 1.
    int ones = 0;
    for (uintptr_t o = 0x08; o <= 0x18; ++o) {
        if (b[o] > 1) return false;
        ones += b[o];
    }
    // All-zero is what a zeroed page looks like, so demand the floats carry it.
    (void)ones;

    if (!finite_in(f_at(b, offsets::RS_NITRO_NORM),     0.0f, 1.0f))   return false;
    if (!finite_in(f_at(b, offsets::RS_INPUT_THROTTLE), -1.0f, 1.0f))  return false;
    if (!finite_in(f_at(b, offsets::RS_INPUT_STEERING), -1.0f, 1.0f))  return false;

    // Position: finite and inside any sane track extent.
    for (uintptr_t o = 0; o < 12; o += 4)
        if (!finite_in(f_at(b, offsets::RS_POSITION + o), -1.0e6f, 1.0e6f)) return false;

    // A rotation quaternion is normalised, which pins down four more floats.
    float qs = 0.0f;
    for (uintptr_t o = 0; o < 16; o += 4) {
        float q = f_at(b, offsets::RS_ROTATION + o);
        if (!finite_in(q, -1.001f, 1.001f)) return false;
        qs += q * q;
    }
    if (qs < 0.9f || qs > 1.1f) return false;

    return true;
}

void set_status(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(g_status, sizeof(g_status) - 1, fmt, ap);
    va_end(ap);
}

const char* mode_name(game::racer_state::Mode m) {
    using M = game::racer_state::Mode;
    switch (m) {
    case M::Unknown:       return "unknown";
    case M::NotFound:      return "not found";
    case M::EntityOffset:  return "entity+off";
    case M::EntityPointer: return "*(entity+off)";
    case M::RacerOffset:   return "racer+off";
    case M::RacerPointer:  return "*(racer+off)";
    }
    return "?";
}

// Scans one object for an embedded RacerState, then for a pointer to one.
bool probe_object(uintptr_t base, game::racer_state::Mode direct,
                  game::racer_state::Mode indirect) {
    uint8_t block[kDirectSpan + kProbeBytes];
    size_t  have = 0;
    for (size_t want = sizeof(block); want >= kProbeBytes; want /= 2) {
        if (safe_read(base, block, want)) { have = want; break; }
    }

    if (have >= kProbeBytes) {
        for (uintptr_t off = 0; off + kProbeBytes <= have; off += 4) {
            if (!fingerprint_buf(block + off)) continue;
            game::racer_state::mode         = direct;
            game::racer_state::found_offset = off;
            return true;
        }
    }

    // One level of indirection: any pointer field could own the state.
    for (uintptr_t off = 0; off < kPointerSpan; off += 8) {
        uintptr_t p = 0;
        if (!safe_read(base + off, &p, sizeof(p))) continue;
        if (p < 0x10000 || (p & 7)) continue;

        uint8_t buf[kProbeBytes];
        if (!safe_read(p, buf, sizeof(buf))) continue;
        if (!fingerprint_buf(buf)) continue;

        game::racer_state::mode         = indirect;
        game::racer_state::found_offset = off;
        return true;
    }
    return false;
}

uintptr_t apply_location(uintptr_t racer, uintptr_t entity) {
    using M = game::racer_state::Mode;
    uintptr_t off = game::racer_state::found_offset;
    uintptr_t p   = 0;
    switch (game::racer_state::mode) {
    case M::EntityOffset:  return entity + off;
    case M::RacerOffset:   return racer + off;
    case M::EntityPointer: return safe_read(entity + off, &p, sizeof(p)) ? p : 0;
    case M::RacerPointer:  return safe_read(racer + off, &p, sizeof(p)) ? p : 0;
    default:               return 0;
    }
}

} // namespace

bool game::racer_state::fingerprint(uintptr_t addr) {
    uint8_t buf[kProbeBytes];
    if (!safe_read(addr, buf, sizeof(buf))) return false;
    return fingerprint_buf(buf);
}

uintptr_t game::racer_state::resolve(uintptr_t racer, uintptr_t entity) {
    if (!racer || !entity) return 0;

    // Cached hit: still cheap to re-verify, and it catches the struct moving.
    if (mode != Mode::Unknown && mode != Mode::NotFound) {
        uintptr_t addr = apply_location(racer, entity);
        if (addr && fingerprint(addr)) return addr;
        logger::write("[state] cached location %s+0x%llx stopped matching, re-probing\n",
                      mode_name(mode), (unsigned long long)found_offset);
        mode = Mode::Unknown;
    }

    // Re-probing every frame while nothing matches would be a per-frame full scan.
    static ULONGLONG s_next_probe = 0;
    ULONGLONG now = GetTickCount64();
    if (mode == Mode::NotFound && now < s_next_probe) return 0;
    s_next_probe = now + 2000;

    if (probe_object(entity, Mode::EntityOffset, Mode::EntityPointer) ||
        probe_object(racer,  Mode::RacerOffset,  Mode::RacerPointer)) {
        uintptr_t addr = apply_location(racer, entity);
        set_status("%s 0x%llx -> %p", mode_name(mode),
                   (unsigned long long)found_offset, reinterpret_cast<void*>(addr));
        logger::write("[state] RacerState located: %s 0x%llx -> %p\n", mode_name(mode),
                      (unsigned long long)found_offset, reinterpret_cast<void*>(addr));
        return addr;
    }

    if (mode != Mode::NotFound) {
        mode = Mode::NotFound;
        set_status("no RacerState found on racer or entity");
        logger::write("[state] no RacerState fingerprint found on racer %p / entity %p\n",
                      reinterpret_cast<void*>(racer), reinterpret_cast<void*>(entity));
    }
    return 0;
}

const char* game::racer_state::status_text() {
    return g_status;
}
