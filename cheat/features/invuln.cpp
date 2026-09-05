#include "features.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"

bool features::invuln::enabled = false;

// The game clears isInvulnerable when the post-wreck / post-respawn grace period
// expires, so this has to be rewritten every frame rather than set once.
//
// RS_IS_INVULNERABLE could not be confirmed statically (the field-name strings in
// the binary have no reachable reference to a layout table), so treat the offset
// as a claim to be checked rather than a fact: a bool field only ever holds 0 or
// 1, and anything else means we are pointed at the wrong struct. Bail in that
// case instead of corrupting a live object 60 times a second.
void features::invuln::apply(uintptr_t entity) {
    if (!entity) return;

    uint8_t current = mem::read<uint8_t>(entity + offsets::RS_IS_INVULNERABLE);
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
        mem::write<uint8_t>(entity + offsets::RS_IS_INVULNERABLE, 1);
}
