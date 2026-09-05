#include "race.h"
#include "racer_state.h"
#include "connection.h"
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
// sub_1402a2ec0: stores new_value XOR'd with address-dependent key into 3 redundant slots.
// sub_1402b5a40: decrypts and returns via XMM0 (float); fires tamper handler if slots diverge.
using SetEncFloat_t = int32_t(*)(int32_t*, int32_t*);
using GetEncFloat_t = float(*)(int32_t*);

// Keeps pD+PD_CHARGE_ENC (encrypted nitro charge) at the config maximum each frame.
// Mirrors the refill path in sub_1448b7fb0: follows the pD+PD_CONFIG_CHAIN vtable chain
// to read the config max, then writes it back via the setter so depletion never persists.
static void nitro_refill(void* pD) {
    auto* pb = static_cast<uint8_t*>(pD);

    static bool s_logged = false;
    bool log = !s_logged;
    if (log) s_logged = true;

    uint32_t guard = *reinterpret_cast<uint32_t*>(pb + offsets::PD_GUARD);
    if (log) logger::write("[nitro] pD=%p  guard=%08x\n", pD, guard);
    if (guard == 0) return;

    // Reset actual-charge sub-objects to 0 (= full).
    // sub_1448b7fb0 does this unconditionally; sub_1448b55a0 depletes PD_SUBOBJ_A via vtable[5].
    // vtable[1](this, &0) snaps the charge counter back to zero = full each frame.
    {
        using ResetFn = void*(*)(void*, int64_t*);
        int64_t zero = 0;
        for (uintptr_t off : { offsets::PD_SUBOBJ_A, offsets::PD_SUBOBJ_B }) {
            auto* obj = pb + off;
            auto** vt = *reinterpret_cast<void***>(obj);
            if (log) logger::write("[nitro] pD+0x%llx vt=%p valid=%d\n",
                                   (unsigned long long)off, (void*)vt, (int)is_valid_ptr(vt));
            if (is_valid_ptr(vt)) reinterpret_cast<ResetFn>(vt[1])(obj, &zero);
        }
    }

    auto* rdx2 = *reinterpret_cast<uint8_t**>(pb + offsets::PD_CONFIG_CHAIN);
    if (log) logger::write("[nitro] config chain=%p valid=%d\n", rdx2, (int)is_valid_ptr(rdx2));
    if (!is_valid_ptr(rdx2)) return;

    auto* ptr_at_8 = *reinterpret_cast<uint8_t**>(rdx2 + 8);
    if (log) logger::write("[nitro] chain+8=%p valid=%d\n", ptr_at_8, (int)is_valid_ptr(ptr_at_8));
    if (!is_valid_ptr(ptr_at_8)) return;

    int32_t disp = *reinterpret_cast<int32_t*>(ptr_at_8 + 0x1c);
    auto* rcx3 = rdx2 + 8 + static_cast<intptr_t>(disp);
    if (log) logger::write("[nitro] disp=%d  cfg=%p valid=%d\n", disp, rcx3, (int)is_valid_ptr(rcx3));
    if (!is_valid_ptr(rcx3)) return;

    auto** vtbl = *reinterpret_cast<void***>(rcx3);
    if (log) logger::write("[nitro] cfg vtbl=%p valid=%d\n", (void*)vtbl, (int)is_valid_ptr(vtbl));
    if (!is_valid_ptr(vtbl)) return;

    using VtFn = void*(*)(void*);
    void* rax4 = reinterpret_cast<VtFn>(vtbl[0x1e8 / 8])(rcx3);
    if (log) logger::write("[nitro] vtbl[0x3d]() = %p valid=%d\n", rax4, (int)is_valid_ptr(rax4));
    if (!is_valid_ptr(rax4)) return;

    auto get_float = reinterpret_cast<GetEncFloat_t>(s_base + offsets::GET_ENC_FLOAT_RVA);
    float max_f = get_float(reinterpret_cast<int32_t*>(
        static_cast<uint8_t*>(rax4) + offsets::PD_CONFIG_MAX_ENC));
    int32_t max_bits; memcpy(&max_bits, &max_f, 4);
    if (log) logger::write("[nitro] config max=%.3f\n", max_f);

    auto set_float = reinterpret_cast<SetEncFloat_t>(s_base + offsets::SET_ENC_FLOAT_RVA);
    set_float(reinterpret_cast<int32_t*>(pb + offsets::PD_CHARGE_ENC), &max_bits);
    if (log) logger::write("[nitro] setter called ok\n");

    // Mirror sub_1448b7fb0: copy per-segment config maxes into per-segment current charge.
    // Uses the second encrypted system (GET_ENC_INT / SET_ENC_INT).
    using GetEncInt_t = int32_t(*)(int32_t*);
    using SetEncInt_t = int32_t(*)(int32_t*, int32_t*);
    auto get2 = reinterpret_cast<GetEncInt_t>(s_base + offsets::GET_ENC_INT_RVA);
    auto set2 = reinterpret_cast<SetEncInt_t>(s_base + offsets::SET_ENC_INT_RVA);
    static const struct { uintptr_t src; uintptr_t dst; } kPairs[] = {
        {0x1564, 0x17a8}, {0x151c, 0x17b4}, {0x15dc, 0x17c0}, {0x15ac, 0x17cc},
        {0x169c, 0x17d8}, {0x1690, 0x17e4}, {0x16a8, 0x17f0}, {0x1684, 0x17fc},
    };
    for (auto& p : kPairs) {
        int32_t v = get2(reinterpret_cast<int32_t*>(pb + p.src));
        set2(reinterpret_cast<int32_t*>(pb + p.dst), &v);
    }
    int32_t zero2 = 0;
    set2(reinterpret_cast<int32_t*>(pb + 0x1808), &zero2);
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

    auto** vt_ent = *reinterpret_cast<void***>(ent);
    if (log) logger::write("[seg] vt_ent=%p valid=%d\n", (void*)vt_ent, (int)is_valid_ptr(vt_ent));
    if (!is_valid_ptr(vt_ent)) { bail("vt_ent"); return; }

    using Vt15 = void*(*)(void*);
    void* rax31 = reinterpret_cast<Vt15>(vt_ent[15])(ent);
    if (log) logger::write("[seg] seg_holder=%p valid=%d\n", rax31, (int)is_valid_ptr(rax31));
    if (!is_valid_ptr(rax31)) { bail("seg_holder"); return; }
    auto* rax31b = static_cast<uint8_t*>(rax31);

    int32_t seg_count = *reinterpret_cast<int32_t*>(rax31b + 8);
    if (log) logger::write("[seg] seg_count=%d\n", seg_count);
    if (seg_count <= 0 || seg_count > 16) { bail("seg_count"); return; }

    int64_t var78 = *reinterpret_cast<int64_t*>(rax31b);

    void* rcx19 = *reinterpret_cast<void**>(static_cast<uint8_t*>(race) + offsets::RACE_SEG_SOURCE);
    if (!is_valid_ptr(rcx19)) { bail("seg_source"); return; }

    auto** vt19 = *reinterpret_cast<void***>(rcx19);
    if (!is_valid_ptr(vt19)) { bail("seg_source vtable"); return; }

    using Vt19 = void*(*)(void*, int64_t*);
    void* rax32 = reinterpret_cast<Vt19>(vt19[19])(rcx19, &var78);
    if (!is_valid_ptr(rax32)) { bail("seg_owner"); return; }

    auto* seg_base = *reinterpret_cast<uint8_t**>(static_cast<uint8_t*>(rax32) + 0x90);
    if (!is_valid_ptr(seg_base)) { bail("seg_base"); return; }

    // sub_144666cb0 writes its result into *arg2 and returns arg2
    using MaxFn = int32_t*(*)(void*, int32_t*);
    int32_t tmp = 0;
    reinterpret_cast<MaxFn>(s_base + offsets::NITRO_MAX_TOTAL_RVA)(rax32, &tmp);
    float max_total; memcpy(&max_total, &tmp, 4);
    if (log) logger::write("[seg] max_total=%.3f  segs=%d\n", max_total, seg_count);
    if (max_total <= 0.0f || max_total > 1e6f) { bail("max_total"); return; }

    if (log) s_done = true;

    float max_per_seg = max_total / static_cast<float>(seg_count);
    for (int i = 0; i < seg_count; i++)
        *reinterpret_cast<float*>(seg_base + 0xd0 + i * 0xd8) = max_per_seg;

    // Zero partial-fill fraction so the last segment does not show as partially draining
    *reinterpret_cast<float*>(rax31b + 16) = 0.0f;
}

// The refill path calls four game functions through hardcoded RVAs. After a game
// update those are the first things to go stale, and calling the wrong address
// with this signature corrupts an encrypted field or faults outright.
constexpr bool kNitroOffsetsKnown =
    offsets::GET_ENC_FLOAT_RVA != 0 && offsets::SET_ENC_FLOAT_RVA != 0 &&
    offsets::GET_ENC_INT_RVA   != 0 && offsets::SET_ENC_INT_RVA   != 0 &&
    offsets::NITRO_MAX_TOTAL_RVA != 0;

// Infinite nitro for one racer. pB drives the discharge cycle; zeroing its timers
// each frame prevents any charge from ever completing, so the bar never decrements.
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

    void* pD = *reinterpret_cast<void**>(rb + offsets::RACER_PD);
    if (is_valid_ptr(pD)) nitro_refill(pD);
    nitro_segments_refill(race, ent);

    void* pB = *reinterpret_cast<void**>(rb + offsets::RACER_PB);
    if (!is_valid_ptr(pB)) return;
    auto* bb = static_cast<uint8_t*>(pB);
    *reinterpret_cast<float*>  (bb + offsets::PB_DISCHARGE_TIMER) = 0.0f;
    *reinterpret_cast<int32_t*>(bb + offsets::PB_DISCHARGE_GATE)  = 0;
    *reinterpret_cast<float*>  (bb + offsets::PB_RECHARGE_TIMER)  = 0.0f;
    *reinterpret_cast<int32_t*>(bb + offsets::PB_RECHARGE_GATE)   = 0;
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
    auto** vec_begin = *reinterpret_cast<void***>(race + offsets::RACE_RACER_VEC_BEGIN);
    auto** vec_end   = *reinterpret_cast<void***>(race + offsets::RACE_RACER_VEC_END);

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
        void* racer = *it;
        if (!is_valid_ptr(racer)) continue;
        auto* rb = static_cast<uint8_t*>(racer);

        void* ent = *reinterpret_cast<void**>(rb + offsets::RACER_ENTITY);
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

        void* pB = *reinterpret_cast<void**>(rb + offsets::RACER_PB);
        if (is_valid_ptr(pB))
            snap.nitroActive = *(static_cast<uint8_t*>(pB) + offsets::PB_NITRO_ACTIVE) != 0;

        void* pA = *reinterpret_cast<void**>(rb + offsets::RACER_PA);
        if (!is_valid_ptr(pA)) continue;
        uint32_t pidx = *reinterpret_cast<uint32_t*>(
            static_cast<uint8_t*>(pA) + offsets::PA_PLAYER_IDX);
        snap.isLocal = (pidx == offsets::PA_PLAYER_IDX_LOCAL);

        static bool s_pidx_logged = false;
        if (!s_pidx_logged) {
            logger::write("[race] racer[%d] pA=%p pidx=%u\n", idx, pA, pidx);
            if (snap.isLocal) s_pidx_logged = true;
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

    // Reached only once the build guard passed, so this inherits that check.
    game::connection::install_hooks(s_base);

    if (s1 == MH_OK && s2 == MH_OK) {
        game::g_hooks_live  = true;
        game::g_hook_status = "installed";
    } else {
        game::g_hook_status = "MH_CreateHook failed";
    }
}
