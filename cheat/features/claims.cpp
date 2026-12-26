#include "features.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <vector>

bool features::claims::enabled = false;

namespace {

constexpr int32_t kDailyClaimable   = 2;
constexpr int32_t kComboClaimable   = 1;
constexpr int32_t kMissionClaimable = 1;
constexpr int8_t  kMissionSlots     = 32;
constexpr size_t  kMaxDailyTasks    = 32;

// How long a request that changed nothing waits before it is sent again.
constexpr ULONGLONG kRetryMs = 60000;

struct ByteList {
    const uint8_t* begin;
    const uint8_t* end;
    const uint8_t* capacity;
};

using UpdateBadge_t      = int64_t(*)(uint8_t* menu);
using DestroyProvider_t  = void(*)(void* provider);
using ClaimDaily_t       = int64_t(*)(void* service, const ByteList* ids, uint8_t with_combo, void* callback);
using ClaimAllMissions_t = int64_t(*)(void* service, void* callback);

UpdateBadge_t      o_update_badge       = nullptr;
DestroyProvider_t  o_destroy_provider   = nullptr;
ClaimDaily_t       s_claim_daily        = nullptr;
ClaimAllMissions_t s_claim_all_missions = nullptr;
bool               s_hooked             = false;
uintptr_t          s_base               = 0;

std::atomic<void*> s_provider{nullptr};
std::atomic<DWORD> s_game_thread{0};

template<typename R, typename... Args>
R vcall(void* object, uintptr_t slot, Args... args) {
    void* const* vtable = *static_cast<void* const* const*>(object);
    return reinterpret_cast<R(*)(void*, Args...)>(vtable[slot / sizeof(void*)])(object, args...);
}

// These getters all write a pointer through their first argument.
template<typename... Args>
void* get_object(void* object, uintptr_t slot, Args... args) {
    void* out = nullptr;
    vcall<void*>(object, slot, &out, args...);
    return out;
}

class Request {
public:
    explicit Request(const char* name) : name_(name) {}

    // False while one is in flight, or when the same one was sent a moment ago.
    bool begin(uint64_t key) {
        const ULONGLONG now = GetTickCount64();
        if (now < retry_at_ && (in_flight_ || key == key_)) return false;
        in_flight_ = true;
        key_       = key;
        retry_at_  = now + kRetryMs;
        return true;
    }

    void finish(bool accepted) {
        in_flight_ = false;
        logger::write("[claims] %s: %s\n", name_, accepted ? "claimed" : "refused");
    }

private:
    const char* name_;
    uint64_t    key_       = 0;
    ULONGLONG   retry_at_  = 0;
    bool        in_flight_ = false;
};

Request s_daily("daily goals");
Request s_missions("challenges");

void claim_ready();

// Stands in for the game's callback object. The game moves and destroys the one it is
// given; these are static and hold no state, so both do nothing.
struct Callback {
    const void* const* vtable;
    Request*           request;
};

void callback_invoke(Callback* self, const uint8_t* result) {
    hookguard::Scope guard;
    self->request->finish(result[offsets::CLAIM_RESULT_ACCEPTED] != 0);
    if (GetCurrentThreadId() == s_game_thread.load()) claim_ready();
}
Callback* callback_move(Callback* self, void** storage, size_t) {
    *storage = nullptr;
    return self;
}
bool callback_is_empty(const Callback*) { return false; }
void callback_destroy(Callback*, int32_t) {}

const void* const kCallbackVtable[] = {
    reinterpret_cast<const void*>(callback_invoke),
    reinterpret_cast<const void*>(callback_move),
    reinterpret_cast<const void*>(callback_is_empty),
    reinterpret_cast<const void*>(callback_destroy),
};

Callback s_daily_callback{ kCallbackVtable, &s_daily };
Callback s_missions_callback{ kCallbackVtable, &s_missions };

struct CallbackRef {
    Callback* callback;
    void*     storage[5];
};

void* services_of(void* provider) {
    void* root = mem::read<void*>(reinterpret_cast<uintptr_t>(provider) + offsets::PROVIDER_ROOT);
    return get_object(root, offsets::ROOT_VT_SERVICES);
}

void claim_daily_goals(void* provider) {
    void* model = get_object(provider, offsets::PROVIDER_VT_DAILY);

    void** range[2] = {};
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(model) + offsets::DAILY_TASKS, range, sizeof(range)) ||
        range[1] < range[0] || static_cast<size_t>(range[1] - range[0]) > kMaxDailyTasks)
        return;

    std::vector<uint8_t> ids;
    for (void** task = range[0]; task != range[1]; ++task)
        if (vcall<int32_t>(*task, offsets::DAILY_TASK_VT_STATE) == kDailyClaimable)
            ids.push_back(vcall<uint8_t>(*task, offsets::DAILY_TASK_VT_ID));

    // Same choice as the game's own buttons: without the "claim all" perk, the combo
    // goes alone and goals go one at a time.
    const bool combo = vcall<int32_t>(model, offsets::DAILY_VT_COMBO_STATE) == kComboClaimable;
    if (!vcall<bool>(model, offsets::DAILY_VT_CAN_CLAIM_ALL)) {
        if (combo) ids.clear();
        else if (ids.size() > 1) ids.resize(1);
    }
    if (ids.empty() && !combo) return;

    uint64_t key = combo ? 1ULL << 63 : 0;
    char     line[128] = {};
    int      used      = 0;
    for (const uint8_t id : ids) {
        key |= 1ULL << (id % 63);
        used += snprintf(line + used, sizeof(line) - used, " %d", id);
    }
    if (!s_daily.begin(key)) return;

    logger::write("[claims] claiming daily goals:%s%s\n", line, combo ? " + goal combo" : "");
    const ByteList list{ ids.data(), ids.data() + ids.size(), ids.data() + ids.size() };
    CallbackRef    callback{ &s_daily_callback, {} };
    s_claim_daily(get_object(services_of(provider), offsets::SERVICES_VT_DAILY), &list, combo, &callback);
}

void claim_missions(void* provider) {
    void*    model = get_object(provider, offsets::PROVIDER_VT_MISSIONS);
    uint64_t ready = 0;
    for (int8_t slot = 0; slot < kMissionSlots; ++slot) {
        void* mission = get_object(model, offsets::MISSIONS_VT_SLOT, slot);
        if (mission && vcall<int32_t>(mission, offsets::MISSION_VT_STATE) == kMissionClaimable)
            ready |= 1ULL << slot;
    }
    if (!ready || !s_missions.begin(ready)) return;

    logger::write("[claims] claiming challenges, slots 0x%llx\n", static_cast<unsigned long long>(ready));
    CallbackRef callback{ &s_missions_callback, {} };
    s_claim_all_missions(get_object(services_of(provider), offsets::SERVICES_VT_MISSIONS), &callback);
}

void claim_ready() {
    void* provider = s_provider.load();
    if (!features::claims::enabled || !provider) return;
    claim_daily_goals(provider);
    claim_missions(provider);
}

bool is_provider(const void* object) {
    uintptr_t vtable = 0;
    const bool known = mem::safe_read(reinterpret_cast<uintptr_t>(object), &vtable, sizeof(vtable)) &&
                       vtable == s_base + offsets::PROVIDER_VTABLE_RVA;

    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        logger::write("[claims] main menu provider %p %s\n", object, known ? "found" : "not recognised");
    }
    return known;
}

int64_t hk_update_badge(uint8_t* menu) {
    hookguard::Scope guard;
    const int64_t result = o_update_badge(menu);
    s_game_thread = GetCurrentThreadId();
    void* provider = mem::read<void*>(reinterpret_cast<uintptr_t>(menu) + offsets::MENU_PROVIDER);
    s_provider     = is_provider(provider) ? provider : nullptr;
    claim_ready();
    return result;
}

void hk_destroy_provider(void* provider) {
    hookguard::Scope guard;
    void* expected = provider;
    s_provider.compare_exchange_strong(expected, nullptr);
    o_destroy_provider(provider);
}

} // namespace

void features::claims::install_hook(uintptr_t base) {
    if (!mem::is_executable_address(base, base + offsets::CLAIM_DAILY_TASKS_RVA) ||
        !mem::is_executable_address(base, base + offsets::CLAIM_ALL_MISSIONS_RVA)) {
        logger::write("[claims] no usable claim functions on this build\n");
        return;
    }
    s_base               = base;
    s_claim_daily        = reinterpret_cast<ClaimDaily_t>(base + offsets::CLAIM_DAILY_TASKS_RVA);
    s_claim_all_missions = reinterpret_cast<ClaimAllMissions_t>(base + offsets::CLAIM_ALL_MISSIONS_RVA);

    // Without the destructor hook the saved provider could dangle, so it comes first.
    s_hooked = hook::create("destroy_provider", base, offsets::DESTROY_PROVIDER_RVA,
                            hk_destroy_provider, &o_destroy_provider) &&
               hook::create("update_badge", base, offsets::UPDATE_REWARD_BADGE_RVA,
                            hk_update_badge, &o_update_badge);
}

void features::claims::stop() { s_provider = nullptr; }

bool features::claims::available() { return s_hooked; }
