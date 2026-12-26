#pragma once
#include <cstdint>

namespace features {

namespace speedhack {
    extern bool  enabled;
    extern float multiplier;

    constexpr float MIN_MULTIPLIER = 1.0f;
    constexpr float MAX_MULTIPLIER = 10.0f;

    // Microseconds (a live capture logged 16665, i.e. 1/60 s). A longer frame is a
    // stall, and a longer scaled step would let cars tunnel through walls.
    constexpr int64_t kMaxPlausibleDelta = 250000LL;

    void install_hook(uintptr_t base);
}

namespace fov {
    // Widens or narrows the race camera; the garage and menus keep theirs.
    extern bool    enabled;
    extern int32_t percent;

    constexpr int32_t MIN_PERCENT = 60;
    constexpr int32_t MAX_PERCENT = 180;

    void install_hook(uintptr_t base);

    // False when the camera could not be hooked on this build.
    bool available();
}

namespace nitro {
    extern bool enabled;

    // Tops up the local car. Game thread only.
    void tick(uintptr_t car);
}

namespace invuln {
    extern bool enabled;

    // Which car's wrecks to refuse; 0 refuses none.
    void set_local_physics(uintptr_t physics);
    void install_hook(uintptr_t base);
}

namespace autopilot {
    // Lets the game's own AI driver steer the local car.
    extern bool enabled;

    void init(uintptr_t base);

    // Takes the local racer's player object. Game thread only.
    void tick(uintptr_t player);

    // Waits for the game thread to hand the car back. Call while the hooks are live.
    void release();
}

namespace tokens {
    extern bool    enabled;
    extern int32_t fixed_value;

    // Resolved pointer chain: global -> AppManager -> ProfileManager -> ProfileStruct.
    struct Chain {
        uintptr_t app_mgr     = 0;
        uintptr_t profile_mgr = 0;
        uintptr_t profile_obj = 0;
    };

    // Fills as much of the chain as is currently live; returns true only when
    // profile_obj resolved, i.e. the token field is safe to read or write.
    bool resolve(uintptr_t base, Chain& out);

    void tick(uintptr_t base);
}

namespace garage {
    extern bool    enabled;
    extern int32_t level;

    // 60 is the highest level the game offers.
    constexpr int32_t MIN_LEVEL = 1;
    constexpr int32_t MAX_LEVEL = 60;

    void clamp_level();
    void install_hook(uintptr_t base);

    // False when the getter could not be hooked on this build.
    bool available();

    // Level the game last returned before spoofing, or -1 if it has not asked yet.
    int32_t real_level();
}

namespace goals {
    // Counts every condition of a race's goals as completed.
    extern bool enabled;

    void install_hook(uintptr_t base);

    // Kept to look up a finished career race's goals. Takes the main menu's game modes object, or
    // null once it is gone. Game thread only.
    void set_game_modes(void* game_modes);

    // False when the career result could not be hooked on this build.
    bool available();
}

namespace underpowered {
    // Starts a career race without the "underpowered car" warning.
    extern bool ignore_enabled;

    void install_hook(uintptr_t base);

    // False when the warning could not be hooked on this build.
    bool available();
}

namespace claims {
    // Claims finished daily goals and challenges whenever the main menu refreshes.
    extern bool enabled;

    void install_hook(uintptr_t base);

    // Claims everything that is ready, packs, season and map rewards included. Game thread only.
    void claim_ready();

    // Call once the hooks are off: a claim still in flight then starts no other.
    void stop();

    // False when the menu could not be hooked on this build.
    bool available();
}

namespace packs {
    // The free Premium Pack of each garage level, and the Bonus Packs.
    extern bool card_enabled;
    // The Classic Pack, once its timer has run out.
    extern bool free_enabled;

    void init(uintptr_t base);

    // Claims what is ready. Takes the main menu's data provider; ads_offered says whether
    // the game would show an ad for a Bonus Pack. Game thread only.
    void claim_ready(void* provider, bool ads_offered);

    // False when the claims cannot be sent on this build.
    bool available();
}

namespace season {
    // Claims the Legend Season tier rewards that are ready, and skips their popup.
    extern bool enabled;

    void init(uintptr_t base);

    // Takes the main menu's data provider. Game thread only.
    void claim_ready(void* provider);

    // False when the claim cannot be sent on this build.
    bool available();
}

namespace map_rewards {
    // Claims the unlocked rewards on the career map, such as "10 Tokens".
    extern bool enabled;

    void init(uintptr_t base);

    // Notes which rewards are ready. Takes the main menu's game modes object, which may not
    // outlive the menu. Game thread only.
    void collect(void* game_modes);

    // Claims the next one noted. Takes the main menu's data provider. Game thread only.
    void claim_ready(void* provider);

    // False when the claim cannot be sent on this build.
    bool available();
}

namespace screen_log {
    // Logs the name of each screen the game opens.
    void install_hook(uintptr_t base);
}

namespace triumph {
    // Skips the "TRIUMPH REWARD UNLOCKED" screen; the reward is already granted by then.
    extern bool skip_enabled;

    void install_hook(uintptr_t base);

    // False when the screen could not be hooked on this build.
    bool available();
}

namespace multiplier {
    // Claims the "multiply your credits" offer shown after a race.
    extern bool enabled;

    void install_hook(uintptr_t base);

    // False when the offer could not be hooked on this build.
    bool available();
}

} // namespace features
