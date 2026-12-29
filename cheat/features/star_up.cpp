#include "features.h"
#include "claim_request.h"
#include "../game/text.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <map>
#include <vector>

bool features::star_up::enabled = false;

namespace {

using namespace claim_request;
using mem::vcall;

constexpr ULONGLONG kRetryAfterMs = 10 * 60 * 1000;

// Far above any real count; stops a walk over a vector that is not one.
constexpr ptrdiff_t kMaxCars = 4096;

using StarUp_t = int64_t(*)(void* service, const int32_t* car_id, const uint8_t* tier,
                            void* callback);

using ShowNews_t = void*(*)(uintptr_t rewards, void* out);
using AddNews_t  = void*(*)(void* context, void* list, const void* car_ids, int32_t kind);

bool s_sending = false;

struct OptionalInt {
    int32_t value;
    bool    present;
};

struct Candidate {
    void*   car;
    int32_t id;
    int32_t owned;
    int32_t needed;
    uint8_t tier;

    // Changes with every star, so the next one of the same car counts as a new request.
    uint64_t key() const {
        return static_cast<uint64_t>(static_cast<uint32_t>(id)) << 32 | static_cast<uint32_t>(needed);
    }
};

uintptr_t s_base = 0;

StarUp_t o_star_up = nullptr;

// Runs for the garage's STAR UP button too, so both can be compared in the log.
int64_t hk_star_up(void* service, const int32_t* car_id, const uint8_t* tier, void* callback) {
    hookguard::Scope guard;
    logger::write("[star up] request for car %d, tier %u, from %s\n", *car_id, *tier,
                  s_sending ? "the tool" : "the game");
    return o_star_up(service, car_id, tier, callback);
}

ShowNews_t o_show_news = nullptr;
AddNews_t  o_add_news  = nullptr;

bool skips_popup() { return features::star_up::enabled && features::star_up::available(); }

void* hk_show_news(uintptr_t rewards, void* out) {
    hookguard::Scope guard;
    if (!skips_popup()) return o_show_news(rewards, out);

    // The caller owns the vector, so it only looks empty during the call.
    const uintptr_t first = rewards + offsets::CAR_NEWS_STAR_UPS;
    const uintptr_t last  = first + sizeof(uintptr_t);
    const uintptr_t end   = mem::read<uintptr_t>(last);
    if (end != mem::read<uintptr_t>(first)) logger::write("[star up] skipped the popup\n");
    mem::write(last, mem::read<uintptr_t>(first));
    void* const result = o_show_news(rewards, out);
    mem::write(last, end);
    return result;
}

void* hk_add_news(void* context, void* list, const void* car_ids, int32_t kind) {
    hookguard::Scope guard;
    if (kind != offsets::CAR_NEWS_KIND_STAR_UP || !skips_popup())
        return o_add_news(context, list, car_ids, kind);
    const auto ids = reinterpret_cast<uintptr_t>(car_ids);
    if (mem::read<uintptr_t>(ids) != mem::read<uintptr_t>(ids + sizeof(uintptr_t)))
        logger::write("[star up] skipped the popup of a reward\n");
    return nullptr;
}

bool s_answered = false;
void on_answer() {
    s_answered = true;
    features::claims::claim_ready();
}

Request  s_request("Star-up", on_answer, "Car starred up");
Callback s_callback(&s_request);

std::map<uint64_t, ULONGLONG> s_retry_at;

void log_once(bool& logged, const char* what) {
    if (!logged) logger::write("[star up] %s not recognised, cars skipped\n", what);
    logged = true;
}

void log_credits(void* provider, const char* when) {
    features::wallet::Balance credits{};
    if (features::wallet::read_credits(provider, credits))
        logger::write("[star up] credits %s: %d\n", when, credits.real);
}

bool read_cars(void* provider, std::vector<void*>& cars) {
    void* garage = get_object(provider, offsets::PROVIDER_VT_WALLETS);
    void** range[2] = {};
    if (!mem::has_vtable(garage, s_base + offsets::GARAGE_VTABLE_RVA) ||
        !mem::safe_read(reinterpret_cast<uintptr_t>(garage) + offsets::GARAGE_CARS, range,
                        sizeof(range)) ||
        range[1] < range[0] || range[1] - range[0] > kMaxCars)
        return false;
    cars.assign(range[0], range[1]);
    return true;
}

// The same check as the garage's "cards left to star up" label.
bool can_star_up(void* car, Candidate& out) {
    if (!car || !vcall<bool>(car, offsets::LISTED_CAR_VT_OWNED)) return false;
    void* stats = get_object(car, offsets::LISTED_CAR_VT_STATS);
    if (!stats || vcall<bool>(stats, offsets::CAR_STATS_VT_NO_BLUEPRINTS)) return false;

    OptionalInt needed{};
    vcall<void*>(stats, offsets::CAR_STATS_VT_BLUEPRINTS_NEEDED, &needed);
    if (!needed.present || needed.value <= 0) return false;
    int32_t owned = 0;
    vcall<void*>(stats, offsets::CAR_STATS_VT_BLUEPRINTS, &owned);
    if (owned < needed.value) return false;

    int32_t id = 0;
    uint8_t tier[24] = {};  // as much room as the game leaves; the request reads one byte
    vcall<void*>(stats, offsets::CAR_STATS_VT_STAR_UP_TIER, tier);
    out = { car, *vcall<int32_t*>(car, offsets::LISTED_CAR_VT_ID, &id), owned, needed.value, tier[0] };
    return true;
}

void log_state(int cars, int ready) {
    static int s_last_cars  = -1;
    static int s_last_ready = -1;
    if (cars == s_last_cars && ready == s_last_ready) return;
    s_last_cars  = cars;
    s_last_ready = ready;
    logger::write("[star up] cars: %d, ready to star up: %d\n", cars, ready);
}

void* car_service(void* provider) {
    void* service = get_object(services_of(provider), offsets::SERVICES_VT_CARS);
    if (service && mem::read<uintptr_t>(mem::read<uintptr_t>(reinterpret_cast<uintptr_t>(service)) +
                                        offsets::CAR_SERVICE_VT_STAR_UP) ==
                       s_base + offsets::STAR_UP_RVA)
        return service;

    static bool s_logged = false;
    log_once(s_logged, "request service");
    return nullptr;
}

} // namespace

void features::star_up::init(uintptr_t base) {
    if (!offsets::STAR_UP_RVA || !mem::is_executable_address(base, base + offsets::STAR_UP_RVA)) {
        logger::write("[star up] no usable request on this build\n");
        return;
    }
    s_base = base;
    hook::create("star_up", base, offsets::STAR_UP_RVA, hk_star_up, &o_star_up);
    hook::create("show_car_news", base, offsets::SHOW_CAR_NEWS_RVA, hk_show_news, &o_show_news);
    hook::create("add_car_news", base, offsets::ADD_CAR_NEWS_RVA, hk_add_news, &o_add_news);
}

void features::star_up::claim_ready(void* provider) {
    if (!s_base) return;
    if (s_answered) {
        s_answered = false;
        log_credits(provider, "after");
    }
    if (!enabled) return;

    std::vector<void*> cars;
    if (!read_cars(provider, cars)) {
        static bool s_logged = false;
        log_once(s_logged, "garage");
        return;
    }

    const ULONGLONG now = GetTickCount64();
    Candidate       next{};
    int             ready = 0;
    for (void* car : cars) {
        Candidate candidate{};
        if (!can_star_up(car, candidate)) continue;
        ++ready;
        if (!next.car && now >= s_retry_at[candidate.key()]) next = candidate;
    }
    log_state(static_cast<int>(cars.size()), ready);
    if (!next.car) return;

    void* service = car_service(provider);
    if (!service) return;
    const std::string name = game::text::car_name(next.car);
    if (!s_request.begin(next.key(), name)) return;

    s_retry_at[next.key()] = now + kRetryAfterMs;
    logger::write("[star up] car %d (%s) with %d of %d blueprints, tier %u\n", next.id,
                  name.c_str(), next.owned, next.needed, next.tier);
    log_credits(provider, "before");
    CallbackRef callback{ &s_callback, {} };
    s_sending = true;
    reinterpret_cast<StarUp_t>(s_base + offsets::STAR_UP_RVA)(service, &next.id, &next.tier,
                                                               &callback);
    s_sending = false;
}

bool features::star_up::available() { return s_base != 0 && features::claims::available(); }
