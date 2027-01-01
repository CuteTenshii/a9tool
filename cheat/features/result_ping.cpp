#include "encounters.h"
#include "features.h"
#include "../game/text.h"
#include "../game/ui.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <string>

bool features::result_ping::enabled = false;

namespace {

using FillRow_t = void(*)(uintptr_t row);

// Longer than any player name; stops a read of something that is not a text.
constexpr size_t  kMaxNameLength     = 127;
constexpr int64_t kMicrosecondsPerMs = 1000;
// Fits "2002 ms" in the results font. The row is empty for almost two icon widths to the left.
constexpr float   kExtraLeft         = 1.25f;

FillRow_t o_fill_row = nullptr;
bool      s_hooked   = false;

// One of the interfaces of the row's player; their offsets are in its virtual base table.
void* player_interface(uintptr_t row, uintptr_t entry) {
    const uintptr_t player = mem::read<uintptr_t>(row + offsets::RESULT_ROW_PLAYER);
    return reinterpret_cast<void*>(
        player + mem::read<int32_t>(mem::read<uintptr_t>(player) + entry));
}

// Negative when the game has no measurement for this player.
int64_t ping_ms(uintptr_t row) {
    void* const latency = player_interface(row, offsets::PLAYER_LATENCY_ENTRY);
    if (!mem::vcall<bool>(latency, offsets::LATENCY_VT_MEASURED)) return -1;
    int64_t microseconds = 0;
    mem::vcall<int64_t*>(latency, offsets::LATENCY_VT_PING, &microseconds);
    return microseconds > 0 ? microseconds / kMicrosecondsPerMs : -1;
}

std::string ping_text(int64_t ping) { return std::to_string(ping) + " ms"; }

std::string player_name(uintptr_t row) {
    const auto* string = mem::vcall<const uintptr_t*>(
        player_interface(row, offsets::PLAYER_INFO_ENTRY), offsets::PLAYER_INFO_VT_NAME);
    return string && *string ? mem::read_string(*string + offsets::STRING_CHARS, kMaxNameLength)
                             : std::string();
}

void* name_label(uintptr_t row) {
    const uintptr_t user_info = mem::read<uintptr_t>(row + offsets::RESULT_ROW_USER_INFO);
    return user_info ? mem::read<void*>(user_info + offsets::USER_INFO_NAME_LABEL) : nullptr;
}

// Shows the ping where the game has its latency icon. Without a ping the icon stays.
bool show_in_ping_column(uintptr_t row, int64_t ping) {
    // The game shows another icon when the latency changes, so the text always goes with this one.
    void* const place = mem::read<void*>(row + offsets::RESULT_ROW_LATENCY_ICONS[0]);
    if (ping < 0) {
        game::ui::hide_text_instead(place);
        return false;
    }
    if (!game::ui::show_text_instead(place, name_label(row), ping_text(ping), kExtraLeft))
        return false;
    for (const uintptr_t icon : offsets::RESULT_ROW_LATENCY_ICONS)
        game::ui::set_visible(mem::read<void*>(row + icon), false);
    return true;
}

void hk_fill_row(uintptr_t row) {
    hookguard::Scope guard;
    o_fill_row(row);
    const bool    with_ping = features::result_ping::enabled;
    const int64_t ping      = with_ping ? ping_ms(row) : -1;
    const bool    in_column = show_in_ping_column(row, ping);
    if (!with_ping && !features::encounters::enabled) return;

    const std::string name = player_name(row);
    if (with_ping)
        logger::write("[result ping] %lld ms, name %s, %s\n", static_cast<long long>(ping),
                      name.empty() ? "missing" : "found",
                      in_column ? "in the ping column" : "not in the ping column");
    if (name.empty()) return;

    std::string details;
    if (ping >= 0 && !in_column) details += "  " + ping_text(ping);
    const std::string note = features::encounters::note(name);
    if (!note.empty()) details += "  (" + note + ")";
    if (!details.empty()) game::ui::set_text(name_label(row), name + details);
}

} // namespace

void features::result_ping::install_hook(uintptr_t base) {
    if (!game::text::can_make_strings(base)) {
        logger::write("[result ping] no usable string functions on this build\n");
        return;
    }
    s_hooked = hook::create("fill_result_row", base, offsets::FILL_RESULT_ROW_RVA, hk_fill_row,
                            &o_fill_row);
}

bool features::result_ping::available() { return s_hooked; }
