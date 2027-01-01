#pragma once
#include <cstdint>

// The screens the game has open, popups included. Game thread only, except for available().
namespace game::screens {

struct Screen {
    void*     object;
    uintptr_t vtable;
    uint64_t  shown_at;   // GetTickCount64 of its last change
    int32_t   state;      // offsets::SCREEN_STATE_*
};

// How long a screen needs after a change before it takes a click.
constexpr uint64_t SETTLE_MS = 300;

struct Callbacks {
    // A screen was opened or changed its state, before the game handles it.
    void (*changing)(const Screen& screen, const char* what);
    // The game has handled a new state.
    void (*changed)(void* screen, int32_t state);
    // Between two messages of the game's loop, where a screen may be opened. Opening one only
    // returns after it has closed, and this runs again in the meantime.
    void (*between_messages)();
};

void install_hooks(uintptr_t base, const Callbacks& callbacks);

// False when the screens could not be hooked on this build.
bool available();

bool shown_for(const Screen& screen, uint64_t ms);

// The screen in front, or null while it takes no input or another one opens or closes. Valid
// until the next call to the game or to a function here.
const Screen* front();

// The one that changed last, or null when none is open.
const Screen* newest();

// The topmost screen the predicate accepts, or null.
void* topmost(bool (*matches)(const void* screen));

// The open daily event hub, also while a race runs above it, or null.
void* event_hub();
// The same for the hub of a special event's stage.
void* special_event_hub();

// The topmost screen that takes input, was shown at least shown_ms ago and has this function in
// its vtable, or null.
void* clickable(uintptr_t slot, uintptr_t function_rva, uint64_t shown_ms);

// Writes the open screens to the log, front to back, with what decides if they are clickable.
void log_all(uintptr_t slot);

} // namespace game::screens
