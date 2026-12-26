#include "race.h"
#include "racer_state.h"
#include "build_guard.h"
#include "../offsets.h"
#include "../utils/memory.h"
#include "../utils/log.h"
#include "../utils/hookguard.h"
#include "../features/features.h"
#include <MinHook.h>
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace game {

RacerSnapshot g_racers[MAX_RACERS]{};
int           g_racer_count = 0;
void*         g_race        = nullptr;
const char*   g_hook_status = "not installed yet";
bool          g_hooks_live  = false;

} // namespace game

using RaceUpdate_t = void*(*)(void*, void*, void*);
using RaceSetup_t  = void*(*)(void*, void*);

static RaceUpdate_t o_race_update = nullptr;
static RaceSetup_t  o_race_setup  = nullptr;
static uintptr_t    s_base        = 0;

static bool is_valid_ptr(const void* p) {
    uintptr_t a = reinterpret_cast<uintptr_t>(p);
    return a >= 0x10000ULL && a <= 0x7FFFFFFFFFFFULL && (a & 0x3) == 0;
}

// Setter/getter for XOR-encrypted floats used by the anti-tamper system.
// The setter stores new_value XOR'd with an address-dependent salt into 3
// redundant slots; the getter decrypts, fires the tamper handler if the slots
// diverge, and returns the float via XMM0. Addresses live in offsets.h.
using SetEncFloat_t = int32_t(*)(int32_t*, int32_t*);
using GetEncFloat_t = float(*)(int32_t*);

// Keeps pD+PD_CHARGE_ENC (encrypted nitro charge) at the config maximum each frame.
// Mirrors the on-activation refill in sub_1446c52d0: resets the two charge
// counters, follows the pD+PD_CONFIG_CHAIN vtable chain to read the config max,
// writes it back via the setter, copies the per-segment config maxes into the
// per-segment charges, and zeroes PD_SEG_ZERO — so depletion never persists.
static void nitro_refill(void* pD) {
    const uintptr_t pd = reinterpret_cast<uintptr_t>(pD);

    static bool s_logged = false;
    bool log = !s_logged;
    if (log) s_logged = true;

    // Every hop below goes through mem::safe_read: pD is read from the racer
    // each frame and any of these pages can be recycled mid-race, and a raw
    // dereference would fault the game thread rather than fail the refill.
    uint32_t guard = 0;
    if (!mem::safe_read(pd + offsets::PD_GUARD, &guard, sizeof(guard))) return;
    if (log) logger::write("[nitro] pD=%p  guard=%08x\n", pD, guard);
    if (guard == 0) return;

    // Reset the charge counters to 0 (= fresh), exactly as the activation refill
    // does: sub_1446c52d0 zeroes both via vt[1](this, &0), and the per-frame
    // update (sub_1446c1fd0) depletes PD_SUBOBJ_A through its vt[5] — which can
    // never get anywhere while the counter is snapped back every frame.
    {
        using ResetFn = void*(*)(void*, int64_t*);
        int64_t zero = 0;
        for (uintptr_t off : { offsets::PD_SUBOBJ_A, offsets::PD_SUBOBJ_B }) {
            const uintptr_t obj = pd + off;
            uintptr_t vt = 0, fn = 0;
            if (!mem::safe_read(obj, &vt, sizeof(vt)) ||
                !mem::safe_read(vt + 8, &fn, sizeof(fn)) ||
                !mem::is_executable_address(s_base, fn))
                continue;
            if (log) logger::write("[nitro] pD+0x%llx vt=%p fn=%p (in-module)\n",
                                   (unsigned long long)off, (void*)vt, (void*)fn);
            reinterpret_cast<ResetFn>(fn)(reinterpret_cast<void*>(obj), &zero);
        }
    }

    uintptr_t rdx2 = 0;
    if (!mem::safe_read(pd + offsets::PD_CONFIG_CHAIN, &rdx2, sizeof(rdx2)) ||
        !is_valid_ptr(reinterpret_cast<void*>(rdx2)))
        return;
    if (log) logger::write("[nitro] config chain=%p\n", (void*)rdx2);

    uintptr_t ptr_at_8 = 0;
    if (!mem::safe_read(rdx2 + 8, &ptr_at_8, sizeof(ptr_at_8)) ||
        !is_valid_ptr(reinterpret_cast<void*>(ptr_at_8)))
        return;

    int32_t disp = 0;
    if (!mem::safe_read(ptr_at_8 + 0x1c, &disp, sizeof(disp))) return;
    const uintptr_t rcx3 = rdx2 + 8 + static_cast<intptr_t>(disp);
    if (!is_valid_ptr(reinterpret_cast<void*>(rcx3))) return;
    if (log) logger::write("[nitro] disp=%d  cfg=%p\n", disp, (void*)rcx3);

    uintptr_t vtbl = 0, fn = 0;
    if (!mem::safe_read(rcx3, &vtbl, sizeof(vtbl)) ||
        !mem::safe_read(vtbl + offsets::PD_CONFIG_VT_SLOT, &fn, sizeof(fn)) ||
        !mem::is_executable_address(s_base, fn))
        return;

    using VtFn = void*(*)(void*);
    void* rax4 = reinterpret_cast<VtFn>(fn)(reinterpret_cast<void*>(rcx3));
    if (log) logger::write("[nitro] vt[0x%llx]() = %p\n",
                           (unsigned long long)offsets::PD_CONFIG_VT_SLOT, rax4);
    if (!is_valid_ptr(rax4)) return;

    // Prove the encrypted slot block is mapped before handing it to the
    // getter; the accessor dereferences the slots directly.
    uint8_t slots[12];
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(rax4) + offsets::PD_CONFIG_MAX_ENC,
                        slots, sizeof(slots)))
        return;

    auto get_float = reinterpret_cast<GetEncFloat_t>(s_base + offsets::GET_ENC_FLOAT_RVA);
    float max_f = get_float(reinterpret_cast<int32_t*>(
        static_cast<uint8_t*>(rax4) + offsets::PD_CONFIG_MAX_ENC));
    if (log) logger::write("[nitro] config max=%.3f\n", max_f);
    if (!(max_f > 0.0f) || max_f > 1e6f) return;

    if (!mem::safe_read(pd + offsets::PD_CHARGE_ENC, slots, sizeof(slots))) return;
    int32_t max_bits; memcpy(&max_bits, &max_f, 4);
    auto set_float = reinterpret_cast<SetEncFloat_t>(s_base + offsets::SET_ENC_FLOAT_RVA);
    set_float(reinterpret_cast<int32_t*>(pd + offsets::PD_CHARGE_ENC), &max_bits);
    if (log) logger::write("[nitro] setter called ok\n");

    // Mirror the activation refill: copy per-segment config maxes into
    // per-segment current charges. Uses the second encrypted system
    // (GET_ENC_INT / SET_ENC_INT) on the offsets decoded from sub_1446c52d0.
    using GetEncInt_t = int32_t(*)(int32_t*);
    using SetEncInt_t = int32_t(*)(int32_t*, int32_t*);
    auto get2 = reinterpret_cast<GetEncInt_t>(s_base + offsets::GET_ENC_INT_RVA);
    auto set2 = reinterpret_cast<SetEncInt_t>(s_base + offsets::SET_ENC_INT_RVA);
    for (auto& p : offsets::PD_INT_PAIRS) {
        if (!mem::safe_read(pd + p.src, slots, sizeof(slots))) continue;
        if (!mem::safe_read(pd + p.dst, slots, sizeof(slots))) continue;
        int32_t v = get2(reinterpret_cast<int32_t*>(pd + p.src));
        set2(reinterpret_cast<int32_t*>(pd + p.dst), &v);
    }
    if (!mem::safe_read(pd + offsets::PD_SEG_ZERO, slots, sizeof(slots))) return;
    int32_t zero2 = 0;
    set2(reinterpret_cast<int32_t*>(pd + offsets::PD_SEG_ZERO), &zero2);
    if (log) logger::write("[nitro] seg triples written\n");
}

// Walks the same chain Race::Update uses to sum nitro for the HUD.
// Writes max_per_segment to each plain (unencrypted) float in the segment array.
static void nitro_segments_refill(void* race, void* ent) {
    static bool s_done = false;
    bool log = !s_done;

    // Abandon the walk, recording why — but only on the first pass.
    auto bail = [&](const char* why) {
        if (log) { s_done = true; logger::write("[seg] bail %s\n", why); }
    };

    const uintptr_t ent_addr = reinterpret_cast<uintptr_t>(ent);
    uintptr_t vt_ent = 0, fn15 = 0;
    if (!mem::safe_read(ent_addr, &vt_ent, sizeof(vt_ent)) ||
        !mem::safe_read(vt_ent + 15 * 8, &fn15, sizeof(fn15)) ||
        !mem::is_executable_address(s_base, fn15)) { bail("vt_ent"); return; }
    if (log) logger::write("[seg] vt_ent=%p\n", (void*)vt_ent);

    using Vt15 = void*(*)(void*);
    void* rax31 = reinterpret_cast<Vt15>(fn15)(ent);
    if (log) logger::write("[seg] seg_holder=%p valid=%d\n", rax31, (int)is_valid_ptr(rax31));
    if (!is_valid_ptr(rax31)) { bail("seg_holder"); return; }
    auto* rax31b = static_cast<uint8_t*>(rax31);
    const uintptr_t holder = reinterpret_cast<uintptr_t>(rax31b);

    int32_t seg_count = 0;
    int64_t var78 = 0;
    if (!mem::safe_read(holder + 8, &seg_count, sizeof(seg_count)) ||
        !mem::safe_read(holder, &var78, sizeof(var78))) { bail("holder read"); return; }
    if (log) logger::write("[seg] seg_count=%d\n", seg_count);
    if (seg_count <= 0 || seg_count > 16) { bail("seg_count"); return; }

    void* rcx19 = nullptr;
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(race) + offsets::RACE_SEG_SOURCE,
                        &rcx19, sizeof(rcx19)) || !is_valid_ptr(rcx19)) { bail("seg_source"); return; }

    uintptr_t vt19 = 0, fn19 = 0;
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(rcx19), &vt19, sizeof(vt19)) ||
        !mem::safe_read(vt19 + 19 * 8, &fn19, sizeof(fn19)) ||
        !mem::is_executable_address(s_base, fn19)) { bail("seg_source vtable"); return; }

    using Vt19 = void*(*)(void*, int64_t*);
    void* rax32 = reinterpret_cast<Vt19>(fn19)(rcx19, &var78);
    if (!is_valid_ptr(rax32)) { bail("seg_owner"); return; }

    uint8_t* seg_base = nullptr;
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(rax32) + 0x90, &seg_base, sizeof(seg_base)) ||
        !is_valid_ptr(seg_base)) { bail("seg_base"); return; }

    // sub_1444d2720 writes its result into *arg2 and returns arg2
    using MaxFn = int32_t*(*)(void*, int32_t*);
    int32_t tmp = 0;
    reinterpret_cast<MaxFn>(s_base + offsets::NITRO_MAX_TOTAL_RVA)(rax32, &tmp);
    float max_total; memcpy(&max_total, &tmp, 4);
    if (log) logger::write("[seg] max_total=%.3f  segs=%d\n", max_total, seg_count);
    if (max_total <= 0.0f || max_total > 1e6f) { bail("max_total"); return; }

    if (log) s_done = true;

    float max_per_seg = max_total / static_cast<float>(seg_count);
    for (int i = 0; i < seg_count; i++) {
        float* dst = reinterpret_cast<float*>(seg_base + 0xd0 + i * 0xd8);
        float old = 0.0f;
        if (!mem::safe_read(reinterpret_cast<uintptr_t>(dst), &old, sizeof(old))) break;
        *dst = max_per_seg;
    }

    // Zero partial-fill fraction so the last segment does not show as partially draining
    float frac = 0.0f;
    if (mem::safe_read(holder + 16, &frac, sizeof(frac)))
        *reinterpret_cast<float*>(rax31b + 16) = 0.0f;
}

// The refill path calls four game functions through hardcoded RVAs. After a game
// update those are the first things to go stale, and calling the wrong address
// with this signature corrupts an encrypted field or faults outright.
constexpr bool kNitroOffsetsKnown =
    offsets::GET_ENC_FLOAT_RVA != 0 && offsets::SET_ENC_FLOAT_RVA != 0 &&
    offsets::GET_ENC_INT_RVA   != 0 && offsets::SET_ENC_INT_RVA   != 0 &&
    offsets::NITRO_MAX_TOTAL_RVA != 0;

// Infinite nitro for one racer. The 2026-11-20 discharge cycle lives entirely in
// pD — the per-frame charge update depletes the +0x50 counter and the activation
// refill snaps everything back — so mirroring the activation refill every frame
// holds the charge at max. The old 2026-07-23 pB timer zeroing is gone: those
// PB_* fields were never re-derived for this build, and nothing writes offsets
// it cannot verify.
static void nitro_hold_full(void* race, void* racer, void* ent) {
    if constexpr (!kNitroOffsetsKnown) {
        static bool s_warned = false;
        if (!s_warned) {
            s_warned = true;
            logger::write("[nitro] encrypted-value RVAs are unresolved for this build - "
                          "refusing to call them\n");
        }
        return;
    }

    auto* rb = static_cast<uint8_t*>(racer);
    const uintptr_t rb_addr = reinterpret_cast<uintptr_t>(rb);

    void* pD = nullptr;
    if (mem::safe_read(rb_addr + offsets::RACER_PD, &pD, sizeof(pD)) && is_valid_ptr(pD))
        nitro_refill(pD);
    nitro_segments_refill(race, ent);
}

static void* hk_race_update(void* a1, void* a2, void* a3) {
    hookguard::Scope guard;

    // First-call marker. Its absence in the log is the difference between "the
    // hook is not firing" and "the feature ran but did nothing", which is
    // otherwise impossible to tell apart after the fact.
    static bool s_first = true;
    if (s_first) {
        s_first = false;
        logger::write("[race] Race::Update hook FIRED: race=%p delta_ptr=%p\n", a1, a2);
    }

    // Speed hack: arg2 points at the frame's integer tick delta (see
    // features::speedhack::scale_delta). Scaling it before the original runs
    // advances the whole simulation faster; the caller owns that value, so put the
    // real one back before returning.
    int64_t saved_dt = 0;
    bool    scaled   = false;
    if (is_valid_ptr(a2)) {
        auto* dt = static_cast<int64_t*>(a2);
        int64_t scaled_dt = features::speedhack::scale_delta(*dt);
        if (scaled_dt != *dt) {
            saved_dt = *dt;
            *dt      = scaled_dt;
            scaled   = true;
        }
    }

    void* result = o_race_update(a1, a2, a3);

    if (scaled) *static_cast<int64_t*>(a2) = saved_dt;

    if (!is_valid_ptr(a1)) { game::g_racer_count = 0; return result; }

    auto* race = static_cast<uint8_t*>(a1);
    const uintptr_t race_addr = reinterpret_cast<uintptr_t>(race);
    void* vec_begin_v = nullptr;
    void* vec_end_v   = nullptr;
    if (!mem::safe_read(race_addr + offsets::RACE_RACER_VEC_BEGIN, &vec_begin_v, sizeof(vec_begin_v)) ||
        !mem::safe_read(race_addr + offsets::RACE_RACER_VEC_END,   &vec_end_v,   sizeof(vec_end_v))) {
        game::g_racer_count = 0;
        return result;
    }
    auto** vec_begin = static_cast<void**>(vec_begin_v);
    auto** vec_end   = static_cast<void**>(vec_end_v);

    // A half-constructed or torn-down race can leave these null, unordered, or
    // absurdly far apart; refusing to walk the vector then avoids a hard crash.
    if (!is_valid_ptr(vec_begin) || !is_valid_ptr(vec_end) || vec_end < vec_begin ||
        static_cast<size_t>(vec_end - vec_begin) > 64) {
        game::g_racer_count = 0;
        return result;
    }

    // Snapshots are read by the render thread; stale entries must not stay valid.
    for (auto& snap : game::g_racers) snap.valid = false;

    int idx = 0;
    for (auto** it = vec_begin; it != vec_end && idx < game::MAX_RACERS; ++it, ++idx) {
        void* racer = nullptr;
        if (!mem::safe_read(reinterpret_cast<uintptr_t>(it), &racer, sizeof(racer))) continue;
        if (!is_valid_ptr(racer)) continue;
        auto* rb = static_cast<uint8_t*>(racer);
        const uintptr_t rb_addr = reinterpret_cast<uintptr_t>(rb);

        void* ent = nullptr;
        if (!mem::safe_read(rb_addr + offsets::RACER_ENTITY, &ent, sizeof(ent))) continue;
        if (!is_valid_ptr(ent)) continue;

        // The entity is a polymorphic car object, not a RacerState — it has a
        // vtable where RacerState keeps a float. Ask for the real one.
        uintptr_t state = game::racer_state::resolve(reinterpret_cast<uintptr_t>(racer),
                                                     reinterpret_cast<uintptr_t>(ent));
        if (!state) continue;
        auto* eb = reinterpret_cast<uint8_t*>(state);

        // ESP / telemetry snapshot
        game::RacerSnapshot& snap = game::g_racers[idx];
        memcpy(&snap.pos,         eb + offsets::RS_POSITION,       sizeof(Vec3));
        memcpy(&snap.velocity,    eb + offsets::RS_VELOCITY,       sizeof(Vec3));
        memcpy(&snap.angVelocity, eb + offsets::RS_ANG_VELOCITY,   sizeof(Vec3));
        memcpy(&snap.nitroNorm,   eb + offsets::RS_NITRO_NORM,     sizeof(float));
        memcpy(&snap.throttle,    eb + offsets::RS_INPUT_THROTTLE, sizeof(float));
        memcpy(&snap.steering,    eb + offsets::RS_INPUT_STEERING, sizeof(float));
        snap.nitroActive = false;
        snap.isLocal     = false;
        snap.valid       = true;

        void* pB = nullptr;
        if (mem::safe_read(rb_addr + offsets::RACER_PB, &pB, sizeof(pB)) && is_valid_ptr(pB)) {
            uint8_t active = 0;
            if (mem::safe_read(reinterpret_cast<uintptr_t>(pB) + offsets::PB_NITRO_ACTIVE,
                               &active, sizeof(active)))
                snap.nitroActive = active != 0;
        }

        void* pA = nullptr;
        if (!mem::safe_read(rb_addr + offsets::RACER_PA, &pA, sizeof(pA)) || !is_valid_ptr(pA))
            continue;
        uint32_t pidx = 0;
        if (!mem::safe_read(reinterpret_cast<uintptr_t>(pA) + offsets::PA_PLAYER_IDX,
                            &pidx, sizeof(pidx)))
            continue;
        snap.isLocal = (pidx == offsets::PA_PLAYER_IDX_LOCAL);

        // Local-player detection: pA+PA_PLAYER_IDX == 3 on the local player.
        // Each slot logs once — this is the live confirmation of the PA pin,
        // and a per-frame version would flood the log if the value never matches.
        static bool s_logged_idx[game::MAX_RACERS] = {};
        if (!s_logged_idx[idx]) {
            s_logged_idx[idx] = true;
            logger::write("[race] racer[%d] pA=%p pidx=%u%s\n", idx, pA, pidx,
                          snap.isLocal ? "  <== LOCAL" : "");
        }

        if (!snap.isLocal) continue;

        if (features::invuln::enabled)
            features::invuln::apply(state);

        if (features::nitro::enabled)
            nitro_hold_full(a1, racer, ent);
    }
    game::g_racer_count = idx;

    return result;
}

static void* hk_race_setup(void* a1, void* a2) {
    hookguard::Scope guard;
    game::g_race = static_cast<uint8_t*>(a1) - 0x4c0;
    logger::write("[race] hk_race_setup fired: a1=%p  g_race=%p\n", a1, game::g_race);
    return o_race_setup(a1, a2);
}

// Resolves one hook target, preferring an AOB signature over the hardcoded RVA so
// the tool can survive a game patch. Returns 0 when the address is unusable.
static void* resolve_target(const char* name, uintptr_t rva, const char* pattern) {
    uintptr_t addr = 0;

    if (pattern && pattern[0]) {
        addr = mem::pattern_scan_module(nullptr, pattern);
        if (addr) logger::write("[race] %s found by pattern at +0x%llx (RVA says +0x%llx)\n",
                                name, (unsigned long long)(addr - s_base), (unsigned long long)rva);
        else      logger::write("[race] %s pattern did not match, falling back to the RVA\n", name);
    }
    if (!addr) addr = s_base + rva;

    if (!mem::is_executable_address(s_base, addr)) {
        logger::write("[race] %s target %p is not in an executable section - refusing to hook\n",
                      name, reinterpret_cast<void*>(addr));
        return nullptr;
    }
    return reinterpret_cast<void*>(addr);
}

void game::install_hooks() {
    s_base = mem::module_base();

    if (!game::verify_build(s_base)) {
        game::g_hook_status = game::g_build_status;
        return;
    }

    // Independent of the race hooks, so a stale Race::Update must not disable it.
    features::garage::install_hook(s_base);

    void* update_target = resolve_target("Race::Update", offsets::RACE_UPDATE_RVA,
                                         offsets::RACE_UPDATE_PATTERN);
    if (!update_target) {
        game::g_hook_status = "Race::Update unresolved - race hooks disabled";
        return;
    }

    MH_STATUS s1 = MH_CreateHook(update_target,
        reinterpret_cast<void*>(hk_race_update),
        reinterpret_cast<void**>(&o_race_update));
    logger::write("[race] MH_CreateHook race_update=%d\n", s1);

    // Read-only: captures the live RacerState pointer the serialiser is handed.
    game::racer_state::install_serialiser_hook(s_base);

    // Race::Setup is optional: it only captures the Race pointer for the Debug
    // tab, so an unresolved address costs a readout, not a feature.
    MH_STATUS s2 = MH_OK;
    void* setup_target = (offsets::RACE_SETUP_RVA || offsets::RACE_SETUP_PATTERN[0])
        ? resolve_target("Race::Setup", offsets::RACE_SETUP_RVA, offsets::RACE_SETUP_PATTERN)
        : nullptr;
    if (setup_target) {
        s2 = MH_CreateHook(setup_target,
            reinterpret_cast<void*>(hk_race_setup),
            reinterpret_cast<void**>(&o_race_setup));
        logger::write("[race] MH_CreateHook race_setup=%d\n", s2);
    } else {
        logger::write("[race] Race::Setup unresolved for this build - skipping that hook\n");
    }


    if (s1 == MH_OK && s2 == MH_OK) {
        game::g_hooks_live  = true;
        game::g_hook_status = "installed";
    } else {
        game::g_hook_status = "MH_CreateHook failed";
    }
}
