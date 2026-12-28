#include "features.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <string>

bool features::result_ping::enabled = false;

namespace {

using FillRow_t       = void(*)(uintptr_t row);
using CreateString_t  = void(*)(void* strings, const char* text, uintptr_t* out);
using ReleaseString_t = void(*)(uintptr_t* string);

// Longer than any player name; stops a read of something that is not a text.
constexpr size_t  kMaxNameLength     = 127;
constexpr int64_t kMicrosecondsPerMs = 1000;

FillRow_t o_fill_row = nullptr;
uintptr_t s_base     = 0;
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

std::string player_name(uintptr_t row) {
    const auto* string = mem::vcall<const uintptr_t*>(
        player_interface(row, offsets::PLAYER_INFO_ENTRY), offsets::PLAYER_INFO_VT_NAME);
    return string && *string ? mem::read_string(*string + offsets::STRING_CHARS, kMaxNameLength)
                             : std::string();
}

void show_name(uintptr_t row, const std::string& text) {
    const uintptr_t user_info = mem::read<uintptr_t>(row + offsets::RESULT_ROW_USER_INFO);
    const uintptr_t label =
        user_info ? mem::read<uintptr_t>(user_info + offsets::USER_INFO_NAME_LABEL) : 0;
    const uintptr_t holder  = mem::read<uintptr_t>(s_base + offsets::STRING_DB_RVA);
    void* const     strings = holder ? mem::read<void*>(holder) : nullptr;
    if (!label || !strings) return;

    uintptr_t string = 0;
    reinterpret_cast<CreateString_t>(s_base + offsets::CREATE_STRING_RVA)(strings, text.c_str(),
                                                                          &string);
    mem::vcall<void>(reinterpret_cast<void*>(label), offsets::LABEL_VT_SET_TEXT, &string);
    reinterpret_cast<ReleaseString_t>(s_base + offsets::RELEASE_STRING_RVA)(&string);
}

void hk_fill_row(uintptr_t row) {
    hookguard::Scope guard;
    o_fill_row(row);
    if (!features::result_ping::enabled) return;

    const int64_t     ping = ping_ms(row);
    const std::string name = player_name(row);
    logger::write("[result ping] %lld ms, name %s\n", static_cast<long long>(ping),
                  name.empty() ? "missing" : "found");
    if (ping >= 0 && !name.empty()) show_name(row, name + "  " + std::to_string(ping) + " ms");
}

} // namespace

void features::result_ping::install_hook(uintptr_t base) {
    if (!mem::is_executable_address(base, base + offsets::CREATE_STRING_RVA) ||
        !mem::is_executable_address(base, base + offsets::RELEASE_STRING_RVA)) {
        logger::write("[result ping] no usable string functions on this build\n");
        return;
    }
    s_base   = base;
    s_hooked = hook::create("fill_result_row", base, offsets::FILL_RESULT_ROW_RVA, hk_fill_row,
                            &o_fill_row);
}

bool features::result_ping::available() { return s_hooked; }
