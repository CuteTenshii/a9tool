#include "features.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <windows.h>
#include <cstddef>
#include <cstring>
#include <unordered_map>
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
    uint8_t       subject; // highest accepted position, or the stat id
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

using GoalMet_t      = bool(*)(void* race_result, const void* goal);
using LiveStates_t   = StateList*(*)(StateList* out, void* race, void* racer, void* stats,
                                     const void* conditions, int32_t kind);
using ShowFlag_t     = int64_t(*)(void* widget, void** goal, void* condition, uint8_t completed);
using CareerFinish_t = int64_t(*)(void* service, const int32_t* race_id, uint8_t* stats,
                                  void* opponents, void* token, void* callback);
using Definition_t   = uint8_t*(*)(void* goal);
using RaceId_t       = const int32_t*(*)(void* goal, void* out);

GoalMet_t      o_goal_met      = nullptr;
LiveStates_t   o_live_states   = nullptr;
ShowFlag_t     o_show_flag     = nullptr;
CareerFinish_t o_career_finish = nullptr;
bool           s_hooked        = false;

SRWLOCK                                             s_lock = SRWLOCK_INIT;
std::unordered_map<int32_t, std::vector<Condition>> s_career_conditions;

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

void remember_conditions(void* goal) {
    constexpr size_t kMaxConditions = 16;

    void* const* vtable = *static_cast<void* const* const*>(goal);
    uint8_t id_storage[16] = {};
    const int32_t race_id = *reinterpret_cast<RaceId_t>(
        vtable[offsets::GOAL_VT_RACE_ID / sizeof(void*)])(goal, id_storage);
    const uint8_t* definition = reinterpret_cast<Definition_t>(
        vtable[offsets::GOAL_VT_DEFINITION / sizeof(void*)])(goal);

    const Condition* range[2] = {};
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(definition) + offsets::RACE_DEF_CONDITIONS,
                        range, sizeof(range)) || range[1] <= range[0])
        return;
    const size_t count = static_cast<size_t>(range[1] - range[0]);
    if (count > kMaxConditions) return;

    std::vector<Condition> conditions(count);
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(range[0]), conditions.data(),
                        count * sizeof(Condition)))
        return;

    AcquireSRWLockExclusive(&s_lock);
    const bool is_new = s_career_conditions.insert_or_assign(race_id, conditions).second;
    ReleaseSRWLockExclusive(&s_lock);

    if (!is_new) return;
    for (const Condition& c : conditions)
        logger::write("[goals] race %d wants: type=%d subject=%d comparison=%d threshold=%u\n",
                      race_id, static_cast<int>(c.type), c.subject,
                      static_cast<int>(c.comparison), c.threshold);
}

int64_t hk_show_flag(void* widget, void** goal, void* condition, uint8_t completed) {
    hookguard::Scope guard;
    if (goal && *goal) remember_conditions(*goal);
    return o_show_flag(widget, goal, condition, completed);
}

void satisfy_position(uint8_t* stats, uint8_t worst_accepted) {
    uint8_t* field = stats + offsets::RACE_STATS_POSITION;
    if (*field != 0 && *field <= worst_accepted) return;
    logger::write("[goals] position %d reported as %d\n", *field, worst_accepted);
    *field = worst_accepted;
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

int64_t hk_career_finish(void* service, const int32_t* race_id, uint8_t* stats,
                         void* opponents, void* token, void* callback) {
    hookguard::Scope guard;
    std::vector<Condition> conditions;
    AcquireSRWLockShared(&s_lock);
    const auto known = s_career_conditions.find(*race_id);
    if (known != s_career_conditions.end()) conditions = known->second;
    ReleaseSRWLockShared(&s_lock);

    logger::write("[goals] career race %d finished: position=%d, %d known condition(s), %s\n",
                  *race_id, stats[offsets::RACE_STATS_POSITION],
                  static_cast<int>(conditions.size()),
                  features::goals::enabled ? "completing them" : "reporting real stats");

    uint8_t real_stats[offsets::RACE_STATS_PLAIN_SIZE];
    memcpy(real_stats, stats, sizeof(real_stats));
    if (features::goals::enabled) {
        if (conditions.empty()) satisfy_position(stats, 1);
        for (const Condition& c : conditions) {
            if (c.type == ConditionType::Position)
                satisfy_position(stats, c.subject);
            else if (c.type == ConditionType::Stat)
                satisfy_stat(stats, c);
            else if (c.type != ConditionType::Finish)
                logger::write("[goals] condition type %d is about the car, not the race stats\n",
                              static_cast<int>(c.type));
        }
    }
    const int64_t result = o_career_finish(service, race_id, stats, opponents, token, callback);
    memcpy(stats, real_stats, sizeof(real_stats));
    return result;
}

} // namespace

void features::goals::install_hook(uintptr_t base) {
    hook::create("goal_met", base, offsets::GOAL_MET_RVA, hk_goal_met, &o_goal_met);
    hook::create("goal_live_states", base, offsets::GOAL_LIVE_STATES_RVA, hk_live_states,
                 &o_live_states);
    hook::create("goal_show_flag", base, offsets::GOAL_SHOW_FLAG_RVA, hk_show_flag, &o_show_flag);
    s_hooked = hook::create("career_finish", base, offsets::CAREER_FINISH_RACE_RVA,
                            hk_career_finish, &o_career_finish);
}

bool features::goals::available() { return s_hooked; }
