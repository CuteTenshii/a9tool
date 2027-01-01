#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Remembers every player met in multiplayer, by account and not by name.
namespace features::encounters {

// Records the players of each race and shows earlier meetings next to their names.
extern bool enabled;

struct Player {
    std::string name;      // the last one seen
    uint32_t    races;
    int64_t     first_met; // Unix time
    int64_t     last_met;
    std::string id;        // the account in hex, only set by last_race and history
    std::string user;      // what the game finds the profile by, empty until it is known
};

void load();
void install_hook(uintptr_t base);

// False when the racers could not be read on this build.
bool available();

// Call once per race step. Players only count once their race has started. Game thread only.
void race_tick();

// The player's own account is told apart by its name in the race. False once it is known.
bool needs_own_name();
void set_own_name(const std::string& name);

// "met 3x, 2 days ago", without the race that is running. Empty for a player who is new, not
// in the last race, or shares the name with another one in it.
std::string note(const std::string& name);

// The opponents of the last race, as they were before it. `races` is 0 for a new one.
std::vector<Player> last_race();

// Everyone met so far, last met first.
std::vector<Player> history();

// Goes up with every change to last_race or history.
uint32_t revision();

void clear();

// "2 days ago"
std::string format_age(int64_t time);

} // namespace features::encounters
