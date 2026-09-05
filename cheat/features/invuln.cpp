#include "features.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"

bool features::invuln::enabled = false;

// The game clears isInvulnerable when the post-wreck / post-respawn grace period
// expires, so this has to be rewritten every frame rather than set once.
//
// `state` must be a real RacerState (game::racer_state::resolve finds one); the
// offset itself is confirmed - sub_145e2f9a0 pairs "isInvulnerable" with +0x14.
// The bool check stays as a second line of defence: if this is somehow not a
// RacerState, refuse rather than corrupt a live object 60 times a second.
void features::invuln::apply(uintptr_t state) {
    if (!state) return;

    uint8_t current = mem::read<uint8_t>(state + offsets::RS_IS_INVULNERABLE);
    if (current > 1) {
        static bool s_warned = false;
        if (!s_warned) {
            s_warned = true;
            logger::write("[invuln] entity+0x%llx holds %u, not a bool - "
                          "RS_IS_INVULNERABLE looks wrong, refusing to write\n",
                          (unsigned long long)offsets::RS_IS_INVULNERABLE, current);
        }
        return;
    }

    if (current == 0)
        mem::write<uint8_t>(state + offsets::RS_IS_INVULNERABLE, 1);
}
