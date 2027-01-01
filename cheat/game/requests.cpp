#include "requests.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/memory.h"
#include <cstring>
#include <string>

namespace {

using game::requests::Event;
using game::requests::Race;

using QueueRequest_t = int64_t*(*)(void* service, uintptr_t* request);
using CareerStart_t  = int64_t(*)(void* service, const int32_t* event_id, const int32_t* car_id,
                                  int32_t option, void* callback);
using EventStart_t   = int64_t(*)(void* service, const void* event_id, const int32_t* car_id,
                                  int32_t option, void* callback);
using VaultStart_t   = int64_t(*)(void* service, const int32_t* event_id, const int32_t* stage_id,
                                  const int32_t* car_id, int32_t option, void* callback);
using FinishRace_t   = int64_t(*)(void* service, const int32_t* attempt_id, uint8_t* stats,
                                  void* opponents, void* token, void* callback);

constexpr size_t kMaxNameLength = 63;

QueueRequest_t o_queue_request = nullptr;

CareerStart_t o_career_start  = nullptr;
FinishRace_t  o_career_finish = nullptr;
EventStart_t  o_event_start   = nullptr;
FinishRace_t  o_event_finish  = nullptr;
VaultStart_t  o_vault_start   = nullptr;
FinishRace_t  o_vault_finish  = nullptr;
bool          s_hooked        = false;
bool          s_vault_hooked  = false;

game::requests::Callbacks s_callbacks{};

std::string name_of(uintptr_t request) {
    uintptr_t name = 0;
    if (!request || !mem::safe_read(request + offsets::REQUEST_NAME, &name, sizeof(name)) || !name)
        return {};
    return mem::read_string(name + offsets::STRING_CHARS, kMaxNameLength);
}

void report(const std::string& name) {
    // Every kind of race has its own cancel request, and the names share this ending.
    if (name.ends_with("CancelRace")) s_callbacks.sent(Event::RaceCancelled);
    if (name == "MultiplayerSeriesStartMatchmaking")
        s_callbacks.sent(Event::MatchmakingStarted);
    else if (name == "MultiplayerSeriesCancelMatchmaking" || name == "MultiplayerSeriesCancelRace")
        s_callbacks.sent(Event::MatchmakingCancelled);
    else if (name == "MultiplayerSeriesStartRace")
        s_callbacks.sent(Event::RaceStarted);
    else if (name == "MultiplayerSeriesFinishRace")
        s_callbacks.sent(Event::RaceFinished);
    else if (name == "MultiplayerSeriesClaimRewards" ||
             name == "MultiplayerSeriesClaimSkippedMilestones")
        s_callbacks.sent(Event::RewardsClaimed);
}

int64_t* hk_queue_request(void* service, uintptr_t* request) {
    hookguard::Scope guard;
    const std::string name = request ? name_of(*request) : std::string();
    if (!name.empty()) {
        logger::write("[request] %s\n", name.c_str());
        report(name);
    }
    return o_queue_request(service, request);
}

int64_t hk_career_start(void* service, const int32_t* event_id, const int32_t* car_id,
                        int32_t option, void* callback) {
    hookguard::Scope guard;
    if (!s_callbacks.race_starting({ Race::Career, event_id, 0, *car_id, option, callback }))
        return 0;
    return o_career_start(service, event_id, car_id, option, callback);
}

int64_t hk_event_start(void* service, const void* event_id, const int32_t* car_id,
                       int32_t option, void* callback) {
    hookguard::Scope guard;
    if (!s_callbacks.race_starting({ Race::DailyEvent, event_id, 0, *car_id, option, callback }))
        return 0;
    return o_event_start(service, event_id, car_id, option, callback);
}

int64_t hk_vault_start(void* service, const int32_t* event_id, const int32_t* stage_id,
                       const int32_t* car_id, int32_t option, void* callback) {
    hookguard::Scope guard;
    if (!s_callbacks.race_starting(
            { Race::SpecialEvent, event_id, *stage_id, *car_id, option, callback }))
        return 0;
    return o_vault_start(service, event_id, stage_id, car_id, option, callback);
}

// The game goes on using the stats after the request, so they are put back.
int64_t send_finish(FinishRace_t send, Race race, void* service, const int32_t* attempt_id,
                    uint8_t* stats, void* opponents, void* token, void* callback) {
    uint8_t real_stats[offsets::RACE_STATS_PLAIN_SIZE];
    memcpy(real_stats, stats, sizeof(real_stats));
    uint8_t* const won      = game::requests::won_flag(stats);
    const uint8_t  real_won = won ? *won : 0;

    const game::requests::Finish finish{ race, *attempt_id, stats };
    s_callbacks.race_finishing(finish);
    const int64_t result = send(service, attempt_id, stats, opponents, token, callback);
    memcpy(stats, real_stats, sizeof(real_stats));
    if (won) *won = real_won;
    s_callbacks.race_finished(finish);
    return result;
}

int64_t hk_career_finish(void* service, const int32_t* attempt_id, uint8_t* stats,
                         void* opponents, void* token, void* callback) {
    hookguard::Scope guard;
    return send_finish(o_career_finish, Race::Career, service, attempt_id, stats, opponents, token,
                       callback);
}

int64_t hk_event_finish(void* service, const int32_t* attempt_id, uint8_t* stats,
                        void* opponents, void* token, void* callback) {
    hookguard::Scope guard;
    return send_finish(o_event_finish, Race::DailyEvent, service, attempt_id, stats, opponents,
                       token, callback);
}

int64_t hk_vault_finish(void* service, const int32_t* attempt_id, uint8_t* stats,
                        void* opponents, void* token, void* callback) {
    hookguard::Scope guard;
    return send_finish(o_vault_finish, Race::SpecialEvent, service, attempt_id, stats, opponents,
                       token, callback);
}

} // namespace

void game::requests::install_hooks(uintptr_t base, const Callbacks& callbacks) {
    s_callbacks = callbacks;
    hook::create("career_start", base, offsets::CAREER_START_RACE_RVA, hk_career_start,
                 &o_career_start);
    s_hooked = hook::create("career_finish", base, offsets::CAREER_FINISH_RACE_RVA,
                            hk_career_finish, &o_career_finish);
    hook::create("event_start", base, offsets::EVENT_START_RACE_RVA, hk_event_start,
                 &o_event_start);
    hook::create("event_finish", base, offsets::EVENT_FINISH_RACE_RVA, hk_event_finish,
                 &o_event_finish);
    s_vault_hooked = hook::create("vault_start", base, offsets::VAULT_START_RACE_RVA,
                                  hk_vault_start, &o_vault_start) &&
                     hook::create("vault_finish", base, offsets::VAULT_FINISH_RACE_RVA,
                                  hk_vault_finish, &o_vault_finish);
    hook::create("queue_request", base, offsets::QUEUE_REQUEST_RVA, hk_queue_request,
                 &o_queue_request);
}

bool game::requests::available() { return s_hooked; }

bool game::requests::special_events_available() { return s_vault_hooked; }

uint8_t* game::requests::won_flag(uint8_t* stats) {
    const uint8_t mode = stats[offsets::RACE_STATS_MODE_TYPE];
    if (!stats[offsets::RACE_STATS_MODE_PRESENT] || mode == offsets::RACE_MODE_CLASSIC ||
        mode >= offsets::RACE_MODE_COUNT)
        return nullptr;
    return stats + offsets::RACE_STATS_MODE + offsets::RACE_MODE_WON_OFFSETS[mode];
}
