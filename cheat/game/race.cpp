#include "race.h"
#include "car.h"
#include "career.h"
#include "racer_state.h"
#include "build_guard.h"
#include "hud.h"
#include "requests.h"
#include "text.h"
#include "../offsets.h"
#include "../utils/memory.h"
#include "../utils/log.h"
#include "../utils/hookguard.h"
#include "../features/best_time.h"
#include "../features/encounters.h"
#include "../features/player_profile.h"
#include "../features/features.h"
#include <MinHook.h>
#include <windows.h>
#include <atomic>
#include <cstdint>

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

static std::atomic<ULONGLONG> s_last_update{0};

// The game stops updating a race when it ends without clearing its racers.
bool game::race_running() {
    constexpr ULONGLONG kStaleMs = 500;
    return GetTickCount64() - s_last_update.load(std::memory_order_relaxed) < kStaleMs;
}

static bool is_valid_ptr(const void* p) {
    uintptr_t a = reinterpret_cast<uintptr_t>(p);
    return a >= 0x10000ULL && a <= 0x7FFFFFFFFFFFULL && (a & 0x3) == 0;
}

struct RacerSpan {
    void** begin = nullptr;
    void** end   = nullptr;
};

// A half-constructed or torn-down race can leave the bounds null, unordered, or
// absurdly far apart; refusing to walk the vector then avoids a hard crash.
static bool read_racers(void* race, RacerSpan& out) {
    if (!is_valid_ptr(race)) return false;
    const uintptr_t addr = reinterpret_cast<uintptr_t>(race);
    if (!mem::safe_read(addr + offsets::RACE_RACER_VEC_BEGIN, &out.begin, sizeof(out.begin)) ||
        !mem::safe_read(addr + offsets::RACE_RACER_VEC_END,   &out.end,   sizeof(out.end)))
        return false;
    return is_valid_ptr(out.begin) && is_valid_ptr(out.end) && out.end >= out.begin &&
           static_cast<size_t>(out.end - out.begin) <= 64;
}

// The switch that hands the player's car to the AI. Proof only while no other car has one.
static bool has_drive_controller(uintptr_t racer) {
    uintptr_t controller = 0, vtable = 0, set_mode = 0;
    return mem::safe_read(racer + offsets::RACER_DRIVE_CONTROLLER, &controller, sizeof(controller)) &&
           mem::safe_read(controller, &vtable, sizeof(vtable)) &&
           mem::safe_read(vtable + offsets::DRIVE_VT_SET_MODE, &set_mode, sizeof(set_mode)) &&
           set_mode == s_base + offsets::DRIVE_SET_MODE_RVA;
}

static uint32_t participant_mark(uintptr_t racer) {
    uintptr_t participant = 0;
    uint32_t  mark        = 0;
    if (!mem::safe_read(racer + offsets::RACER_PA, &participant, sizeof(participant)) ||
        !mem::safe_read(participant + offsets::PA_MARK, &mark, sizeof(mark)))
        return 0;
    return mark;
}

// 0 when none or several match, because a wrong pick would drive somebody else's car.
template<typename Matches>
static uintptr_t only_racer(const RacerSpan& racers, Matches matches) {
    uintptr_t found = 0;
    for (void** it = racers.begin; it != racers.end; ++it) {
        uintptr_t racer = 0;
        if (!mem::safe_read(reinterpret_cast<uintptr_t>(it), &racer, sizeof(racer)) || !racer ||
            !matches(racer))
            continue;
        if (found) return 0;
        found = racer;
    }
    return found;
}

// Searched once per list of racers: the speed hack runs this many times per frame.
static uintptr_t find_local_racer(const RacerSpan& racers, bool new_race) {
    static uintptr_t s_local = 0;
    static RacerSpan s_searched;
    if (s_local && !new_race && racers.begin == s_searched.begin && racers.end == s_searched.end)
        return s_local;
    s_searched = racers;

    const char* rule  = "drive controller";
    uintptr_t   local = only_racer(racers, has_drive_controller);
    if (!local) {
        rule  = "participant mark";
        local = only_racer(racers, [](uintptr_t racer) {
            return participant_mark(racer) > offsets::PA_MARK_AI;
        });
    }
    if (local)
        logger::write("[race] the player's car is racer %p, found by its %s (mark=%u)\n",
                      reinterpret_cast<void*>(local), rule, participant_mark(local));
    s_local = local;
    return local;
}

// Once per slot, a few seconds in: these values are the proof that the car getters
// still mean what offsets.h says after a game update.
static void log_first_snapshot(int idx, uintptr_t car, const game::RacerSnapshot& snap) {
    static int s_frames[game::MAX_RACERS] = {};
    if (s_frames[idx] >= 600 || ++s_frames[idx] != 600) return;
    logger::write("[car] racer[%d] car=%p vt=+0x%llx pos=%.1f %.1f %.1f vel=%.1f %.1f %.1f "
                  "nitro=%.2f%s\n", idx, reinterpret_cast<void*>(car),
                  (unsigned long long)(mem::read<uintptr_t>(car) - s_base),
                  snap.pos.x, snap.pos.y, snap.pos.z,
                  snap.velocity.x, snap.velocity.y, snap.velocity.z,
                  snap.nitroNorm, snap.isLocal ? "  <== LOCAL" : "");
}

// Without the player's car no race feature works, and nothing else in the log would say so.
static void check_local_found(const RacerSpan& racers, bool found, bool new_race) {
    constexpr ULONGLONG kGraceMs = 5000;
    static ULONGLONG s_missing_since = 0;
    static bool      s_reported      = false;

    const ULONGLONG now = GetTickCount64();
    if (new_race) s_reported = false;
    if (new_race || found) s_missing_since = now;
    if (s_reported || now - s_missing_since < kGraceMs) return;
    s_reported = true;
    logger::write("[race] the player's car was not found for %llu s\n", kGraceMs / 1000);
    int idx = 0;
    for (void** it = racers.begin; it != racers.end && idx < game::MAX_RACERS; ++it, ++idx) {
        uintptr_t racer = 0;
        if (!mem::safe_read(reinterpret_cast<uintptr_t>(it), &racer, sizeof(racer))) continue;
        logger::write("[race]   racer[%d] controller=%d mark=%u car=%d\n", idx,
                      has_drive_controller(racer), participant_mark(racer),
                      racer && game::car::from_racer(racer) != 0);
    }
}

static void* hk_race_update(void* a1, void* a2, void* a3) {
    hookguard::Scope guard;
    const bool new_race = !game::race_running();

    // First-call marker. Its absence in the log is the difference between "the
    // hook is not firing" and "the feature ran but did nothing", which is
    // otherwise impossible to tell apart after the fact.
    static bool s_first = true;
    if (s_first) {
        s_first = false;
        logger::write("[race] Race::Update hook FIRED: race=%p delta_ptr=%p\n", a1, a2);
    }

    const int64_t delta_us = a2 ? *static_cast<const int64_t*>(a2) : 0;
    void* result = o_race_update(a1, a2, a3);
    s_last_update.store(GetTickCount64(), std::memory_order_relaxed);

    RacerSpan racers;
    if (!read_racers(a1, racers)) { game::g_racer_count = 0; return result; }

    // Snapshots are read by the render thread; stale entries must not stay valid.
    for (auto& snap : game::g_racers) snap.valid = false;

    const uintptr_t local_racer = find_local_racer(racers, new_race);
    uintptr_t local_physics = 0;
    uintptr_t local_car     = 0;
    uintptr_t controller    = 0;
    bool      local_found   = false;
    int idx = 0;
    for (auto** it = racers.begin; it != racers.end && idx < game::MAX_RACERS; ++it, ++idx) {
        void* racer = nullptr;
        if (!mem::safe_read(reinterpret_cast<uintptr_t>(it), &racer, sizeof(racer))) continue;
        if (!is_valid_ptr(racer)) continue;
        const uintptr_t racer_addr = reinterpret_cast<uintptr_t>(racer);

        const bool local = racer_addr == local_racer;
        const uintptr_t car = game::car::from_racer(racer_addr);
        if (!car) continue;

        const game::car::Nitro nitro = game::car::nitro(car);
        game::RacerSnapshot& snap = game::g_racers[idx];
        snap.pos         = game::car::position(car);
        snap.velocity    = game::car::velocity(car);
        snap.angVelocity = game::car::angular_velocity(car);
        snap.nitroNorm   = nitro.max > 0.0f ? nitro.points / nitro.max : 0.0f;
        snap.nitroActive = nitro.firing;
        snap.isLocal     = local;
        snap.valid       = true;
        log_first_snapshot(idx, car, snap);

        if (local) {
            local_found   = true;
            local_car     = car;
            local_physics = game::car::physics(car);
            if (!features::replay::playing()) {
                features::nitro::tick(car);
                features::respawn::tick(racer_addr, car);
            }
            features::autopilot::tick(mem::read<uintptr_t>(racer_addr + offsets::RACER_PLAYER));
            controller    = mem::read<uintptr_t>(racer_addr + offsets::RACER_DRIVE_CONTROLLER);
            features::drive_log::tick(controller, car, delta_us, new_race);
            features::best_time::tick(car, delta_us);
            features::farm::race_tick(car, delta_us);
        }
    }
    game::g_racer_count = idx;
    check_local_found(racers, local_found, new_race);
    features::invuln::set_local_physics(local_physics);
    features::speedhack::set_local_car(features::replay::playing() ? 0 : local_car, local_physics);
    features::speedrun::tick(controller, local_car, delta_us, new_race);
    features::route::tick(local_car, new_race);
    features::rivals::tick(local_car, delta_us);
    features::pickups::tick(local_car, new_race);
    features::encounters::race_tick();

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
    features::wallet::install(s_base);
    features::car_spoof::install(s_base);
    features::rank_spoof::install(s_base);
    features::encounters::install_hook(s_base);
    game::car::init(s_base);
    features::autopilot::init(s_base);
    features::respawn::init(s_base);
    features::drive_log::init(s_base);
    features::speedrun::install_hook(s_base);
    features::route::install_hook(s_base);
    features::rivals::install_hook(s_base);
    features::pickups::install_hook(s_base);
    features::countdown::install_hook(s_base);
    features::speedhack::install_hook(s_base);
    features::fov::install_hook(s_base);
    features::replay::install_hook(s_base);
    features::invuln::install_hook(s_base);
    game::career::init(s_base);
    features::goals::install_hook(s_base);
    features::underpowered::install_hook(s_base);
    features::hints::install_hook(s_base);
    features::analytics::install_hook(s_base);
    features::reconnect::init(s_base);
    features::player_profile::init(s_base);
    game::hud::install_hook(s_base);
    features::car_names::install_hook(s_base);
    features::result_ping::install_hook(s_base);
    features::platform_icon::install_hook(s_base);
    features::device_id::init(s_base);
    features::packs::init(s_base);
    features::season::init(s_base);
    features::map_rewards::init(s_base);
    features::collector::init(s_base);
    features::car_unlock::init(s_base);
    features::car_assembly::init(s_base);
    features::star_up::init(s_base);
    features::auto_upgrade::init(s_base);
    features::car_news::install_hook(s_base);
    game::text::install_hook(s_base);
    game::requests::install_hook(s_base);
    features::evidence::install_hook(s_base);
    features::claims::install_hook(s_base);
    features::multiplier::install_hook(s_base);
    features::ads_block::install_hook(s_base);
    features::farm::install_hook(s_base);
    features::restart::install_hook(s_base);
    features::reward_screens::install_hook(s_base);
    features::screen_log::install_hook(s_base);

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
