#pragma once
#include <string>

namespace features::season_rewards {

// What claiming this season or event pass now would give, for the notification. Ask before the
// claim: the tiers count as claimed after it. Takes the main menu's data provider. Empty when
// the tiers could not be read. Game thread only.
std::string pending_rewards(void* provider, void* season);

} // namespace features::season_rewards
