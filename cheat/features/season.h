#pragma once
#include <cstdint>

namespace features::season {

// Claims the Legend Season tier rewards that are ready, and skips their popup.
extern bool enabled;

// The same for the passes of special events.
extern bool event_passes_enabled;

// Claims the Legend Season's rewards for completed mission episodes.
extern bool missions_enabled;

void init(uintptr_t base);

// Takes the main menu's data provider. Game thread only.
void claim_ready(void* provider);

// False when the claim cannot be sent on this build.
bool available();

} // namespace features::season
