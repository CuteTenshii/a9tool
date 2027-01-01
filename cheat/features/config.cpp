#include "config.h"
#include "ads_block.h"
#include "analytics.h"
#include "auto_upgrade.h"
#include "autopilot.h"
#include "best_time.h"
#include "car_assembly.h"
#include "car_names.h"
#include "car_spoof.h"
#include "car_unlock.h"
#include "claims.h"
#include "collector.h"
#include "countdown.h"
#include "drive_log.h"
#include "encounters.h"
#include "esp.h"
#include "farm.h"
#include "farm_hud.h"
#include "fov.h"
#include "garage.h"
#include "goals.h"
#include "hints.h"
#include "invuln.h"
#include "map_rewards.h"
#include "menu.h"
#include "multiplier.h"
#include "nitro.h"
#include "packs.h"
#include "pickups.h"
#include "platform_icon.h"
#include "rank_spoof.h"
#include "replay_hud.h"
#include "respawn.h"
#include "restart.h"
#include "result_ping.h"
#include "reward_screens.h"
#include "rivals.h"
#include "route.h"
#include "season.h"
#include "speedhack.h"
#include "speedrun.h"
#include "star_up.h"
#include "underpowered.h"
#include "wallet.h"
#include "../utils/log.h"
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

// One table drives both load and save, so a new setting can never be persisted
// but not restored (or vice versa).
enum class Kind { Bool, Int, Float };

struct Entry {
    const char* key;
    Kind        kind;
    void*       ptr;
};

const Entry kEntries[] = {
    { "speedhack_enabled",    Kind::Bool,  &features::speedhack::enabled     },
    { "speedhack_multiplier", Kind::Float, &features::speedhack::multiplier  },
    { "speedhack_velocity_enabled",    Kind::Bool,  &features::speedhack::velocity_enabled    },
    { "speedhack_velocity_multiplier", Kind::Float, &features::speedhack::velocity_multiplier },
    { "fov_enabled",          Kind::Bool,  &features::fov::enabled           },
    { "fov_percent",          Kind::Int,   &features::fov::percent           },
    { "nitro_enabled",        Kind::Bool,  &features::nitro::enabled         },
    { "invuln_enabled",       Kind::Bool,  &features::invuln::enabled        },
    { "replay_hud",           Kind::Bool,  &features::replay_hud::enabled    },
    { "replay_nitro_bars",    Kind::Bool,  &features::replay_hud::nitro_bars_enabled },
    { "instant_respawn",      Kind::Bool,  &features::respawn::instant_enabled },
    { "always_car_names",     Kind::Bool,  &features::car_names::always_enabled },
    { "car_distance",         Kind::Bool,  &features::car_names::distance_enabled },
    { "result_ping",          Kind::Bool,  &features::result_ping::enabled  },
    { "encounters_enabled",   Kind::Bool,  &features::encounters::enabled   },
    { "real_platform_icons",  Kind::Bool,  &features::platform_icon::real_enabled },
    { "autopilot_enabled",    Kind::Bool,  &features::autopilot::enabled     },
    { "speedrun_enabled",     Kind::Bool,  &features::speedrun::enabled      },
    { "fastest_road",         Kind::Bool,  &features::route::fastest_enabled },
    { "collect_items",        Kind::Bool,  &features::pickups::enabled       },
    { "dumb_rivals",          Kind::Bool,  &features::rivals::dumb_enabled   },
    { "rivals_dumbness",      Kind::Int,   &features::rivals::dumbness       },
    { "skip_countdown",       Kind::Bool,  &features::countdown::skip_enabled },
    { "drive_log_enabled",    Kind::Bool,  &features::drive_log::enabled     },
    { "credits_enabled",      Kind::Bool,  &features::wallet::credits.enabled },
    { "credits_amount",       Kind::Int,   &features::wallet::credits.amount },
    { "tokens_enabled",       Kind::Bool,  &features::wallet::tokens.enabled },
    { "tokens_fixed_value",   Kind::Int,   &features::wallet::tokens.amount  },
    { "garage_enabled",       Kind::Bool,  &features::garage::enabled        },
    { "garage_level",         Kind::Int,   &features::garage::level          },
    { "show_all_cars_owned",  Kind::Bool,  &features::car_spoof::enabled     },
    { "rank_spoof_enabled",   Kind::Bool,  &features::rank_spoof::enabled    },
    { "rank_spoof_league",    Kind::Int,   &features::rank_spoof::league     },
    { "rank_spoof_division",  Kind::Int,   &features::rank_spoof::division   },
    { "claims_enabled",       Kind::Bool,  &features::claims::enabled        },
    { "card_packs_enabled",   Kind::Bool,  &features::packs::card_enabled    },
    { "free_pack_enabled",    Kind::Bool,  &features::packs::free_enabled    },
    { "vip_pack_enabled",     Kind::Bool,  &features::packs::vip_enabled     },
    { "season_enabled",       Kind::Bool,  &features::season::enabled        },
    { "event_passes_enabled", Kind::Bool,  &features::season::event_passes_enabled },
    { "season_missions_enabled", Kind::Bool, &features::season::missions_enabled },
    { "collector_enabled",    Kind::Bool,  &features::collector::enabled     },
    { "map_rewards_enabled",  Kind::Bool,  &features::map_rewards::enabled   },
    { "car_unlock_enabled",   Kind::Bool,  &features::car_unlock::enabled    },
    { "car_assembly_enabled", Kind::Bool,  &features::car_assembly::enabled  },
    { "star_up_enabled",      Kind::Bool,  &features::star_up::enabled       },
    { "auto_upgrade_enabled", Kind::Bool,  &features::auto_upgrade::enabled },
    { "auto_upgrade_class_a", Kind::Bool,  &features::auto_upgrade::classes[0] },
    { "auto_upgrade_class_b", Kind::Bool,  &features::auto_upgrade::classes[1] },
    { "auto_upgrade_class_c", Kind::Bool,  &features::auto_upgrade::classes[2] },
    { "auto_upgrade_class_d", Kind::Bool,  &features::auto_upgrade::classes[3] },
    { "auto_upgrade_class_s", Kind::Bool,  &features::auto_upgrade::classes[4] },
    { "auto_upgrade_top_speed", Kind::Bool, &features::auto_upgrade::stats[0] },
    { "auto_upgrade_acceleration", Kind::Bool, &features::auto_upgrade::stats[1] },
    { "auto_upgrade_handling", Kind::Bool, &features::auto_upgrade::stats[2] },
    { "auto_upgrade_nitro", Kind::Bool, &features::auto_upgrade::stats[3] },
    { "auto_upgrade_min_stars", Kind::Int, &features::auto_upgrade::min_stars },
    { "auto_upgrade_max_stars", Kind::Int, &features::auto_upgrade::max_stars },
    { "auto_upgrade_min_rank", Kind::Int, &features::auto_upgrade::min_rank },
    { "auto_upgrade_max_rank", Kind::Int, &features::auto_upgrade::max_rank },
    { "auto_upgrade_max_stage", Kind::Int, &features::auto_upgrade::max_stage },
    { "auto_upgrade_keep_credits", Kind::Int, &features::auto_upgrade::keep_credits },
    { "auto_upgrade_include_lent", Kind::Bool, &features::auto_upgrade::include_lent },
    { "auto_upgrade_apply_parts", Kind::Bool, &features::auto_upgrade::apply_parts },
    { "auto_upgrade_parts_uncommon", Kind::Bool, &features::auto_upgrade::part_rarities[0] },
    { "auto_upgrade_parts_rare", Kind::Bool, &features::auto_upgrade::part_rarities[1] },
    { "auto_upgrade_parts_epic", Kind::Bool, &features::auto_upgrade::part_rarities[2] },
    { "skip_reward_screens",  Kind::Bool,  &features::reward_screens::skip_enabled },
    { "multiplier_enabled",   Kind::Bool,  &features::multiplier::enabled    },
    { "ignore_ads_block",     Kind::Bool,  &features::ads_block::ignore_enabled },
    { "goals_enabled",        Kind::Bool,  &features::goals::enabled         },
    { "free_restart_enabled", Kind::Bool,  &features::restart::enabled       },
    { "restart_if_slower",    Kind::Bool,  &features::best_time::restart_enabled },
    { "max_restarts",         Kind::Int,   &features::best_time::max_restarts },
    { "ignore_underpowered",  Kind::Bool,  &features::underpowered::ignore_enabled },
    { "skip_hints",           Kind::Bool,  &features::hints::skip_enabled    },
    { "block_analytics",      Kind::Bool,  &features::analytics::block_enabled },
    { "farm_next_event",      Kind::Bool,  &features::farm::next_event       },
    { "farm_claim_refills",   Kind::Bool,  &features::farm::claim_refills    },
    { "farm_claim_tickets",   Kind::Bool,  &features::farm::claim_tickets    },
    { "farm_pay_tokens",      Kind::Bool,  &features::farm::pay_tokens       },
    { "farm_token_limit",     Kind::Int,   &features::farm::token_limit      },
    { "farm_race_limit",      Kind::Int,   &features::farm::race_limit       },
    { "farm_stop_on_promotion", Kind::Bool, &features::farm::stop_on_promotion },
    { "farm_stop_on_series_rewards", Kind::Bool, &features::farm::stop_on_series_rewards },
    { "farm_stop_at_time_enabled", Kind::Bool, &features::farm::stop_at_time_enabled },
    { "farm_stop_at_hour",     Kind::Int,   &features::farm::stop_at_hour     },
    { "farm_stop_at_minute",   Kind::Int,   &features::farm::stop_at_minute   },
    { "farm_hud_enabled",      Kind::Bool,  &features::farm_hud::enabled      },
    { "esp_enabled",          Kind::Bool,  &features::esp::enabled           },
    { "esp_world_enabled",    Kind::Bool,  &features::esp::world_enabled     },
    { "esp_show_distance",    Kind::Bool,  &features::esp::show_distance     },
    { "show_fps",             Kind::Bool,  &features::menu::show_fps         },
};

// Settings files written before a rename still have the old key.
struct RenamedKey { const char* old_key; const char* key; };

constexpr RenamedKey kRenamedKeys[] = {
    { "skip_triumph_enabled", "skip_reward_screens" },
};

const char* current_key(const char* key) {
    for (const RenamedKey& renamed : kRenamedKeys)
        if (strcmp(renamed.old_key, key) == 0) return renamed.key;
    return key;
}

constexpr char kFileName[] = "a9tool_settings.ini";

char* trim(char* s) {
    while (*s == ' ' || *s == '\t') ++s;
    char* end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n'))
        *--end = '\0';
    return s;
}

void apply(const char* key, const char* val) {
    key = current_key(key);
    for (const Entry& e : kEntries) {
        if (strcmp(e.key, key) != 0) continue;
        switch (e.kind) {
        case Kind::Bool:  *static_cast<bool*>  (e.ptr) = (val[0] != '0' && val[0] != '\0'); break;
        case Kind::Int:   *static_cast<int32_t*>(e.ptr) = static_cast<int32_t>(strtol(val, nullptr, 10)); break;
        case Kind::Float: *static_cast<float*> (e.ptr) = strtof(val, nullptr); break;
        }
        return;
    }
    logger::write("[config] unknown key ignored: %s\n", key);
}

} // namespace

std::string features::config::window_layout;

// A manual-mapped DLL has no path of its own, and the game's working directory
// changes with how it was launched, so neither can locate the file.
bool features::config::file_path(const char* name, char* out, size_t size) {
    const DWORD len = GetEnvironmentVariableA("LOCALAPPDATA", out, static_cast<DWORD>(size));
    if (len == 0 || len + 2 + strlen(name) > size) return false;
    out[len] = '\\';
    strcpy(out + len + 1, name);
    return true;
}

void features::config::load() {
    char path[MAX_PATH];
    if (!file_path(kFileName, path, sizeof(path))) { logger::write("[config] load: LOCALAPPDATA is unusable\n"); return; }
    logger::write("[config] load: %s\n", path);

    FILE* f = fopen(path, "r");
    if (!f) {
        logger::write("[config] load: fopen failed (errno %d)\n", errno);
        return;
    }

    int count = 0;
    char line[256];
    window_layout.clear();
    while (fgets(line, sizeof(line), f)) {
        // The layout is the rest of the file, starting at its first [section].
        if (!window_layout.empty() || line[0] == '[') {
            window_layout += line;
            continue;
        }
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        apply(trim(line), trim(eq + 1));
        ++count;
    }
    fclose(f);
    logger::write("[config] load: read %d keys\n", count);

    // Clamp anything a hand-edited file could have put out of range.
    if (features::speedhack::multiplier < features::speedhack::MIN_MULTIPLIER)
        features::speedhack::multiplier = features::speedhack::MIN_MULTIPLIER;
    if (features::speedhack::multiplier > features::speedhack::MAX_MULTIPLIER)
        features::speedhack::multiplier = features::speedhack::MAX_MULTIPLIER;
    if (features::speedhack::velocity_multiplier < features::speedhack::MIN_MULTIPLIER)
        features::speedhack::velocity_multiplier = features::speedhack::MIN_MULTIPLIER;
    if (features::speedhack::velocity_multiplier > features::speedhack::MAX_MULTIPLIER)
        features::speedhack::velocity_multiplier = features::speedhack::MAX_MULTIPLIER;
    if (features::farm::race_limit < 0) features::farm::race_limit = 0;
    if (features::farm::token_limit < 0) features::farm::token_limit = 0;
    features::farm::stop_at_hour = std::clamp(features::farm::stop_at_hour, 0, 23);
    features::farm::stop_at_minute = std::clamp(features::farm::stop_at_minute, 0, 59);
    features::best_time::max_restarts =
        std::clamp(features::best_time::max_restarts, features::best_time::MIN_RESTARTS,
                   features::best_time::MAX_RESTARTS);
    features::rivals::dumbness =
        std::clamp(features::rivals::dumbness, features::rivals::MIN_DUMBNESS,
                   features::rivals::MAX_DUMBNESS);
    features::wallet::clamp_amounts();
    features::garage::clamp_level();
    features::auto_upgrade::clamp_filters();
    features::rank_spoof::clamp_rank();
}

namespace {
    volatile LONG s_dirty     = 0;
    ULONGLONG     s_last_save = 0;
    constexpr ULONGLONG kSaveIntervalMs = 3000;
}

void features::config::mark_dirty() {
    InterlockedExchange(&s_dirty, 1);
}

void features::config::flush_if_dirty() {
    if (!InterlockedCompareExchange(&s_dirty, 0, 0)) return;

    ULONGLONG now = GetTickCount64();
    if (s_last_save && now - s_last_save < kSaveIntervalMs) return;

    // Clear first: a change made while we are writing should re-arm the flag
    // rather than be swallowed by this save.
    InterlockedExchange(&s_dirty, 0);
    s_last_save = now;
    save();
}

void features::config::save() {
    char path[MAX_PATH];
    if (!file_path(kFileName, path, sizeof(path))) { logger::write("[config] save: LOCALAPPDATA is unusable\n"); return; }
    logger::write("[config] save: %s\n", path);

    FILE* f = fopen(path, "w");
    if (!f) {
        logger::write("[config] save: fopen failed (errno %d)\n", errno);
        return;
    }

    for (const Entry& e : kEntries) {
        switch (e.kind) {
        case Kind::Bool:  fprintf(f, "%s=%d\n", e.key, *static_cast<bool*>   (e.ptr) ? 1 : 0); break;
        case Kind::Int:   fprintf(f, "%s=%d\n", e.key, *static_cast<int32_t*>(e.ptr));         break;
        case Kind::Float: fprintf(f, "%s=%g\n", e.key, *static_cast<float*>  (e.ptr));         break;
        }
    }
    fputs(window_layout.c_str(), f);
    fclose(f);
    logger::write("[config] save: ok\n");
}
