#include "player_profile.h"
#include "features.h"
#include "notify.h"
#include "../game/menus.h"
#include "../game/screens.h"
#include "../game/text.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <cstring>
#include <mutex>

namespace {

using OpenProfile_t   = void*(*)(void* router, void* result, void** user, const int32_t* origin);
using DestroyResult_t = void(*)(void* result);

struct Credential {
    int32_t   type;
    uintptr_t value; // string*
};

struct alignas(16) ProfileResult {
    uint8_t bytes[offsets::PROFILE_RESULT_SIZE];
};

// Longer than any screen takes to open or close.
constexpr ULONGLONG kMaxWaitMs = 3000;

OpenProfile_t   s_open           = nullptr;
DestroyResult_t s_destroy_result = nullptr;
uintptr_t       s_base           = 0;

std::mutex  s_mutex;
std::string s_requested; // empty for none
ULONGLONG   s_requested_at = 0;

uintptr_t context_getter(uintptr_t router) {
    uintptr_t vtable = 0, getter = 0;
    return mem::safe_read(router, &vtable, sizeof(vtable)) &&
                   mem::safe_read(vtable + offsets::ROUTER_VT_CONTEXT, &getter, sizeof(getter))
               ? getter : 0;
}

// Virtual bases are called through a stub that corrects `this` and jumps to the real function:
// movsxd rax, [rcx-4]; sub rcx, rax; sub rcx, N (often); jmp. 0 for any other code.
uintptr_t behind_adjusting_jump(uintptr_t function) {
    constexpr uint8_t kAdjust[] = { 0x48, 0x63, 0x41, 0xfc, 0x48, 0x2b, 0xc8 };
    uint8_t           code[19]{};
    if (!mem::safe_read(function, code, sizeof(code)) ||
        memcmp(code, kAdjust, sizeof(kAdjust)) != 0)
        return 0;
    size_t at = sizeof(kAdjust);
    if (code[at] == 0x48 && code[at + 1] == 0x81 && code[at + 2] == 0xe9) at += 7;
    else if (code[at] == 0x48 && code[at + 1] == 0x83 && code[at + 2] == 0xe9) at += 4;
    if (code[at] != 0xe9) return 0;
    int32_t distance = 0;
    memcpy(&distance, code + at + 1, sizeof(distance));
    return function + at + 5 + distance;
}

uintptr_t router_of(void* screen) {
    const uintptr_t object = reinterpret_cast<uintptr_t>(screen);
    const uintptr_t fixed  = object + offsets::SCREEN_ROUTER;
    if (context_getter(fixed) == s_base + offsets::ROUTER_CONTEXT_RVA) return fixed;

    uintptr_t bases  = 0;
    int32_t   offset = 0;
    if (!mem::safe_read(object + offsets::SCREEN_BASES, &bases, sizeof(bases)) ||
        !mem::safe_read(bases + offsets::SCREEN_BASES_ROUTER, &offset, sizeof(offset)))
        return 0;
    const uintptr_t router = object + offsets::SCREEN_BASES + offset;
    return behind_adjusting_jump(context_getter(router)) ==
                   s_base + offsets::BASE_ROUTER_CONTEXT_RVA
               ? router : 0;
}

void* users_of(void* screen) {
    uintptr_t context = 0;
    void*     users   = nullptr;
    const bool known  =
        mem::safe_read(reinterpret_cast<uintptr_t>(screen) + offsets::SCREEN_CONTEXT, &context,
                       sizeof(context)) &&
        mem::safe_read(context + offsets::CONTEXT_USERS, &users, sizeof(users)) &&
        mem::has_vtable(users, s_base + offsets::USERS_VTABLE_RVA);
    return known ? users : nullptr;
}

void* find_user(void* users, const std::string& id) {
    const game::text::String string(id);
    if (!string.get()) return nullptr;
    const Credential credential{ offsets::CREDENTIAL_FEDERATION, string.get() };
    void*            user = nullptr;
    mem::vcall<void**>(users, offsets::USERS_VT_GET, &user, &credential);
    return user;
}

bool open_over(void* screen, const std::string& id) {
    const uintptr_t router = router_of(screen);
    void* const     users  = users_of(screen);
    void*           user   = router && users ? find_user(users, id) : nullptr;
    if (!user) {
        logger::write("[profile] screen vt=+0x%llx cannot open it: router %s, users %s\n",
                      static_cast<unsigned long long>(
                          mem::read<uintptr_t>(reinterpret_cast<uintptr_t>(screen)) - s_base),
                      router ? "found" : "unknown", users ? "found" : "unknown");
        return false;
    }
    logger::write("[profile] opening\n");
    const int32_t origin = offsets::PROFILE_ORIGIN_LEADERBOARD;
    ProfileResult result{};
    s_open(reinterpret_cast<void*>(router), &result, &user, &origin);
    s_destroy_result(&result);
    logger::write("[profile] closed\n");
    return true;
}

} // namespace

void features::player_profile::init(uintptr_t base) {
    s_base = base;
    if (!game::text::can_make_strings(base) ||
        !mem::is_executable_address(base, base + offsets::OPEN_PROFILE_RVA) ||
        !mem::is_executable_address(base, base + offsets::DESTROY_PROFILE_RESULT_RVA)) {
        logger::write("[profile] not available on this build\n");
        return;
    }
    s_destroy_result =
        reinterpret_cast<DestroyResult_t>(base + offsets::DESTROY_PROFILE_RESULT_RVA);
    s_open = reinterpret_cast<OpenProfile_t>(base + offsets::OPEN_PROFILE_RVA);
}

features::player_profile::State features::player_profile::state() {
    if (!s_open || !game::screens::available()) return State::Unavailable;
    if (farm::enabled()) return State::FarmRunning;
    if (!game::menus::open()) return State::NotInMenus;
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_requested.empty() ? State::Ready : State::Opening;
}

void features::player_profile::request(const std::string& user) {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_requested    = user;
    s_requested_at = GetTickCount64();
}

void features::player_profile::tick() {
    std::string id;
    bool        expired = false;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_requested.empty()) return;
        id      = s_requested;
        expired = GetTickCount64() - s_requested_at > kMaxWaitMs;
    }
    const bool  allowed = state() == State::Opening;
    const game::screens::Screen* const front = allowed ? game::screens::front() : nullptr;
    void* const screen = front ? front->object : nullptr;
    if (allowed && !screen && !expired) return;
    {
        // Cleared first: this function runs again while the profile is open.
        std::lock_guard<std::mutex> lock(s_mutex);
        s_requested.clear();
    }
    if (screen && open_over(screen, id)) return;
    if (!screen) logger::write("[profile] cancelled, no screen to open it from\n");
    notify::push(notify::Kind::Warning, "Profile not opened", "Try again from another menu");
}
