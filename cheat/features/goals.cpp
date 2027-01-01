#include "goals.h"
#include "../game/career.h"
#include "../game/daily_event.h"
#include "../game/screens.h"
#include "../game/special_event.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <utility>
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

using GoalMet_t    = bool(*)(void* race_result, const void* goal);
using LiveStates_t = StateList*(*)(StateList* out, void* race, void* racer, void* stats,
                                   const void* conditions, int32_t kind);

GoalMet_t    o_goal_met    = nullptr;
LiveStates_t o_live_states = nullptr;

constexpr int32_t kNoEvent = -1;

std::atomic<void*>   s_game_modes{nullptr};
std::atomic<int32_t> s_event_id{kNoEvent};

// Of the solo rewards still to be won in the daily or special event being raced. Game thread only.
std::vector<Condition> s_event_conditions;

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

void add_conditions(std::vector<Condition>& all, int32_t goal_id, const Condition* begin,
                    const Condition* end) {
    for (const Condition& c : copy_items(begin, end)) {
        logger::write("[goals] goal %d wants: type=%d subject=%d comparison=%d threshold=%u\n",
                      goal_id, static_cast<int>(c.type), c.subject,
                      static_cast<int>(c.comparison), c.threshold);
        all.push_back(c);
    }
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
        add_conditions(all, goal.id, goal.begin, goal.end);
    return all;
}

template<typename ProgressOf, typename ConditionsOf>
std::vector<Condition> conditions_of_rewards(const std::vector<void*>& goals, ProgressOf progress_of,
                                             ConditionsOf conditions_of_goal) {
    std::vector<Condition> all;
    int32_t number = 0;
    for (void* goal : goals) {
        ++number;
        const game::solo_rewards::Progress progress = progress_of(goal);
        logger::write("[goals] solo reward %d: won %d of %d\n", number, progress.claimed,
                      progress.limit);
        const Condition* range[2] = {};
        if (progress.finished() ||
            !mem::safe_read(reinterpret_cast<uintptr_t>(conditions_of_goal(goal)), range,
                            sizeof(range)))
            continue;
        add_conditions(all, number, range[0], range[1]);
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

// Takes the conditions of the race that has just finished.
std::vector<Condition> finished_conditions(game::requests::Race race, const uint8_t* stats) {
    const bool    career   = race == game::requests::Race::Career;
    const int32_t event_id = career ? s_event_id.load() : 0;
    std::vector<Condition> conditions =
        career ? conditions_of_event(event_id) : std::exchange(s_event_conditions, {});
    logger::write("[goals] %s event %d finished: position=%d, %d known condition(s), %s\n",
                  career                                      ? "career"
                  : race == game::requests::Race::DailyEvent ? "daily"
                                                              : "special",
                  event_id, stats[offsets::RACE_STATS_POSITION],
                  static_cast<int>(conditions.size()),
                  features::goals::enabled ? "completing them" : "reporting real stats");
    // The events have leaderboards, so their stats stay real without a known condition.
    if (career && conditions.empty()) {
        Condition first{};
        first.subject = 1;
        first.type    = ConditionType::Position;
        conditions.push_back(first);
    }
    return conditions;
}

} // namespace

void features::goals::install_hook(uintptr_t base) {
    hook::create("goal_met", base, offsets::GOAL_MET_RVA, hk_goal_met, &o_goal_met);
    hook::create("goal_live_states", base, offsets::GOAL_LIVE_STATES_RVA, hk_live_states,
                 &o_live_states);
}

void features::goals::set_game_modes(void* game_modes) { s_game_modes = game_modes; }

void features::goals::career_starting(int32_t event_id) {
    s_event_id = event_id;
    logger::write("[goals] career event %d started\n", event_id);
}

void features::goals::daily_event_starting(int32_t car_id) {
    s_event_conditions = conditions_of_rewards(
        game::daily_event::goals(game::screens::event_hub()), game::daily_event::progress,
        game::daily_event::conditions);
    logger::write("[goals] daily event started with car %d, %d condition(s) left to meet\n", car_id,
                  static_cast<int>(s_event_conditions.size()));
}

void features::goals::special_event_starting(int32_t event_id, int32_t stage_id, int32_t car_id) {
    s_event_conditions = conditions_of_rewards(
        game::special_event::goals(game::screens::special_event_hub()),
        game::special_event::progress, game::special_event::conditions);
    logger::write("[goals] special event %d stage %d started with car %d, %d condition(s) left to "
                  "meet\n", event_id, stage_id, car_id,
                  static_cast<int>(s_event_conditions.size()));
}

void features::goals::race_finishing(const game::requests::Finish& finish) {
    const std::vector<Condition> conditions = finished_conditions(finish.race, finish.stats);
    if (!enabled) return;
    for (const Condition& c : conditions) {
        if (c.type == ConditionType::Position)
            satisfy_position(finish.stats, c.subject);
        else if (c.type == ConditionType::Stat)
            satisfy_stat(finish.stats, c);
        else if (c.type == ConditionType::Finish) {
            if (c.subject != 0) satisfy_win(finish.stats, game::requests::won_flag(finish.stats));
        } else
            logger::write("[goals] condition type %d is about the car, not the race stats\n",
                          static_cast<int>(c.type));
    }
}
