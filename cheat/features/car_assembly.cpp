#include "features.h"
#include "claim_request.h"
#include "../game/garage.h"
#include "../game/text.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <map>
#include <optional>
#include <string>
#include <vector>

bool features::car_assembly::enabled = false;

namespace {

using namespace claim_request;

constexpr ULONGLONG kRetryAfterMs = 10 * 60 * 1000;

using Assemble_t = int64_t(*)(void* service, const int32_t* car_id, void* callback);

struct Candidate {
    void*                          car;
    int32_t                        id;
    game::garage::AssemblyProgress progress;

    // Changes with every part, so the next one of the same car counts as a new request.
    uint64_t key() const {
        return static_cast<uint64_t>(static_cast<uint32_t>(id)) << 32 |
               static_cast<uint32_t>(progress.assembled);
    }
};

uintptr_t s_base = 0;

bool s_answered = false;
void on_answer() {
    s_answered = true;
    features::claims::claim_ready();
}

Request  s_request("Car part", on_answer, "Car part assembled");
Callback s_callback(&s_request);

std::map<uint64_t, ULONGLONG> s_retry_at;

void log_once(bool& logged, const char* what) {
    if (!logged) logger::write("[car assembly] %s not recognised, cars skipped\n", what);
    logged = true;
}

// Assembling should be free, so the log has to show it if it ever is not.
void log_balances(void* provider, const char* when) {
    features::wallet::Balance credits{}, tokens{};
    if (features::wallet::read_credits(provider, credits) &&
        features::wallet::read_tokens(provider, tokens))
        logger::write("[car assembly] %s: %d credits, %d tokens\n", when, credits.real,
                      tokens.real);
}

void log_ready(int ready) {
    static int s_last = -1;
    if (ready == s_last) return;
    s_last = ready;
    logger::write("[car assembly] cars with a part ready: %d\n", ready);
}

} // namespace

void features::car_assembly::init(uintptr_t base) {
    if (!offsets::ASSEMBLE_PART_RVA || !offsets::FIND_PROFILE_CAR_RVA ||
        !mem::is_executable_address(base, base + offsets::ASSEMBLE_PART_RVA) ||
        !mem::is_executable_address(base, base + offsets::FIND_PROFILE_CAR_RVA)) {
        logger::write("[car assembly] no usable request on this build\n");
        return;
    }
    s_base = base;
}

void features::car_assembly::claim_ready(void* provider) {
    if (!s_base) return;
    if (s_answered) {
        s_answered = false;
        log_balances(provider, "after");
    }
    if (!enabled) return;

    std::vector<void*> cars;
    if (!game::garage::read_cars(provider, cars)) {
        static bool s_logged = false;
        log_once(s_logged, "garage");
        return;
    }

    const ULONGLONG now = GetTickCount64();
    Candidate       next{};
    int             ready = 0;
    for (void* car : cars) {
        if (!car || !game::garage::is_part_ready(car)) continue;
        const auto progress = game::garage::assembly_progress(car);
        if (!progress) continue;
        ++ready;
        const Candidate candidate{ car, game::garage::car_id(car), *progress };
        if (!next.car && now >= s_retry_at[candidate.key()]) next = candidate;
    }
    log_ready(ready);
    if (!next.car) return;

    void* service =
        car_service(provider, offsets::CAR_SERVICE_VT_ASSEMBLE, offsets::ASSEMBLE_PART_RVA);
    if (!service) {
        static bool s_logged = false;
        log_once(s_logged, "request service");
        return;
    }
    const std::string name = game::text::car_name(next.car);
    if (!s_request.begin(next.key(), name)) return;

    s_retry_at[next.key()] = now + kRetryAfterMs;
    logger::write("[car assembly] car %d (%s) with %d blueprints, %d of them assembled\n", next.id,
                  name.c_str(), next.progress.blueprints, next.progress.assembled);
    log_balances(provider, "before");
    CallbackRef callback{ &s_callback, {} };
    reinterpret_cast<Assemble_t>(s_base + offsets::ASSEMBLE_PART_RVA)(service, &next.id, &callback);
}

bool features::car_assembly::available() { return s_base != 0 && features::claims::available(); }
