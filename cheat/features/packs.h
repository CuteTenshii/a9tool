#pragma once
#include <cstdint>

namespace features::packs {

// The free Premium Pack of each garage level, and the Bonus Packs.
extern bool card_enabled;
// The Classic Pack, once its timer has run out.
extern bool free_enabled;
// The daily pack of your VIP level.
extern bool vip_enabled;

void init(uintptr_t base);

// Claims what is ready. Takes the main menu's data provider; ads_offered says whether
// the game would show an ad for a Bonus Pack. Game thread only.
void claim_ready(void* provider, bool ads_offered);

// False when the claims cannot be sent on this build.
bool available();

} // namespace features::packs
