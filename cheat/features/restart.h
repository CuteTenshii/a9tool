#pragma once
#include <cstdint>

namespace features::restart {

// Restarting a career race or daily event from the pause menu goes on with the attempt already paid for.
extern bool enabled;

void install_hook(uintptr_t base);

// A race of a kind that cannot be restarted for free. Game thread only.
void other_race_starting();

// Reported by the race requests. True when the start request must not be sent: the callback
// was taken over and gets its answer from tick(). Game thread only.
bool career_starting(int32_t event_id, int32_t car_id, int32_t option, void* callback);
bool daily_event_starting(const void* event_id, int32_t car_id, int32_t option,
                          void* callback);
void race_finishing(int32_t attempt_id);

// Call while the game dispatches a message, where it may open a screen. Game thread only.
void tick();

// A restart now would be free. Game thread only.
bool ready();

// Restarts from the open pause menu without its warning. Call only when ready, and where
// tick() may be called.
void confirm(void* pause_screen);

// False when the requests or the pause menu could not be hooked on this build.
bool available();

} // namespace features::restart
