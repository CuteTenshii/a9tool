#pragma once
#include "../game/career.h"
#include <string>
#include <vector>

namespace features::reward_names {

// What a reward is, such as "12 Blueprints for Porsche 911 GT3 RS". Takes the main menu's data
// provider. Empty for a type without a name. Game thread only.
std::string describe(void* provider, const game::career::Reward& reward);

// Rewards received together. Equal ones are added up.
class RewardList {
public:
    void add(const game::career::Reward& reward);

    // For a reward that game::career::Reward has no type for. The names must be literals.
    void add(const char* one, const char* many, int32_t amount);

    void add_unknown() { ++unknown_; }

    // "5000 Credits, 3 Blueprints for ..., 2 more", short enough for a notification. Empty
    // when nothing was added. Game thread only.
    std::string text(void* provider) const;

private:
    struct Named {
        const char* one;
        const char* many;
        int32_t     amount;
    };

    std::vector<game::career::Reward> rewards_;
    std::vector<Named>                named_;
    int                               unknown_ = 0;
};

} // namespace features::reward_names
