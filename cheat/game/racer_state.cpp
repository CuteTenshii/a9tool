#define WIN32_LEAN_AND_MEAN
#include "racer_state.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/hookguard.h"
#include "../utils/memory.h"
#include <MinHook.h>
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <vector>

namespace game::racer_state {

Mode      mode         = Mode::Unknown;
Base      base         = Base::Entity;
uintptr_t found_offset = 0;
bool      deep_running = false;

} // namespace game::racer_state

namespace {

char g_status[160] = "not probed yet";

// The most recent live pointers seen by resolve(). The deep search runs from the
// menu, which has no racer in hand, and its whole value is relating what it finds
// back to these.
uintptr_t g_last_racer  = 0;
uintptr_t g_last_entity = 0;

// A candidate awaiting the movement check.
uintptr_t s_pending_addr = 0;
ULONGLONG s_pending_tick = 0;
float     s_pending_pos[3] = { 0, 0, 0 };
game::racer_state::Mode s_pending_mode = game::racer_state::Mode::Unknown;
game::racer_state::Base s_pending_base = game::racer_state::Base::Racer;
uintptr_t s_pending_off  = 0;

// Search windows. A RacerState is ~0xb0 bytes. The 2026-11-20 racer object is
// large (the walk touches +0x350) and grew new sub-object slots, so the spans
// were widened rather than re-guessing a location: every hop is safe_read-backed
// and a wrong base just fails the fingerprint.
constexpr uintptr_t kDirectSpan  = 0xc00;
constexpr uintptr_t kPointerSpan = 0x800;
constexpr size_t    kProbeBytes  = 0xc0;   // enough to cover every RS_* field

constexpr int       kMaxBases    = 9;

// Reads through ReadProcessMemory on our own process: the probe walks offsets
// that may not be mapped, and a failed read beats an access violation.
bool safe_read(uintptr_t addr, void* out, size_t len) {
    return mem::safe_read(addr, out, len);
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

// Split out so the deep search can report which test is doing the rejecting.
// If the bool block matches all over memory but the full test never does, the
// fingerprint is wrong; if nothing matches even the bool block, the struct is
// not resident at all.
bool bools_ok(const uint8_t* b) {
    for (uintptr_t o = 0x08; o <= 0x18; ++o)
        if (b[o] > 1) return false;
    return true;
}

bool floats_ok(const uint8_t* b) {
    if (!finite_in(f_at(b, offsets::RS_NITRO_NORM),     0.0f, 1.0f))  return false;
    if (!finite_in(f_at(b, offsets::RS_INPUT_THROTTLE), -1.0f, 1.0f)) return false;
    if (!finite_in(f_at(b, offsets::RS_INPUT_STEERING), -1.0f, 1.0f)) return false;

    float px = f_at(b, offsets::RS_POSITION + 0);
    float py = f_at(b, offsets::RS_POSITION + 4);
    float pz = f_at(b, offsets::RS_POSITION + 8);
    if (!finite_in(px, -1.0e6f, 1.0e6f)) return false;
    if (!finite_in(py, -1.0e6f, 1.0e6f)) return false;
    if (!finite_in(pz, -1.0e6f, 1.0e6f)) return false;

    // A car on a track is never within a few metres of the origin, and this is
    // what rejects the pattern that fooled every previous version: a block of
    // zeros with a single 1.0f in it, which is what basis vectors and identity
    // transforms look like, and which a 3D engine's memory is full of.
    float mag2 = px * px + py * py + pz * pz;
    if (mag2 < 25.0f) return false;   // |pos| < 5

    return true;
}

bool quat_ok(const uint8_t* b) {
    float q[4];
    float qs = 0.0f;
    int   significant = 0;
    for (int i = 0; i < 4; i++) {
        q[i] = f_at(b, offsets::RS_ROTATION + i * 4);
        if (!finite_in(q[i], -1.001f, 1.001f)) return false;
        qs += q[i] * q[i];
        if (q[i] > 0.02f || q[i] < -0.02f) ++significant;
    }
    if (qs < 0.9f || qs > 1.1f) return false;

    // Identity (0,0,0,1) is normalised and is everywhere in memory. A car has a
    // heading, so at least two components carry weight.
    return significant >= 2;
}

bool fingerprint_buf(const uint8_t* b) {
    // Seventeen consecutive bools (isJumping +0x08 .. isPhysicsEnabled +0x18),
    // the normalised floats, and a unit quaternion. Random memory very rarely
    // satisfies all three.
    return bools_ok(b) && floats_ok(b) && quat_ok(b);
}

void set_status(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(g_status, sizeof(g_status) - 1, fmt, ap);
    va_end(ap);
}

const char* base_name(game::racer_state::Base b) {
    using B = game::racer_state::Base;
    switch (b) {
    case B::Racer:  return "racer";
    case B::Entity: return "entity";
    case B::PA:     return "pA";
    case B::PB:     return "pB";
    case B::PD:     return "pD";
    case B::P20:    return "p20";
    case B::P38:    return "p38";
    case B::P40:    return "p40";
    case B::P50:    return "p50";
    }
    return "?";
}

// The objects worth searching, in the order they are tried: the racer and its
// entity, then every sub-object slot the 2026-11-20 Race::Update walk touches.
// Anything that does not resolve is skipped; an offset left at 0 on some future
// build is not probed at all.
int collect_bases(uintptr_t racer, uintptr_t entity,
                  uintptr_t* out, game::racer_state::Base* out_kind) {
    using B = game::racer_state::Base;
    int n = 0;
    auto add = [&](uintptr_t p, B kind) {
        if (p >= 0x10000 && n < kMaxBases) { out[n] = p; out_kind[n] = kind; ++n; }
    };
    add(entity, B::Entity);
    add(racer,  B::Racer);

    // The racer's sub-object pointers, read defensively: on a build where these
    // offsets have shifted, a bad read just drops that base from the search.
    struct { uintptr_t off; B kind; } subs[] = {
        { offsets::RACER_PA,         B::PA  },
        { offsets::RACER_PB,         B::PB  },
        { offsets::RACER_PD,         B::PD  },
        { offsets::RACER_P20,        B::P20 },
        { offsets::RACER_P38,        B::P38 },
        { offsets::RACER_P40,        B::P40 },
        { offsets::RACER_CAR,        B::P50 },
    };
    for (auto& s : subs) {
        if (!s.off) continue;
        uintptr_t p = 0;
        if (safe_read(racer + s.off, &p, sizeof(p))) add(p, s.kind);
    }
    return n;
}

// Scans one object for an embedded RacerState, then for a pointer to one.
bool probe_object(uintptr_t obj, game::racer_state::Base kind) {
    uint8_t block[kDirectSpan + kProbeBytes];
    size_t  have = 0;
    for (size_t want = sizeof(block); want >= kProbeBytes; want /= 2) {
        if (safe_read(obj, block, want)) { have = want; break; }
    }

    if (have >= kProbeBytes) {
        for (uintptr_t off = 0; off + kProbeBytes <= have; off += 4) {
            if (!fingerprint_buf(block + off)) continue;
            game::racer_state::mode         = game::racer_state::Mode::Direct;
            game::racer_state::base         = kind;
            game::racer_state::found_offset = off;
            return true;
        }
    }

    // One level of indirection: any pointer field could own the state.
    for (uintptr_t off = 0; off < kPointerSpan; off += 8) {
        uintptr_t p = 0;
        if (!safe_read(obj + off, &p, sizeof(p))) continue;
        if (p < 0x10000 || (p & 7)) continue;

        uint8_t buf[kProbeBytes];
        if (!safe_read(p, buf, sizeof(buf))) continue;
        if (!fingerprint_buf(buf)) continue;

        game::racer_state::mode         = game::racer_state::Mode::Indirect;
        game::racer_state::base         = kind;
        game::racer_state::found_offset = off;
        return true;
    }
    return false;
}

uintptr_t apply_location(uintptr_t racer, uintptr_t entity) {
    using M = game::racer_state::Mode;
    if (game::racer_state::mode != M::Direct && game::racer_state::mode != M::Indirect)
        return 0;

    uintptr_t bases[kMaxBases];
    game::racer_state::Base kinds[kMaxBases];
    int n = collect_bases(racer, entity, bases, kinds);

    uintptr_t obj = 0;
    for (int i = 0; i < n; i++)
        if (kinds[i] == game::racer_state::base) { obj = bases[i]; break; }
    if (!obj) return 0;

    uintptr_t addr = obj + game::racer_state::found_offset;
    if (game::racer_state::mode == M::Direct) return addr;

    uintptr_t p = 0;
    return safe_read(addr, &p, sizeof(p)) ? p : 0;
}

} // namespace

bool game::racer_state::fingerprint(uintptr_t addr) {
    uint8_t buf[kProbeBytes];
    if (!safe_read(addr, buf, sizeof(buf))) return false;
    return fingerprint_buf(buf);
}

uintptr_t game::racer_state::resolve(uintptr_t racer, uintptr_t entity) {
    if (!racer || !entity) return 0;
    g_last_racer  = racer;
    g_last_entity = entity;

    // Cached hit: still cheap to re-verify, and it catches the struct moving.
    // A miss here is normal, not exceptional - the location is per-racer, and
    // racer 2 will not hold its state at the offset racer 1 did if they are
    // different object types - so this does not log per frame.
    static ULONGLONG s_last_hit = 0;
    if (mode != Mode::Unknown && mode != Mode::NotFound) {
        uintptr_t addr = apply_location(racer, entity);
        if (addr && fingerprint(addr)) {
            s_last_hit = GetTickCount64();
            return addr;
        }
        // A miss on one racer does not invalidate the location: racers are not all
        // the same kind of object, and only some carry a populated state. Discard
        // the location only once it has failed for every racer for a while -
        // otherwise one AI racer forces a full re-probe twice a second forever.
        if (GetTickCount64() - s_last_hit < 3000) return 0;
    }

    // The serialiser hook's pointer is deliberately NOT used here: its caller
    // chain is the raw_observations recorder, so what it captures is a copy in
    // a recording vector (see racer_state.h). It would fingerprint perfectly
    // and then silently misdirect every write.

    // Re-probing every frame while nothing matches would be a per-frame full scan.
    static ULONGLONG s_next_probe = 0;
    ULONGLONG now = GetTickCount64();
    if (mode == Mode::NotFound && now < s_next_probe) return 0;
    s_next_probe = now + 2000;

    uintptr_t bases[kMaxBases];
    Base      kinds[kMaxBases];
    int       n = collect_bases(racer, entity, bases, kinds);

    // A candidate has to move before it is believed. Every false positive so far
    // has been static data that merely looked right - blank memory with a unit
    // vector in it - and a driving car's position changes every frame, so this is
    // the one test that noise cannot pass.
    if (s_pending_addr) {
        if (GetTickCount64() - s_pending_tick >= 250) {
            uint8_t b[kProbeBytes];
            bool ok = safe_read(s_pending_addr, b, sizeof(b)) && fingerprint_buf(b);
            float px = ok ? f_at(b, offsets::RS_POSITION + 0) : 0.0f;
            float py = ok ? f_at(b, offsets::RS_POSITION + 4) : 0.0f;
            float pz = ok ? f_at(b, offsets::RS_POSITION + 8) : 0.0f;
            bool moved = ok && (px != s_pending_pos[0] ||
                                py != s_pending_pos[1] ||
                                pz != s_pending_pos[2]);
            if (moved) {
                mode         = s_pending_mode;
                base         = s_pending_base;
                found_offset = s_pending_off;
                logger::write("[state] RacerState CONFIRMED (it moved): %s+0x%llx -> %p\n",
                              base_name(base), (unsigned long long)found_offset,
                              reinterpret_cast<void*>(s_pending_addr));
                logger::write("[state]   pos %.2f %.2f %.2f -> %.2f %.2f %.2f\n",
                              s_pending_pos[0], s_pending_pos[1], s_pending_pos[2], px, py, pz);
                set_status("%s+0x%llx (confirmed)", base_name(base),
                           (unsigned long long)found_offset);
                s_pending_addr = 0;
                return apply_location(racer, entity);
            }
            logger::write("[state] candidate %p at %s+0x%llx did not move - rejected\n",
                          reinterpret_cast<void*>(s_pending_addr), base_name(s_pending_base),
                          (unsigned long long)s_pending_off);
            s_pending_addr = 0;
        } else {
            return 0;   // still waiting out the settle time
        }
    }

    // A probe hit is only a candidate. Stash it, let the car drive for a moment,
    // and confirm above; nothing is written or reported as found until then.
    for (int i = 0; i < n; i++) {
        Mode saved_mode = mode;
        Base saved_base = base;
        uintptr_t saved_off = found_offset;

        if (!probe_object(bases[i], kinds[i])) continue;

        uintptr_t addr = apply_location(racer, entity);
        s_pending_mode = mode;
        s_pending_base = base;
        s_pending_off  = found_offset;
        s_pending_addr = addr;
        s_pending_tick = GetTickCount64();

        // probe_object writes straight into the accepted location; put it back
        // until the candidate has proved itself.
        mode = saved_mode; base = saved_base; found_offset = saved_off;

        uint8_t b[kProbeBytes];
        if (addr && safe_read(addr, b, sizeof(b))) {
            s_pending_pos[0] = f_at(b, offsets::RS_POSITION + 0);
            s_pending_pos[1] = f_at(b, offsets::RS_POSITION + 4);
            s_pending_pos[2] = f_at(b, offsets::RS_POSITION + 8);
            logger::write("[state] candidate at %s+0x%llx -> %p  pos=%.2f %.2f %.2f "
                          "nitro=%.3f throttle=%.3f - waiting to see it move\n",
                          base_name(s_pending_base), (unsigned long long)s_pending_off,
                          reinterpret_cast<void*>(addr),
                          s_pending_pos[0], s_pending_pos[1], s_pending_pos[2],
                          f_at(b, offsets::RS_NITRO_NORM),
                          f_at(b, offsets::RS_INPUT_THROTTLE));
            set_status("candidate %s+0x%llx, verifying", base_name(s_pending_base),
                       (unsigned long long)s_pending_off);
        } else {
            s_pending_addr = 0;
        }
        return 0;
    }

    if (mode != Mode::NotFound) {
        mode = Mode::NotFound;
        set_status("not found on any of %d bases", n);
        static bool s_said_missing = false;
        if (!s_said_missing) {
            s_said_missing = true;
            logger::write("[state] no RacerState fingerprint on any of %d bases "
                          "(racer %p entity %p)\n",
                          n, reinterpret_cast<void*>(racer), reinterpret_cast<void*>(entity));
        }
    }
    return 0;
}

const char* game::racer_state::status_text() {
    return g_status;
}

// ---- deep search ----

namespace {

constexpr size_t kSweepChunk = 256 * 1024;
constexpr int    kMaxHits    = 32;

struct DeepArgs { uintptr_t racer, entity; };
DeepArgs g_deep{};
HANDLE   g_deep_thread = nullptr;
volatile LONG g_deep_stop = 0;

bool writable(const MEMORY_BASIC_INFORMATION& mbi) {
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    DWORD p = mbi.Protect & 0xFF;
    return p == PAGE_READWRITE || p == PAGE_WRITECOPY ||
           p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
}

DWORD WINAPI deep_thread(LPVOID) {
    std::vector<uint8_t> buf(kSweepChunk);
    uintptr_t hits[kMaxHits];
    int    hit_count   = 0;
    uint64_t bools_hits = 0, floats_hits = 0;   // how far candidates get
    uint64_t scanned    = 0;

    logger::write("[state] deep search started\n");

    for (uintptr_t addr = 0x10000; addr < 0x7FFFFFFEFFFFULL; ) {
        if (g_deep_stop) break;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<void*>(addr), &mbi, sizeof(mbi))) break;
        uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= addr) break;
        if (!writable(mbi)) { addr = next; continue; }

        for (uintptr_t p = addr; p < next; ) {
            if (g_deep_stop) break;
            size_t want = static_cast<size_t>(next - p);
            if (want > kSweepChunk) want = kSweepChunk;
            if (want < kProbeBytes) break;
            if (!safe_read(p, buf.data(), want)) { p += want; continue; }

            for (size_t off = 0; off + kProbeBytes <= want; off += 4) {
                const uint8_t* b = buf.data() + off;
                if (!bools_ok(b)) continue;
                ++bools_hits;
                if (!floats_ok(b)) continue;
                ++floats_hits;
                if (!quat_ok(b)) continue;
                if (hit_count < kMaxHits) hits[hit_count++] = p + off;
            }
            scanned += want;
            p += want;
        }
        addr = next;
    }

    logger::write("[state] deep search swept %llu MB: %llu passed the bools, "
                  "%llu also passed the floats, %d passed everything\n",
                  (unsigned long long)(scanned / (1024 * 1024)),
                  (unsigned long long)bools_hits, (unsigned long long)floats_hits, hit_count);

    if (hit_count == 0) {
        // Nothing matched, so the question is which test is wrong rather than
        // where to look. The counters above say which one to loosen.
        set_status("deep search found nothing (bools %llu, +floats %llu)",
                   (unsigned long long)bools_hits, (unsigned long long)floats_hits);
        game::racer_state::deep_running = false;
        return 0;
    }

    for (int i = 0; i < hit_count; i++)
        logger::write("[state]   candidate %d: %p\n", i, reinterpret_cast<void*>(hits[i]));

    // Second sweep: who points at these? A holder inside the racer or one of its
    // sub-objects is the path we were looking for in the first place.
    int holders = 0;
    for (uintptr_t addr = 0x10000; addr < 0x7FFFFFFEFFFFULL && holders < 64; ) {
        if (g_deep_stop) break;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<void*>(addr), &mbi, sizeof(mbi))) break;
        uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= addr) break;
        if (!writable(mbi)) { addr = next; continue; }

        for (uintptr_t p = addr; p < next && holders < 64; ) {
            if (g_deep_stop) break;
            size_t want = static_cast<size_t>(next - p);
            if (want > kSweepChunk) want = kSweepChunk;
            if (want < 8) break;
            if (!safe_read(p, buf.data(), want)) { p += want; continue; }

            for (size_t off = 0; off + 8 <= want; off += 8) {
                uintptr_t v;
                memcpy(&v, buf.data() + off, 8);
                for (int i = 0; i < hit_count; i++) {
                    if (v != hits[i]) continue;
                    uintptr_t at = p + off;
                    // Relate the holder back to the objects we can reach at runtime.
                    const char* rel = "";
                    long long   delta = 0;
                    if (at >= g_deep.racer && at < g_deep.racer + 0x2000) {
                        rel = "racer"; delta = (long long)(at - g_deep.racer);
                    } else if (at >= g_deep.entity && at < g_deep.entity + 0x2000) {
                        rel = "entity"; delta = (long long)(at - g_deep.entity);
                    }
                    if (rel[0])
                        logger::write("[state]   candidate %d held at %p  = %s+0x%llx  <== PATH\n",
                                      i, reinterpret_cast<void*>(at), rel, (unsigned long long)delta);
                    else
                        logger::write("[state]   candidate %d held at %p\n",
                                      i, reinterpret_cast<void*>(at));
                    ++holders;
                }
            }
            p += want;
        }
        addr = next;
    }

    set_status("deep search: %d candidates, %d holders - see the log", hit_count, holders);
    logger::write("[state] deep search done: %d candidates, %d holders\n", hit_count, holders);
    game::racer_state::deep_running = false;
    return 0;
}

} // namespace

// ---- serialiser hook ----

namespace game::racer_state {

uintptr_t serialiser_last_state = 0;
long      serialiser_calls      = 0;
bool      serialiser_on_stack   = false;
bool      serialiser_hooked     = false;

} // namespace game::racer_state

namespace {

using StateSerialise_t = void*(*)(void*, void*, void*);
StateSerialise_t o_state_serialise = nullptr;

// True when p lies on the stack of the thread we are running on. A RacerState
// built there is a wire buffer with a lifetime of one call - worth knowing,
// because writing into it would change what the server is told and nothing else.
bool on_current_stack(uintptr_t p) {
    ULONG_PTR low = 0, high = 0;
    GetCurrentThreadStackLimits(&low, &high);
    return p >= low && p < high;
}

void* hk_state_serialise(void* a1, void* a2, void* a3) {
    hookguard::Scope guard;

    uintptr_t state = reinterpret_cast<uintptr_t>(a3);
    game::racer_state::serialiser_last_state = state;
    game::racer_state::serialiser_on_stack   = on_current_stack(state);
    ++game::racer_state::serialiser_calls;

    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        logger::write("[state] serialiser fired: state=%p  %s\n",
                      a3, game::racer_state::serialiser_on_stack
                              ? "ON THIS THREAD'S STACK (transient wire buffer)"
                              : "not on the stack (a real object)");

        // Dump it so the RS_* offsets can be checked against real values rather
        // than against a fingerprint that turned out to match empty pages.
        uint8_t buf[kProbeBytes];
        if (safe_read(state, buf, sizeof(buf))) {
            for (size_t row = 0; row < sizeof(buf); row += 16) {
                logger::write("[state]   +%02x  %02x %02x %02x %02x %02x %02x %02x %02x "
                              "%02x %02x %02x %02x %02x %02x %02x %02x\n",
                              (unsigned)row,
                              buf[row+0],  buf[row+1],  buf[row+2],  buf[row+3],
                              buf[row+4],  buf[row+5],  buf[row+6],  buf[row+7],
                              buf[row+8],  buf[row+9],  buf[row+10], buf[row+11],
                              buf[row+12], buf[row+13], buf[row+14], buf[row+15]);
            }
            float pos[3], nitro, thr, str;
            memcpy(pos,   buf + offsets::RS_POSITION,       sizeof(pos));
            memcpy(&nitro, buf + offsets::RS_NITRO_NORM,     4);
            memcpy(&thr,   buf + offsets::RS_INPUT_THROTTLE, 4);
            memcpy(&str,   buf + offsets::RS_INPUT_STEERING, 4);
            logger::write("[state]   decoded: pos=%.2f %.2f %.2f  nitro=%.3f "
                          "throttle=%.3f steering=%.3f  isInvulnerable=%u\n",
                          pos[0], pos[1], pos[2], nitro, thr, str,
                          buf[offsets::RS_IS_INVULNERABLE]);
        } else {
            logger::write("[state]   could not read the struct back\n");
        }
    }

    return o_state_serialise(a1, a2, a3);
}

} // namespace

void game::racer_state::install_serialiser_hook(uintptr_t base) {
    if constexpr (offsets::RACER_STATE_SERIALISER_RVA == 0) return;

    uintptr_t target = base + offsets::RACER_STATE_SERIALISER_RVA;
    if (!mem::is_executable_address(base, target)) {
        logger::write("[state] serialiser target %p is not executable - not hooking\n",
                      reinterpret_cast<void*>(target));
        return;
    }

    MH_STATUS s = MH_CreateHook(reinterpret_cast<void*>(target),
                                reinterpret_cast<void*>(hk_state_serialise),
                                reinterpret_cast<void**>(&o_state_serialise));
    logger::write("[state] MH_CreateHook serialiser=%d at %p\n",
                  s, reinterpret_cast<void*>(target));
    serialiser_hooked = (s == MH_OK);
}

void game::racer_state::deep_search(uintptr_t racer, uintptr_t entity) {
    if (deep_running) return;
    // Shutdown is in progress (or already attempted): refuse so no sweep can
    // be spawned after cancel_deep_search has joined the last one.
    if (InterlockedCompareExchange(&g_deep_stop, 0, 0)) {
        set_status("shutdown in progress - deep search not started");
        return;
    }
    if (!racer)  racer  = g_last_racer;
    if (!entity) entity = g_last_entity;
    if (!racer || !entity) {
        set_status("deep search needs a live racer - start it during a race");
        return;
    }

    // Handle of an earlier, finished sweep: take it atomically so a concurrent
    // cancel_deep_search cannot close the same handle.
    HANDLE old = InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(&g_deep_thread), nullptr);
    if (old) CloseHandle(old);

    g_deep = { racer, entity };
    deep_running = true;
    set_status("deep search running...");
    HANDLE t = CreateThread(nullptr, 0, deep_thread, nullptr, 0, nullptr);
    if (!t) {
        deep_running = false;
        set_status("deep search: CreateThread failed (%lu)", GetLastError());
        return;
    }
    g_deep_thread = t;
}

void game::racer_state::cancel_deep_search() {
    // Sticky for the same reason deep_search checks it: once shutdown has
    // begun, nothing here may be started again.
    InterlockedExchange(&g_deep_stop, 1);
    HANDLE t = InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(&g_deep_thread), nullptr);
    if (!t) return;
    // The sweep checks the stop flag per 256 KB chunk, so it exits within
    // moments even from the middle of a multi-gigabyte walk.
    if (WaitForSingleObject(t, 10000) == WAIT_TIMEOUT)
        logger::write("[state] WARNING: deep search did not stop within 10s\n");
    CloseHandle(t);
    deep_running = false;
}
