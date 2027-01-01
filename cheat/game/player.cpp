#include "player.h"
#include "../offsets.h"
#include "../utils/memory.h"

// Longer than any player name; stops a read of something that is not a text.
static constexpr size_t kMaxNameLength = 127;

std::string game::player::name(void* player_info) {
    const auto* string = mem::vcall<const uintptr_t*>(player_info, offsets::PLAYER_INFO_VT_NAME);
    return string && *string ? mem::read_string(*string + offsets::STRING_CHARS, kMaxNameLength)
                             : std::string();
}
