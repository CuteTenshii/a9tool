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
#include <map>
#include <optional>
#include <string>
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
bool    features::auto_upgrade::include_lent           = false;
bool    features::auto_upgrade::apply_parts            = false;
bool    features::auto_upgrade::part_rarities[PART_RARITY_COUNT] = { true, true, true };

namespace {

using namespace claim_request;
using game::garage::Part;
using game::garage::PartState;
using game::garage::Upgrade;
using game::garage::UpgradeState;
using features::auto_upgrade::Idle;

using UpgradeStat_t = int64_t(*)(void* service, const int32_t* car_id, uint8_t stat,
                                 const uint8_t* stage, void* callback);

constexpr const char* kStatNames[] = { "top speed", "acceleration", "handling", "nitro" };
static_assert(std::size(kStatNames) == features::auto_upgrade::STAT_COUNT);

using ApplyPart_t = int64_t(*)(void* service, const int32_t* car_id, uint8_t stat,
                               const uint8_t* tier, const int32_t* part_id, bool wildcard,
                               void* callback);

constexpr const char* kRarityNames[] = { "uncommon", "rare", "epic" };
static_assert(std::size(kRarityNames) == features::auto_upgrade::PART_RARITY_COUNT);
static_assert(features::auto_upgrade::PART_RARITY_COUNT == game::garage::PART_RARITY_COUNT);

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

struct PartCandidate {
    void*   car;
    int32_t id;
    int32_t rank;
    uint8_t stat;
    Part    part;

    uint64_t key() const {
        constexpr uint64_t kIsPart = 1ull << 63;
        return kIsPart | static_cast<uint64_t>(static_cast<uint32_t>(id)) << 24 |
               static_cast<uint64_t>(stat) << 20 | static_cast<uint64_t>(part.rarity) << 16 |
               static_cast<uint16_t>(part.applied);
    }
};

uintptr_t s_base            = 0;
bool      s_parts_available = false;

std::atomic<bool>    s_stopped{false};
std::atomic<int32_t> s_bought{0};
std::atomic<int32_t> s_parts{0};
std::atomic<int64_t> s_spent{0};
std::atomic<Idle>    s_idle{Idle::None};
std::atomic<int32_t> s_idle_price{0};
std::atomic<int32_t> s_idle_balance{0};

// Stage limits by car id. The list's own objects do not outlive it.
std::map<int32_t, uint8_t> s_lent;

// What the next summary notification covers.
int32_t s_run_bought = 0;
int32_t s_run_parts  = 0;
int64_t s_run_spent  = 0;

// Only one of them is set, by what the last request was for.
std::optional<Candidate>     s_pending_stage;
std::optional<PartCandidate> s_pending_part;
bool                         s_answered = false;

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

std::string count_of(int32_t count, const char* noun) {
    return std::to_string(count) + " " + noun + (count == 1 ? "" : "s");
}

void show_summary() {
    if (!s_run_bought && !s_run_parts) return;
    const std::string detail =
        features::auto_upgrade::describe(s_run_bought, s_run_parts, s_run_spent);
    logger::write("[upgrade] done: %s\n", detail.c_str());
    features::notify::push(features::notify::Kind::Info, "Cars upgraded", detail.c_str());
    s_run_bought = 0;
    s_run_parts  = 0;
    s_run_spent  = 0;
}

void add_spent(int32_t price) {
    s_spent += price;
    s_run_spent += price;
}

void stop(const char* notice) {
    s_stopped = true;
    features::notify::push(features::notify::Kind::Warning, "Auto-upgrade stopped", notice);
}

// The game changes the car before the server answers, so the car alone proves nothing.
void check_stage(const Candidate& sent, bool usable) {
    Upgrade now{};
    if (usable &&
        game::garage::next_upgrade(sent.car, sent.stat, now) != UpgradeState::Unreadable &&
        now.stage > sent.upgrade.stage) {
        ++s_bought;
        ++s_run_bought;
        add_spent(sent.upgrade.price);
        return;
    }
    logger::write("[upgrade] car %d, %s was not raised from stage %u, stopping\n", sent.id,
                  kStatNames[sent.stat], sent.upgrade.stage);
    stop("The game refused an upgrade");
}

void check_part(const PartCandidate& sent, bool usable) {
    Part now{};
    if (usable &&
        game::garage::next_part(sent.car, sent.stat, sent.part.rarity, now) !=
            PartState::Unreadable &&
        now.applied > sent.part.applied) {
        ++s_parts;
        ++s_run_parts;
        add_spent(sent.part.price);
        return;
    }
    logger::write("[upgrade] car %d, %s: the %s part was not applied, stopping\n", sent.id,
                  kStatNames[sent.stat], kRarityNames[sent.part.rarity]);
    stop("The game refused an import part");
}

void check_answer(const std::vector<void*>& cars) {
    const auto usable = [&](void* car) {
        return s_request.accepted() && std::find(cars.begin(), cars.end(), car) != cars.end();
    };
    if (s_pending_stage) check_stage(*s_pending_stage, usable(s_pending_stage->car));
    if (s_pending_part) check_part(*s_pending_part, usable(s_pending_part->car));
    s_pending_stage.reset();
    s_pending_part.reset();
}

bool matches_filters(void* car) {
    using namespace features::auto_upgrade;
    const uint8_t car_class = game::garage::car_class(car);
    if (car_class >= CLASS_COUNT || !classes[car_class]) return false;

    void* const car_stats = game::garage::car_stats(car);
    if (!car_stats) return false;
    // A car still to be built from parts can have no stars yet.
    const int32_t stars = std::max(game::garage::stars(car_stats), MIN_STARS);
    if (stars < min_stars || stars > max_stars) return false;

    if (min_rank <= 0 && max_rank <= 0) return true;
    const int32_t rank = game::garage::rank(car_stats);
    return rank >= min_rank && (max_rank <= 0 || rank <= max_rank);
}

enum class Verdict { Buyable, Filtered, NoStage, StageFilter, OtherCurrency, Unreadable };

const char* text_of(Verdict verdict) {
    switch (verdict) {
        case Verdict::Buyable:       return "has a stage to buy";
        case Verdict::Filtered:      return "skipped, does not match the class, star or rank filter";
        case Verdict::NoStage:       return "skipped, no stage left that its stars allow";
        case Verdict::StageFilter:   return "skipped, reached the highest stage you set";
        case Verdict::OtherCurrency: return "skipped, its next stage is not sold for credits";
        case Verdict::Unreadable:    return "skipped, its upgrades could not be read";
    }
    return "";
}

void log_verdict(void* car, int32_t id, bool lent, Verdict verdict) {
    static std::map<int32_t, Verdict> s_logged;
    const auto [entry, added] = s_logged.try_emplace(id, verdict);
    if (!added && entry->second == verdict) return;
    entry->second = verdict;
    logger::write("[upgrade] car %d (%s)%s: %s\n", id, game::text::car_name(car).c_str(),
                  lent ? ", FREE TRY" : "", text_of(verdict));
}

Verdict judge_stage(UpgradeState state, const Upgrade& upgrade) {
    using features::auto_upgrade::max_stage;
    if (state == UpgradeState::Unreadable) return Verdict::Unreadable;
    if (state == UpgradeState::Unavailable) return Verdict::NoStage;
    if (upgrade.currency != offsets::CURRENCY_CREDITS || upgrade.price <= 0)
        return Verdict::OtherCurrency;
    if (max_stage > 0 && upgrade.stage >= max_stage) return Verdict::StageFilter;
    return Verdict::Buyable;
}

Verdict judge_car(void* car, int32_t id, std::optional<uint8_t> lent_limit, Candidate& cheapest) {
    using namespace features::auto_upgrade;
    if (!matches_filters(car)) return Verdict::Filtered;
    Verdict verdict = Verdict::NoStage;
    for (uint8_t stat = 0; stat < STAT_COUNT; ++stat) {
        if (!stats[stat]) continue;
        Upgrade       upgrade{};
        const auto    state = game::garage::next_upgrade(car, stat, upgrade, lent_limit);
        const Verdict stage = judge_stage(state, upgrade);
        if (stage == Verdict::Buyable) {
            verdict = stage;
            if (!cheapest.car || upgrade.price < cheapest.upgrade.price)
                cheapest = { car, id, stat, upgrade };
        } else if (verdict == Verdict::NoStage) {
            verdict = stage;
        }
    }
    return verdict;
}

// Returns how many cars match, and the cheapest stage among them.
int find_cheapest(const std::vector<void*>& cars, Candidate& cheapest) {
    int matching = 0;
    for (void* car : cars) {
        if (!car) continue;
        const bool owned = game::garage::is_owned(car);
        if (!owned && (!features::auto_upgrade::include_lent || s_lent.empty())) continue;
        const int32_t          id = game::garage::car_id(car);
        std::optional<uint8_t> lent_limit;
        if (!owned) {
            const auto lent = s_lent.find(id);
            if (lent == s_lent.end()) continue;
            lent_limit = lent->second;
        }
        const Verdict verdict = judge_car(car, id, lent_limit, cheapest);
        log_verdict(car, id, !owned, verdict);
        if (verdict != Verdict::Filtered) ++matching;
    }
    return matching;
}

enum class PartVerdict { Ready, NoSlot, NoPart, OtherCurrency, Unreadable };

const char* text_of(PartVerdict verdict) {
    switch (verdict) {
        case PartVerdict::Ready:         return "has an import part to apply";
        case PartVerdict::NoSlot:        return "no free slot for an import part at its stages";
        case PartVerdict::NoPart:        return "free slots, but you have no import part for them";
        case PartVerdict::OtherCurrency: return "its import parts do not cost credits";
        case PartVerdict::Unreadable:    return "its import parts could not be read";
    }
    return "";
}

void log_part_verdict(void* car, int32_t id, PartVerdict verdict) {
    static std::map<int32_t, PartVerdict> s_logged;
    const auto [entry, added] = s_logged.try_emplace(id, verdict);
    if (!added && entry->second == verdict) return;
    entry->second = verdict;
    logger::write("[upgrade] car %d (%s): %s\n", id, game::text::car_name(car).c_str(),
                  text_of(verdict));
}

PartVerdict judge_part(PartState state, const Part& part) {
    switch (state) {
        case PartState::Unreadable: return PartVerdict::Unreadable;
        case PartState::NoSlot:     return PartVerdict::NoSlot;
        case PartState::NoPart:     return PartVerdict::NoPart;
        case PartState::Ready:      break;
    }
    return part.currency == offsets::CURRENCY_CREDITS && part.price > 0
               ? PartVerdict::Ready
               : PartVerdict::OtherCurrency;
}

// Sets the car's cheapest part.
PartVerdict find_part(void* car, std::optional<PartCandidate>& cheapest) {
    using namespace features::auto_upgrade;
    PartVerdict verdict = PartVerdict::NoSlot;
    for (uint8_t stat = 0; stat < STAT_COUNT; ++stat) {
        for (uint8_t rarity = 0; rarity < PART_RARITY_COUNT; ++rarity) {
            if (!stats[stat] || !part_rarities[rarity]) continue;
            Part              part{};
            const PartVerdict slot =
                judge_part(game::garage::next_part(car, stat, rarity, part), part);
            if (slot == PartVerdict::Ready) {
                verdict = slot;
                if (!cheapest || part.price < cheapest->part.price)
                    cheapest = PartCandidate{ car, 0, 0, stat, part };
            } else if (verdict == PartVerdict::NoSlot) {
                verdict = slot;
            }
        }
    }
    return verdict;
}

// Cars share uncommon and rare parts, so the car with the highest rank gets them.
std::optional<PartCandidate> choose_part(const std::vector<void*>& cars) {
    std::optional<PartCandidate> best;
    if (!features::auto_upgrade::apply_parts || !s_parts_available) return best;
    for (void* car : cars) {
        if (!car || !game::garage::is_owned(car) || !matches_filters(car)) continue;
        std::optional<PartCandidate> found;
        const int32_t                id = game::garage::car_id(car);
        log_part_verdict(car, id, find_part(car, found));
        if (!found) continue;
        found->id   = id;
        found->rank = game::garage::rank(game::garage::car_stats(car));
        if (!best || found->rank > best->rank) best = found;
    }
    return best;
}

void log_matching(int cars) {
    static int s_last = -1;
    if (cars == s_last) return;
    s_last = cars;
    logger::write("[upgrade] cars that match the filters: %d\n", cars);
}

void set_idle(Idle idle, int32_t price = 0, int32_t balance = 0) {
    const bool changed = s_idle != idle || s_idle_price != price || s_idle_balance != balance;
    s_idle_price   = price;
    s_idle_balance = balance;
    s_idle         = idle;
    if (!changed) return;
    if (idle == Idle::CreditLimit)
        logger::write("[upgrade] waiting: the next upgrade costs %d, balance %d, keeping %d\n", price,
                      balance, features::auto_upgrade::keep_credits);
    if (idle == Idle::NoBalance) logger::write("[upgrade] the credits could not be read\n");
}

bool is_affordable(int32_t price, const features::wallet::Balance& credits) {
    return static_cast<int64_t>(credits.real) - price >= features::auto_upgrade::keep_credits;
}

void* find_service(void* provider, uintptr_t slot, uintptr_t rva) {
    void* service = car_service(provider, slot, rva);
    if (!service) {
        static bool s_logged = false;
        log_once(s_logged, "request service");
    }
    return service;
}

void buy_stage(void* provider, const Candidate& next, int32_t balance) {
    void* service = find_service(provider, offsets::CAR_SERVICE_VT_UPGRADE_STAT,
                                 offsets::UPGRADE_STAT_RVA);
    if (!service || !s_request.begin(next.key())) return;

    s_pending_stage = next;
    logger::write("[upgrade] car %d (%s), %s from stage %u for %d credits, balance %d\n", next.id,
                  game::text::car_name(next.car).c_str(), kStatNames[next.stat],
                  next.upgrade.stage, next.upgrade.price, balance);
    CallbackRef callback{ &s_callback, {} };
    reinterpret_cast<UpgradeStat_t>(s_base + offsets::UPGRADE_STAT_RVA)(
        service, &next.id, next.stat, &next.upgrade.stage, &callback);
}

void apply_part(void* provider, const PartCandidate& next, int32_t balance) {
    void* service =
        find_service(provider, offsets::CAR_SERVICE_VT_APPLY_PART, offsets::APPLY_PART_RVA);
    if (!service || !s_request.begin(next.key())) return;

    s_pending_part = next;
    logger::write("[upgrade] car %d (%s, rank %d), %s: %s part %d into tier %u for %d credits, "
                  "balance %d\n",
                  next.id, game::text::car_name(next.car).c_str(), next.rank,
                  kStatNames[next.stat], kRarityNames[next.part.rarity], next.part.id,
                  next.part.tier, next.part.price, balance);
    constexpr bool kWildcard = false;
    CallbackRef    callback{ &s_callback, {} };
    reinterpret_cast<ApplyPart_t>(s_base + offsets::APPLY_PART_RVA)(
        service, &next.id, next.stat, &next.part.tier, &next.part.id, kWildcard, &callback);
}

} // namespace

void features::auto_upgrade::init(uintptr_t base) {
    if (!offsets::UPGRADE_STAT_RVA ||
        !mem::is_executable_address(base, base + offsets::UPGRADE_STAT_RVA)) {
        logger::write("[upgrade] no usable request on this build\n");
        return;
    }
    s_base            = base;
    s_parts_available = offsets::APPLY_PART_RVA &&
                        mem::is_executable_address(base, base + offsets::APPLY_PART_RVA);
    if (!s_parts_available) logger::write("[upgrade] no usable part request on this build\n");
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

    Candidate stage{};
    const int matching = find_cheapest(cars, stage);
    log_matching(matching);
    const std::optional<PartCandidate> part = choose_part(cars);
    features::wallet::Balance          credits{};
    if (!stage.car && !part) {
        set_idle(matching ? Idle::NothingToBuy : Idle::NoCars);
    } else if (!features::wallet::read_credits(provider, credits)) {
        set_idle(Idle::NoBalance);
    } else if (stage.car && is_affordable(stage.upgrade.price, credits)) {
        set_idle(Idle::None);
        buy_stage(provider, stage, credits.real);
        return;
    } else if (part && is_affordable(part->part.price, credits)) {
        set_idle(Idle::None);
        apply_part(provider, *part, credits.real);
        return;
    } else {
        set_idle(Idle::CreditLimit, stage.car ? stage.upgrade.price : part->part.price,
                 credits.real);
    }
    show_summary();
}

void features::auto_upgrade::note_lent_cars(void* screen) {
    if (!s_base) return;
    for (const game::garage::LentCar& car : game::garage::read_lent_cars(screen)) {
        const auto [entry, added] = s_lent.try_emplace(car.id, car.stage_limit);
        if (!added && entry->second == car.stage_limit) continue;
        entry->second = car.stage_limit;
        logger::write("[upgrade] car %d is a FREE TRY car, its stars allow stage %u\n", car.id,
                      car.stage_limit);
    }
}

std::string features::auto_upgrade::describe(int32_t stages, int32_t parts, int64_t spent) {
    std::string text;
    if (stages) text = count_of(stages, "stage");
    if (stages && parts) text += " and ";
    if (parts) text += count_of(parts, "import part");
    return text + " for " + std::to_string(spent) + " credits";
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
    return { s_bought.load(), s_parts.load(),      s_spent.load(),       s_stopped.load(),
             s_idle.load(),   s_idle_price.load(), s_idle_balance.load() };
}

bool features::auto_upgrade::available() { return s_base != 0 && features::claims::available(); }

bool features::auto_upgrade::parts_available() { return s_parts_available; }
