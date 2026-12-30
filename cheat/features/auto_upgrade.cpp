#include "features.h"
#include "claim_request.h"
#include "notify.h"
#include "../game/garage.h"
#include "../game/text.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <vector>

bool    features::auto_upgrade::enabled                = false;
bool    features::auto_upgrade::classes[CLASS_COUNT]   = { true, true, true, true, true };
bool    features::auto_upgrade::stats[STAT_COUNT]      = { true, true, true, true };
int32_t features::auto_upgrade::min_stars              = MIN_STARS;
int32_t features::auto_upgrade::max_stars              = MAX_STARS;
int32_t features::auto_upgrade::min_rank               = 0;
int32_t features::auto_upgrade::max_rank               = 0;
int32_t features::auto_upgrade::max_stage              = 0;
int32_t features::auto_upgrade::keep_credits           = 1000000;

namespace {

using namespace claim_request;
using game::garage::Upgrade;

using UpgradeStat_t = int64_t(*)(void* service, const int32_t* car_id, uint8_t stat,
                                 const uint8_t* stage, void* callback);

constexpr const char* kStatNames[] = { "top speed", "acceleration", "handling", "nitro" };
static_assert(std::size(kStatNames) == features::auto_upgrade::STAT_COUNT);

struct Candidate {
    void*   car;
    int32_t id;
    uint8_t stat;
    Upgrade upgrade;

    uint64_t key() const {
        return static_cast<uint64_t>(static_cast<uint32_t>(id)) << 16 |
               static_cast<uint64_t>(stat) << 8 | upgrade.stage;
    }
};

uintptr_t s_base = 0;

std::atomic<bool>    s_stopped{false};
std::atomic<int32_t> s_bought{0};
std::atomic<int64_t> s_spent{0};

// What the next summary notification covers.
int32_t s_run_bought = 0;
int64_t s_run_spent  = 0;

Candidate s_pending{};
bool      s_answered = false;

void on_answer() {
    s_answered = true;
    features::claims::claim_ready();
}

Request  s_request("Upgrade", on_answer, Request::NO_NOTICE);
Callback s_callback(&s_request);

void log_once(bool& logged, const char* what) {
    if (!logged) logger::write("[upgrade] %s not recognised, cars skipped\n", what);
    logged = true;
}

void show_summary() {
    if (!s_run_bought) return;
    char detail[96];
    snprintf(detail, sizeof(detail), "%d stage(s) for %lld credits", s_run_bought,
             static_cast<long long>(s_run_spent));
    logger::write("[upgrade] done: %s\n", detail);
    features::notify::push(features::notify::Kind::Info, "Cars upgraded", detail);
    s_run_bought = 0;
    s_run_spent  = 0;
}

// The game raises the stage before the server answers, so the stage alone proves nothing.
void check_answer(const std::vector<void*>& cars) {
    const auto car = std::find(cars.begin(), cars.end(), s_pending.car);
    Upgrade    now{};
    const bool raised = s_request.accepted() && car != cars.end() &&
                        game::garage::next_upgrade(*car, s_pending.stat, now) !=
                            game::garage::UpgradeState::Unreadable &&
                        now.stage > s_pending.upgrade.stage;
    if (raised) {
        ++s_bought;
        ++s_run_bought;
        s_spent += s_pending.upgrade.price;
        s_run_spent += s_pending.upgrade.price;
        return;
    }
    logger::write("[upgrade] car %d, %s was not raised from stage %u, stopping\n", s_pending.id,
                  kStatNames[s_pending.stat], s_pending.upgrade.stage);
    s_stopped = true;
    features::notify::push(features::notify::Kind::Warning, "Auto-upgrade stopped",
                           "The game refused an upgrade");
}

bool matches_filters(void* car) {
    using namespace features::auto_upgrade;
    const uint8_t car_class = game::garage::car_class(car);
    if (car_class >= CLASS_COUNT || !classes[car_class]) return false;

    void* const car_stats = game::garage::car_stats(car);
    if (!car_stats) return false;
    const int32_t stars = game::garage::stars(car_stats);
    if (stars < min_stars || stars > max_stars) return false;

    if (min_rank <= 0 && max_rank <= 0) return true;
    const int32_t rank = game::garage::rank(car_stats);
    return rank >= min_rank && (max_rank <= 0 || rank <= max_rank);
}

// Returns how many cars match, and the cheapest stage among them.
int find_cheapest(const std::vector<void*>& cars, Candidate& cheapest) {
    using namespace features::auto_upgrade;
    int matching = 0;
    for (void* car : cars) {
        if (!car || !game::garage::is_owned(car) || !matches_filters(car)) continue;
        ++matching;
        for (uint8_t stat = 0; stat < STAT_COUNT; ++stat) {
            if (!stats[stat]) continue;
            Upgrade upgrade{};
            if (game::garage::next_upgrade(car, stat, upgrade) !=
                    game::garage::UpgradeState::Ready ||
                upgrade.currency != offsets::CURRENCY_CREDITS || upgrade.price <= 0 ||
                (max_stage > 0 && upgrade.stage >= max_stage))
                continue;
            if (!cheapest.car || upgrade.price < cheapest.upgrade.price)
                cheapest = { car, game::garage::car_id(car), stat, upgrade };
        }
    }
    return matching;
}

void log_matching(int cars) {
    static int s_last = -1;
    if (cars == s_last) return;
    s_last = cars;
    logger::write("[upgrade] owned cars that match the filters: %d\n", cars);
}

} // namespace

void features::auto_upgrade::init(uintptr_t base) {
    if (!offsets::UPGRADE_STAT_RVA ||
        !mem::is_executable_address(base, base + offsets::UPGRADE_STAT_RVA)) {
        logger::write("[upgrade] no usable request on this build\n");
        return;
    }
    s_base = base;
}

void features::auto_upgrade::claim_ready(void* provider) {
    if (!s_base || s_request.waiting() || (!enabled && !s_answered)) return;

    std::vector<void*> cars;
    if (!game::garage::read_cars(provider, cars)) {
        static bool s_logged = false;
        log_once(s_logged, "garage");
        return;
    }
    if (s_answered) {
        s_answered = false;
        check_answer(cars);
    }
    if (!enabled || s_stopped) {
        show_summary();
        return;
    }

    Candidate next{};
    log_matching(find_cheapest(cars, next));
    features::wallet::Balance credits{};
    if (!next.car || !features::wallet::read_credits(provider, credits) ||
        static_cast<int64_t>(credits.real) - next.upgrade.price < keep_credits) {
        show_summary();
        return;
    }

    void* service =
        car_service(provider, offsets::CAR_SERVICE_VT_UPGRADE_STAT, offsets::UPGRADE_STAT_RVA);
    if (!service) {
        static bool s_logged = false;
        log_once(s_logged, "request service");
        return;
    }
    if (!s_request.begin(next.key())) return;

    s_pending = next;
    logger::write("[upgrade] car %d (%s), %s from stage %u for %d credits, balance %d\n", next.id,
                  game::text::car_name(next.car).c_str(), kStatNames[next.stat],
                  next.upgrade.stage, next.upgrade.price, credits.real);
    CallbackRef callback{ &s_callback, {} };
    reinterpret_cast<UpgradeStat_t>(s_base + offsets::UPGRADE_STAT_RVA)(
        service, &next.id, next.stat, &next.upgrade.stage, &callback);
}

void features::auto_upgrade::resume() { s_stopped = false; }

void features::auto_upgrade::clamp_filters() {
    min_stars    = std::clamp(min_stars, MIN_STARS, MAX_STARS);
    max_stars    = std::clamp(max_stars, min_stars, MAX_STARS);
    min_rank     = std::max(min_rank, 0);
    max_rank     = std::max(max_rank, 0);
    max_stage    = std::max(max_stage, 0);
    keep_credits = std::max(keep_credits, 0);
}

features::auto_upgrade::Status features::auto_upgrade::status() {
    return { s_bought.load(), s_spent.load(), s_stopped.load() };
}

bool features::auto_upgrade::available() { return s_base != 0 && features::claims::available(); }
