#include "features.h"
#include "../offsets.h"
#include "../utils/memory.h"

bool features::invuln::enabled = false;

// The game clears isInvulnerable when the post-wreck / post-respawn grace period
// expires, so this has to be rewritten every frame rather than set once.
void features::invuln::apply(uintptr_t entity) {
    if (!entity) return;
    mem::write<uint8_t>(entity + offsets::RS_IS_INVULNERABLE, 1);
}
