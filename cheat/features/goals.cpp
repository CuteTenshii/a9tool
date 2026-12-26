#include "features.h"
#include "../game/career.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <vector>

bool features::goals::enabled = false;

namespace {

enum class ConditionState : int32_t { Undecided = 0, Completed = 1, Failed = 2 };

struct StateList {
    ConditionState* begin;
    ConditionState* end;
    ConditionState* capacity;
};

enum class ConditionType : uint8_t { Finish = 0, Position = 1, Stat = 2 };
enum class Comparison : uint8_t { AtMost = 0, AtLeast = 1 };

struct Condition {
    uint8_t       subject; // must win (Finish), highest accepted position, or the stat id
    Comparison    comparison;
    uint8_t       pad_02[2];
    uint32_t      threshold;
    uint8_t       pad_08[0x10];
    ConditionType type;
    uint8_t       pad_19[7];
};
static_assert(offsetof(Condition, threshold) == 0x04);
static_assert(offsetof(Condition, type) == 0x18);
static_assert(sizeof(Condition) == 0x20);

struct Goal {
    const Condition* begin;
    const Condition* end;
    const Condition* capacity;
    int32_t          id;
};
static_assert(sizeof(Goal) == 0x20);

using GoalMet_t      = bool(*)(void* race_result, const void* goal);
using LiveStates_t   = StateList*(*)(StateList* out, void* race, void* racer, void* stats,
                                     const void* conditions, int32_t kind);
using CareerStart_t  = int64_t(*)(void* service, const int32_t* event_id, const int32_t* car_id,
                                  int32_t option, void* callback);
using CareerFinish_t = int64_t(*)(void* service, const int32_t* attempt_id, uint8_t* stats,
                                  void* opponents, void* token, void* callback);

GoalMet_t      o_goal_met      = nullptr;
LiveStates_t   o_live_states   = nullptr;
CareerStart_t  o_career_start  = nullptr;
CareerFinish_t o_career_finish = nullptr;
bool           s_hooked        = false;

constexpr int32_t kNoEvent = -1;

std::atomic<void*>   s_game_modes{nullptr};
std::atomic<int32_t> s_event_id{kNoEvent};

bool hk_goal_met(void* race_result, const void* goal) {
    hookguard::Scope guard;
    const bool met     = o_goal_met(race_result, goal);
    const bool verdict = met || features::goals::enabled;
    logger::write("[goals] end of race: goal %p really %s, reported %s\n", goal,
                  met ? "met" : "missed", verdict ? "met" : "missed");
    return verdict;
}

StateList* hk_live_states(StateList* out, void* race, void* racer, void* stats,
                          const void* conditions, int32_t kind) {
    hookguard::Scope guard;
    StateList* states = o_live_states(out, race, racer, stats, conditions, kind);
    if (!features::goals::enabled) return states;

    for (ConditionState* s = states->begin; s != states->end; ++s)
        *s = ConditionState::Completed;

    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        logger::write("[goals] race display: %d condition(s) shown as completed\n",
                      static_cast<int>(states->end - states->begin));
    }
    return states;
}

// Empty unless range is a readable vector with a believable number of items.
template<typename T>
std::vector<T> copy_items(const T* begin, const T* end) {
    constexpr ptrdiff_t kMaxItems = 16;
    if (!begin || end <= begin || end - begin > kMaxItems) return {};
    std::vector<T> items(static_cast<size_t>(end - begin));
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(begin), items.data(), items.size() * sizeof(T)))
        return {};
    return items;
}

std::vector<Condition> conditions_of(void* event) {
    uintptr_t   handle     = 0;
    uintptr_t   definition = 0;
    const Goal* range[2]   = {};
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(event) + offsets::EVENT_DEFINITION, &handle,
                        sizeof(handle)) ||
        !mem::safe_read(handle, &definition, sizeof(definition)) ||
        !mem::safe_read(definition + offsets::EVENT_DEFINITION_GOALS, range, sizeof(range)))
        return {};

    std::vector<Condition> all;
    for (const Goal& goal : copy_items(range[0], range[1]))
        for (const Condition& c : copy_items(goal.begin, goal.end)) {
            logger::write("[goals] goal %d wants: type=%d subject=%d comparison=%d threshold=%u\n",
                          goal.id, static_cast<int>(c.type), c.subject,
                          static_cast<int>(c.comparison), c.threshold);
            all.push_back(c);
        }
    return all;
}

std::vector<Condition> conditions_of_event(int32_t event_id) {
    std::vector<Condition> conditions;
    bool       found = false;
    const bool known = game::career::for_each_event(s_game_modes.load(), [&](void* event) {
        int32_t id = 0;
        mem::vcall<void*>(event, offsets::EVENT_VT_ID, &id);
        if (id != event_id) return true;
        found      = true;
        conditions = conditions_of(event);
        return false;
    });
    if (!found)
        logger::write("[goals] career event %d not found, career %s\n", event_id,
                      known ? "read fully" : "not recognised");
    return conditions;
}

void satisfy_position(uint8_t* stats, uint8_t worst_accepted) {
    uint8_t* field = stats + offsets::RACE_STATS_POSITION;
    if (*field != 0 && *field <= worst_accepted) return;
    logger::write("[goals] position %d reported as %d\n", *field, worst_accepted);
    *field = worst_accepted;
}

// The byte that says whether a race of this mode was won, or null when it has none.
uint8_t* won_flag(uint8_t* stats) {
    const uint8_t mode = stats[offsets::RACE_STATS_MODE_TYPE];
    if (!stats[offsets::RACE_STATS_MODE_PRESENT] || mode == offsets::RACE_MODE_CLASSIC ||
        mode >= offsets::RACE_MODE_COUNT)
        return nullptr;
    return stats + offsets::RACE_STATS_MODE + offsets::RACE_MODE_WON_OFFSETS[mode];
}

void satisfy_win(uint8_t* stats, uint8_t* won) {
    if (!won) {
        satisfy_position(stats, 1);
        return;
    }
    if (*won) return;
    logger::write("[goals] race mode %d reported as won\n", stats[offsets::RACE_STATS_MODE_TYPE]);
    *won = 1;
}

void satisfy_stat(uint8_t* stats, const Condition& c) {
    const uintptr_t offset = c.subject < offsets::RACE_STAT_COUNT
                                 ? offsets::RACE_STAT_OFFSETS[c.subject] : 0;
    if (!offset) {
        logger::write("[goals] stat %d has no known field, left as it is\n", c.subject);
        return;
    }

    const bool     is_time = c.subject >= offsets::RACE_STAT_FIRST_TIME &&
                                    c.subject <= offsets::RACE_STAT_LAST_TIME;
    const uint32_t wanted = is_time ? c.threshold * 1000 : c.threshold;
    uint32_t       real   = 0;
    memcpy(&real, stats + offset, sizeof(real));

    const bool met = c.comparison == Comparison::AtMost ? real <= wanted : real >= wanted;
    if (met) return;
    logger::write("[goals] stat %d: %u reported as %u\n", c.subject, real, wanted);
    memcpy(stats + offset, &wanted, sizeof(wanted));
}

int64_t hk_career_start(void* service, const int32_t* event_id, const int32_t* car_id,
                        int32_t option, void* callback) {
    hookguard::Scope guard;
    s_event_id = *event_id;
    logger::write("[goals] career event %d started\n", *event_id);
    features::farm::race_started(*event_id, *car_id);
    return o_career_start(service, event_id, car_id, option, callback);
}

int64_t hk_career_finish(void* service, const int32_t* attempt_id, uint8_t* stats,
                         void* opponents, void* token, void* callback) {
    hookguard::Scope guard;
    const int32_t                event_id   = s_event_id.load();
    const std::vector<Condition> conditions = conditions_of_event(event_id);
    logger::write("[goals] career event %d finished: position=%d, %d known condition(s), %s\n",
                  event_id, stats[offsets::RACE_STATS_POSITION],
                  static_cast<int>(conditions.size()),
                  features::goals::enabled ? "completing them" : "reporting real stats");

    uint8_t real_stats[offsets::RACE_STATS_PLAIN_SIZE];
    memcpy(real_stats, stats, sizeof(real_stats));
    uint8_t* const won      = won_flag(stats);
    const uint8_t  real_won = won ? *won : 0;
    if (features::goals::enabled) {
        if (conditions.empty()) satisfy_position(stats, 1);
        for (const Condition& c : conditions) {
            if (c.type == ConditionType::Position)
                satisfy_position(stats, c.subject);
            else if (c.type == ConditionType::Stat)
                satisfy_stat(stats, c);
            else if (c.type == ConditionType::Finish) {
                if (c.subject != 0) satisfy_win(stats, won);
            } else
                logger::write("[goals] condition type %d is about the car, not the race stats\n",
                              static_cast<int>(c.type));
        }
    }
    const int64_t result = o_career_finish(service, attempt_id, stats, opponents, token, callback);
    memcpy(stats, real_stats, sizeof(real_stats));
    if (won) *won = real_won;
    features::farm::race_finished();
    return result;
}

} // namespace

void features::goals::install_hook(uintptr_t base) {
    hook::create("goal_met", base, offsets::GOAL_MET_RVA, hk_goal_met, &o_goal_met);
    hook::create("goal_live_states", base, offsets::GOAL_LIVE_STATES_RVA, hk_live_states,
                 &o_live_states);
    hook::create("career_start", base, offsets::CAREER_START_RACE_RVA, hk_career_start,
                 &o_career_start);
    s_hooked = hook::create("career_finish", base, offsets::CAREER_FINISH_RACE_RVA,
                            hk_career_finish, &o_career_finish);
}

void features::goals::set_game_modes(void* game_modes) { s_game_modes = game_modes; }

bool features::goals::available() { return s_hooked; }
