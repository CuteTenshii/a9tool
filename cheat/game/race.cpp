#include "race.h"
#include "../offsets.h"
#include "../utils/memory.h"
#include "../features/speedhack.h"
#include <MinHook.h>
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cstdio>

extern HANDLE g_logFile;
static void race_log(const char* fmt, ...) {
    if (g_logFile == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st; GetLocalTime(&st);
    char ts[24]; wsprintfA(ts, "[%02d:%02d:%02d.%03d] ",
        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    char msg[512]; va_list ap; va_start(ap, fmt);
    wvsprintfA(msg, fmt, ap); va_end(ap);
    DWORD w;
    WriteFile(g_logFile, ts,  lstrlenA(ts),  &w, nullptr);
    WriteFile(g_logFile, msg, lstrlenA(msg), &w, nullptr);
}

namespace game {

RacerSnapshot g_racers[MAX_RACERS]{};
int           g_racer_count = 0;
void*         g_race        = nullptr;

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

// Setter/getter for XOR-encrypted floats used by the game's anti-tamper system.
// sub_1402a2ec0: stores new_value XOR'd with address-dependent key into 3 redundant slots.
// sub_1402b5a40: decrypts and returns via XMM0 (float); fires tamper handler if slots diverge.
using SetEncFloat_t = int32_t(*)(int32_t*, int32_t*);
using GetEncFloat_t = float(*)(int32_t*);

// Keeps pD+0x171c (encrypted nitro charge) at the config maximum each frame.
// Mirrors the refill path in sub_1448b7fb0: follows pD+0xf8 vtable chain to read
// the config max, then writes it back via the setter so depletion never persists.
static void nitro_refill(void* pD) {
    auto* pb = static_cast<uint8_t*>(pD);

    static bool s_logged = false;
    bool log = !s_logged;
    if (log) s_logged = true;

    uint32_t guard = *reinterpret_cast<uint32_t*>(pb + 0x1718);
    if (log) race_log("[nitro] pD=%p  guard@0x1718=%08x\n", pD, guard);
    if (guard == 0) return;

    // Reset actual-charge sub-objects at pD+0x20 and pD+0x50 to 0 (= full).
    // sub_1448b7fb0 does this unconditionally; sub_1448b55a0 depletes pD+0x20 via vtable[5].
    // vtable[1](this, &0) snaps the charge counter back to zero = full each frame.
    {
        using ResetFn = void*(*)(void*, int64_t*);
        int64_t zero = 0;
        auto* obj20 = pb + 0x20;
        auto** vt20 = *reinterpret_cast<void***>(obj20);
        if (log) { uint32_t h=(uint32_t)((uintptr_t)vt20>>32),l=(uint32_t)(uintptr_t)vt20;
                   race_log("[nitro] obj20 vt=%08x%08x  v=%d\n",h,l,(int)is_valid_ptr(vt20)); }
        if (is_valid_ptr(vt20)) reinterpret_cast<ResetFn>(vt20[1])(obj20, &zero);

        auto* obj50 = pb + 0x50;
        auto** vt50 = *reinterpret_cast<void***>(obj50);
        if (log) { uint32_t h=(uint32_t)((uintptr_t)vt50>>32),l=(uint32_t)(uintptr_t)vt50;
                   race_log("[nitro] obj50 vt=%08x%08x  v=%d\n",h,l,(int)is_valid_ptr(vt50)); }
        if (is_valid_ptr(vt50)) reinterpret_cast<ResetFn>(vt50[1])(obj50, &zero);
    }

    auto* rdx2 = *reinterpret_cast<uint8_t**>(pb + 0xf8);
    if (log) race_log("[nitro] rdx2(pD+0xf8)=%p  valid=%d\n", rdx2, (int)is_valid_ptr(rdx2));
    if (!is_valid_ptr(rdx2)) return;

    auto* ptr_at_8 = *reinterpret_cast<uint8_t**>(rdx2 + 8);
    if (log) race_log("[nitro] ptr_at_8(rdx2+8)=%p  valid=%d\n", ptr_at_8, (int)is_valid_ptr(ptr_at_8));
    if (!is_valid_ptr(ptr_at_8)) return;

    int32_t disp = *reinterpret_cast<int32_t*>(ptr_at_8 + 0x1c);
    auto* rcx3 = rdx2 + 8 + static_cast<intptr_t>(disp);
    if (log) race_log("[nitro] disp=%d  rcx3=%p  valid=%d\n", disp, rcx3, (int)is_valid_ptr(rcx3));
    if (!is_valid_ptr(rcx3)) return;

    auto** vtbl = *reinterpret_cast<void***>(rcx3);
    if (log) race_log("[nitro] vtbl=%p  valid=%d\n", vtbl, (int)is_valid_ptr(vtbl));
    if (!is_valid_ptr(vtbl)) return;

    using VtFn = void*(*)(void*);
    void* rax4 = reinterpret_cast<VtFn>(vtbl[0x1e8 / 8])(rcx3);
    if (log) race_log("[nitro] rax4(vtbl[0x3d])=%p  valid=%d\n", rax4, (int)is_valid_ptr(rax4));
    if (!is_valid_ptr(rax4)) return;

    auto get_float = reinterpret_cast<GetEncFloat_t>(s_base + 0x2b5a40);
    float max_f = get_float(reinterpret_cast<int32_t*>(static_cast<uint8_t*>(rax4) + 0x14));
    int32_t max_bits; memcpy(&max_bits, &max_f, 4);
    if (log) race_log("[nitro] max_bits=%08x  max_f(hex)=%08x\n", (unsigned)max_bits, (unsigned)max_bits);

    auto set_float = reinterpret_cast<SetEncFloat_t>(s_base + 0x2a2ec0);
    set_float(reinterpret_cast<int32_t*>(pb + 0x171c), &max_bits);
    if (log) race_log("[nitro] setter called ok\n");

    // Mirror sub_1448b7fb0: copy per-segment config maxes into per-segment current charge.
    // Uses the second encrypted system: getter sub_140238e80 (returns int32_t via RAX),
    // setter sub_14023a6a0 (same 3-slot XOR pattern as the first system).
    using GetEncFloat2_t = int32_t(*)(int32_t*);
    using SetEncFloat2_t = int32_t(*)(int32_t*, int32_t*);
    auto get2 = reinterpret_cast<GetEncFloat2_t>(s_base + 0x238e80);
    auto set2 = reinterpret_cast<SetEncFloat2_t>(s_base + 0x23a6a0);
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
    if (log) race_log("[nitro] seg triples written\n");
}

// Walks the same chain Race::Update uses to sum nitro for the HUD.
// Writes max_per_segment to each plain (unencrypted) float in the segment array.
static void nitro_segments_refill(void* a1, void* ent) {
    static bool s_done = false;
    bool log = !s_done;

#define LOG2(tag, ptr) do { if (log) { \
    uint32_t _h = (uint32_t)((uintptr_t)(ptr) >> 32); \
    uint32_t _l = (uint32_t)(uintptr_t)(ptr); \
    race_log(tag "=%08x%08x  v=%d\n", _h, _l, (int)is_valid_ptr(ptr)); } } while(0)

    auto** vt_ent = *reinterpret_cast<void***>(ent);
    LOG2("[seg] vt_ent", vt_ent);
    if (!is_valid_ptr(vt_ent)) { if (log) { s_done=true; race_log("[seg] bail vt_ent\n"); } return; }

    using Vt15 = void*(*)(void*);
    void* rax31 = reinterpret_cast<Vt15>(vt_ent[15])(ent);
    LOG2("[seg] rax31", rax31);
    if (!is_valid_ptr(rax31)) { if (log) { s_done=true; race_log("[seg] bail rax31\n"); } return; }
    auto* rax31b = static_cast<uint8_t*>(rax31);

    int32_t seg_count = *reinterpret_cast<int32_t*>(rax31b + 8);
    if (log) race_log("[seg] seg_count=%d\n", seg_count);
    if (seg_count <= 0 || seg_count > 16) { if (log) { s_done=true; race_log("[seg] bail seg_count\n"); } return; }

    int64_t var78 = *reinterpret_cast<int64_t*>(rax31b);

    void* rcx19 = *reinterpret_cast<void**>(static_cast<uint8_t*>(a1) + 0x98);
    LOG2("[seg] rcx19", rcx19);
    if (!is_valid_ptr(rcx19)) { if (log) { s_done=true; race_log("[seg] bail rcx19\n"); } return; }

    auto** vt19 = *reinterpret_cast<void***>(rcx19);
    LOG2("[seg] vt19", vt19);
    if (!is_valid_ptr(vt19)) { if (log) { s_done=true; race_log("[seg] bail vt19\n"); } return; }

    using Vt19 = void*(*)(void*, int64_t*);
    void* rax32 = reinterpret_cast<Vt19>(vt19[19])(rcx19, &var78);
    LOG2("[seg] rax32", rax32);
    if (!is_valid_ptr(rax32)) { if (log) { s_done=true; race_log("[seg] bail rax32\n"); } return; }

    auto* seg_base = *reinterpret_cast<uint8_t**>(static_cast<uint8_t*>(rax32) + 0x90);
    LOG2("[seg] seg_base", seg_base);
    if (!is_valid_ptr(seg_base)) { if (log) { s_done=true; race_log("[seg] bail seg_base\n"); } return; }

    // sub_144666cb0 writes result into *arg2 and returns arg2
    using MaxFn = int32_t*(*)(void*, int32_t*);
    int32_t tmp = 0;
    auto* rax37 = reinterpret_cast<MaxFn>(s_base + 0x4666cb0)(rax32, &tmp);
    if (log) race_log("[seg] rax37=%d  tmp=%08x\n", (int)(rax37 == &tmp), (unsigned)tmp);
    float max_total; memcpy(&max_total, &tmp, 4);
    if (max_total <= 0.0f || max_total > 1e6f) { if (log) { s_done=true; race_log("[seg] bail max_total=%08x\n", (unsigned)tmp); } return; }

    if (log) s_done = true;
#undef LOG2

    float max_per_seg = max_total / static_cast<float>(seg_count);
    for (int i = 0; i < seg_count; i++) {
        float* seg = reinterpret_cast<float*>(seg_base + 0xd0 + i * 0xd8);
        *seg = max_per_seg;
    }
    // Zero partial-fill fraction so the last segment doesn't show as partially draining
    *reinterpret_cast<float*>(rax31b + 16) = 0.0f;
}

static void* hk_race_update(void* a1, void* a2, void* a3) {
    void* result = o_race_update(a1, a2, a3);

    auto** vec_begin = *reinterpret_cast<void***>(static_cast<uint8_t*>(a1) + 0x148);
    auto** vec_end   = *reinterpret_cast<void***>(static_cast<uint8_t*>(a1) + 0x150);

    int idx = 0;
    for (auto** rsi = vec_begin; rsi != vec_end && idx < game::MAX_RACERS; ++rsi, ++idx) {
        void* racer = *rsi;
        if (!racer) continue;
        auto* rb = static_cast<uint8_t*>(racer);

        // ESP snapshot
        void* ent = *reinterpret_cast<void**>(rb + 0x08);
        if (!ent) continue;
        game::RacerSnapshot& snap = game::g_racers[idx];
        memcpy(&snap.pos, static_cast<uint8_t*>(ent) + offsets::RS_POSITION, sizeof(Vec3));
        snap.valid = true;

        // Infinite nitro — player only
        if (features::nitro::enabled) {
            void* pA = *reinterpret_cast<void**>(rb + 0x10);
            if (is_valid_ptr(pA)) {
                uint32_t pidx = *reinterpret_cast<uint32_t*>(
                    static_cast<uint8_t*>(pA) + offsets::PA_PLAYER_IDX);
                static bool s_pidx_logged = false;
                if (!s_pidx_logged) {
                    race_log("[nitro] racer[%d] pA=%p pidx=%u\n", idx, pA, pidx);
                    if (pidx == 3) s_pidx_logged = true;
                }
                if (pidx == 3) {
                    void* pD = *reinterpret_cast<void**>(rb + 0x28);
                    if (is_valid_ptr(pD)) nitro_refill(pD);
                    nitro_segments_refill(a1, ent);

                    // pB (boost manager) drives the actual discharge cycle.
                    // Zeroing the discharge timer each frame prevents any charge from ever
                    // completing, so the boost bar never decrements.
                    void* pB = *reinterpret_cast<void**>(rb + 0x18);
                    if (is_valid_ptr(pB)) {
                        auto* bb = static_cast<uint8_t*>(pB);
                        *reinterpret_cast<float*>   (bb + offsets::PB_DISCHARGE_TIMER) = 0.0f;
                        *reinterpret_cast<int32_t*>  (bb + offsets::PB_DISCHARGE_GATE) = 0;
                        *reinterpret_cast<float*>   (bb + offsets::PB_RECHARGE_TIMER)  = 0.0f;
                        *reinterpret_cast<int32_t*>  (bb + offsets::PB_RECHARGE_GATE)  = 0;
                    }
                }
            }
        }
    }
    game::g_racer_count = idx;

    return result;
}

static void* hk_race_setup(void* a1, void* a2) {
    game::g_race = static_cast<uint8_t*>(a1) - 0x4c0;
    race_log("[race] hk_race_setup fired: a1=%p  g_race=%p\n", a1, game::g_race);
    return o_race_setup(a1, a2);
}

void game::install_hooks() {
    s_base = mem::module_base();
    void* update_target = reinterpret_cast<void*>(s_base + offsets::RACE_UPDATE_RVA);
    void* setup_target  = reinterpret_cast<void*>(s_base + offsets::RACE_SETUP_RVA);
    race_log("[race] module_base=%p  update_target=%p  setup_target=%p\n",
             reinterpret_cast<void*>(s_base), update_target, setup_target);

    MH_STATUS s1 = MH_CreateHook(update_target,
        reinterpret_cast<void*>(hk_race_update),
        reinterpret_cast<void**>(&o_race_update));
    MH_STATUS s2 = MH_CreateHook(setup_target,
        reinterpret_cast<void*>(hk_race_setup),
        reinterpret_cast<void**>(&o_race_setup));
    race_log("[race] MH_CreateHook race_update=%d  race_setup=%d\n", s1, s2);
}
