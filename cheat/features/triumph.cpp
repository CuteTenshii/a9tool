#include "features.h"
#include "notify.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/log.h"

bool features::triumph::skip_enabled = false;

namespace {

using ShowReward_t = int64_t(*)(void* context, const uint16_t* reward);

ShowReward_t o_show_reward = nullptr;
bool         s_hooked      = false;

int64_t hk_show_reward(void* context, const uint16_t* reward) {
    hookguard::Scope guard;
    if (!features::triumph::skip_enabled) return o_show_reward(context, reward);

    // The screen only displays a result the server has already sent, and nothing reads
    // what it returns.
    logger::write("[triumph] skipped the screen of reward %d\n", reward[0]);
    features::notify::push(features::notify::Kind::Info, "Triumph reward received", nullptr);
    return 0;
}

} // namespace

void features::triumph::install_hook(uintptr_t base) {
    s_hooked = hook::create("show_triumph_reward", base, offsets::SHOW_TRIUMPH_REWARD_RVA,
                            hk_show_reward, &o_show_reward);
}

bool features::triumph::available() { return s_hooked; }
