#pragma once
#include <cstdint>

// The client tracks its own connection state in one enum field and funnels every
// transition through a single setter (sub_141e46310), which is what the offline
// UI gating reads. Hooking that setter catches all thirteen call sites at once,
// so there is no need to find the owning object or write the field directly.
namespace game::connection {

void install_hooks(uintptr_t base);

// Last state the game asked for, and the last one we substituted, for the menu.
extern int32_t last_requested;
extern int32_t last_forced;
extern bool    hook_live;

const char* state_name(int32_t state);

} // namespace game::connection
