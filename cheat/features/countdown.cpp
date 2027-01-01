#include "countdown.h"
#include "../game/race.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/memory.h"

bool features::countdown::skip_enabled = false;

namespace {

using StartCountdown_t = void(*)(void* race);
using SkipFlag_t       = uint32_t*(*)();
using ReadFlag_t       = bool(*)(const uint32_t* flag);

// The game keeps the flag in three scrambled copies and reacts when they disagree.
constexpr int kFlagCopies = 3;

StartCountdown_t o_start_countdown = nullptr;
SkipFlag_t       s_skip_flag       = nullptr;
ReadFlag_t       s_read_flag       = nullptr;
bool             s_hooked          = false;

void toggle(uint32_t* flag) {
    for (int i = 0; i < kFlagCopies; ++i) flag[i] ^= 1u;
}

void hk_start_countdown(void* race) {
    hookguard::Scope guard;
    if (!features::countdown::skip_enabled || !game::solo_race()) {
        o_start_countdown(race);
        return;
    }
    uint32_t* flag = s_skip_flag();
    if (s_read_flag(flag)) {
        o_start_countdown(race);
        return;
    }
    toggle(flag);
    const bool set = s_read_flag(flag);
    o_start_countdown(race);
    toggle(flag);
    logger::write("[countdown] started with the skip flag %s, the race is in phase %d\n",
                  set ? "on" : "still off",
                  mem::read<int32_t>(reinterpret_cast<uintptr_t>(race) + offsets::RACE_PHASE));
}

} // namespace

void features::countdown::install_hook(uintptr_t base) {
    if (!mem::is_executable_address(base, base + offsets::COUNTDOWN_SKIP_FLAG_RVA) ||
        !mem::is_executable_address(base, base + offsets::READ_PROTECTED_BOOL_RVA)) {
        logger::write("[countdown] no usable skip flag on this build\n");
        return;
    }
    s_skip_flag = reinterpret_cast<SkipFlag_t>(base + offsets::COUNTDOWN_SKIP_FLAG_RVA);
    s_read_flag = reinterpret_cast<ReadFlag_t>(base + offsets::READ_PROTECTED_BOOL_RVA);
    s_hooked    = hook::create("start_countdown", base, offsets::RACE_START_COUNTDOWN_RVA,
                               hk_start_countdown, &o_start_countdown);
}

bool features::countdown::available() { return s_hooked; }
