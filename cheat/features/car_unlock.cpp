#include "car_unlock.h"
#include "claim_request.h"
#include "claims.h"
#include "wallet.h"
#include "../game/garage.h"
#include "../game/optional.h"
#include "../game/text.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <map>
#include <string>
#include <vector>

bool features::car_unlock::enabled = false;

namespace {

using namespace claim_request;
using mem::vcall;

constexpr ULONGLONG kRetryAfterMs = 10 * 60 * 1000;

using BuyCar_t = int64_t(*)(void* service, const int32_t* car_id, void* callback);

struct Candidate {
    void*   car;
    int32_t id;
    int32_t owned;
    int32_t needed;
};

uintptr_t s_base = 0;

Request  s_request("Car unlock", features::claims::claim_ready, "Car unlocked");
Callback s_callback(&s_request);

std::map<int32_t, ULONGLONG> s_retry_at;

// The same check as the game's "ready to unlock" label. A car without a blueprint price may be
// sold for credits or tokens, and the request would buy it.
bool can_unlock(void* car, Candidate& out) {
    if (!car || game::garage::is_owned(car) || vcall<bool>(car, offsets::LISTED_CAR_VT_PART_READY))
        return false;

    game::OptionalInt needed{};
    vcall<void*>(car, offsets::LISTED_CAR_VT_UNLOCK_BLUEPRINTS, &needed);
    if (!needed.present || needed.value <= 0) return false;

    void* stats = game::garage::car_stats(car);
    if (!stats) return false;
    const int32_t owned = game::garage::blueprints(stats);
    if (owned < needed.value) return false;

    out = { car, game::garage::car_id(car), owned, needed.value };
    return true;
}

void log_state(int cars, int ready) {
    static int s_last_cars  = -1;
    static int s_last_ready = -1;
    if (cars == s_last_cars && ready == s_last_ready) return;
    s_last_cars  = cars;
    s_last_ready = ready;
    logger::write("[car unlock] cars: %d, ready to unlock: %d\n", cars, ready);
}

} // namespace

void features::car_unlock::init(uintptr_t base) {
    if (!offsets::BUY_CAR_RVA || !mem::is_executable_address(base, base + offsets::BUY_CAR_RVA)) {
        logger::write("[car unlock] no usable request on this build\n");
        return;
    }
    s_base = base;
}

void features::car_unlock::claim_ready(void* provider) {
    if (!s_base) return;
    if (s_request.take_answer()) {
        features::wallet::log_balances("car unlock", provider, "after");
    }
    if (!enabled) return;

    std::vector<void*> cars;
    if (!game::garage::read_cars(provider, cars)) {
        static bool s_logged = false;
        log_unrecognised(s_logged, "car unlock", "garage", "cars");
        return;
    }

    const ULONGLONG now = GetTickCount64();
    Candidate       next{};
    int             ready = 0;
    for (void* car : cars) {
        Candidate candidate{};
        if (!can_unlock(car, candidate)) continue;
        ++ready;
        if (!next.car && now >= s_retry_at[candidate.id]) next = candidate;
    }
    log_state(static_cast<int>(cars.size()), ready);
    if (!next.car) return;

    void* service = car_service(provider, offsets::CAR_SERVICE_VT_BUY, offsets::BUY_CAR_RVA);
    if (!service) {
        static bool s_logged = false;
        log_unrecognised(s_logged, "car unlock", "request service", "cars");
        return;
    }
    const std::string name = game::text::car_name(next.car);
    if (!s_request.begin(static_cast<uint32_t>(next.id), name)) return;

    s_retry_at[next.id] = now + kRetryAfterMs;
    logger::write("[car unlock] car %d (%s) with %d of %d blueprints\n", next.id, name.c_str(),
                  next.owned, next.needed);
    // An unlock should cost blueprints only, so the log has to show any other cost.
    features::wallet::log_balances("car unlock", provider, "before");
    CallbackRef callback{ &s_callback, {} };
    reinterpret_cast<BuyCar_t>(s_base + offsets::BUY_CAR_RVA)(service, &next.id, &callback);
}

bool features::car_unlock::available() { return s_base != 0 && features::claims::available(); }
