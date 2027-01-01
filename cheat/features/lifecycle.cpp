#include "lifecycle.h"
#include "ads_block.h"
#include "analytics.h"
#include "auto_upgrade.h"
#include "autopilot.h"
#include "best_time.h"
#include "car_assembly.h"
#include "car_names.h"
#include "car_news.h"
#include "car_spoof.h"
#include "car_unlock.h"
#include "claims.h"
#include "collector.h"
#include "config.h"
#include "countdown.h"
#include "device_id.h"
#include "drive_log.h"
#include "encounters.h"
#include "esp.h"
#include "evidence.h"
#include "farm.h"
#include "fov.h"
#include "garage.h"
#include "goals.h"
#include "hints.h"
#include "invuln.h"
#include "map_rewards.h"
#include "multiplier.h"
#include "nitro.h"
#include "packs.h"
#include "pickups.h"
#include "platform_icon.h"
#include "player_profile.h"
#include "rank_spoof.h"
#include "reconnect.h"
#include "replay.h"
#include "replay_hud.h"
#include "respawn.h"
#include "restart.h"
#include "result_ping.h"
#include "reward_screens.h"
#include "rivals.h"
#include "route.h"
#include "scanner.h"
#include "screen_log.h"
#include "season.h"
#include "speedhack.h"
#include "speedrun.h"
#include "star_up.h"
#include "underpowered.h"
#include "wallet.h"
#include "../game/ai_steering.h"
#include "../game/build_guard.h"
#include "../game/car.h"
#include "../game/career.h"
#include "../game/daily_event.h"
#include "../game/hud.h"
#include "../game/menus.h"
#include "../game/multiplayer.h"
#include "../game/race.h"
#include "../game/racer_state.h"
#include "../game/refill_popup.h"
#include "../game/requests.h"
#include "../game/screens.h"
#include "../game/special_event.h"
#include "../game/text.h"
#include "../offsets.h"
#include "../utils/memory.h"

namespace {

using namespace features;

void on_local_car(uintptr_t racer, uintptr_t car, int64_t delta_us, bool new_race) {
    if (!replay::playing()) {
        nitro::tick(car);
        respawn::tick(racer, car);
    }
    autopilot::tick(mem::read<uintptr_t>(racer + offsets::RACER_PLAYER));
    // Read after the auto-pilot, which can change who drives.
    const auto controller = mem::read<uintptr_t>(racer + offsets::RACER_DRIVE_CONTROLLER);
    drive_log::tick(controller, car, delta_us, new_race);
    best_time::tick(car, delta_us);
    farm::race_tick(car, delta_us);
}

void on_race_step(const game::RaceStep& step) {
    invuln::set_local_physics(step.physics);
    speedhack::set_local_car(replay::playing() ? 0 : step.car, step.physics);
    speedrun::tick(step.controller, step.car, step.delta_us, step.new_race);
    route::tick(step.car, step.new_race);
    rivals::tick(step.car, step.delta_us);
    pickups::tick(step.car, step.new_race);
    encounters::race_tick();
}

void on_ai_steering(uintptr_t driver, uintptr_t car, game::ai_steering::Steering& steering) {
    if (rivals::is_dumb(car)) {
        rivals::steer(car, steering.value);
        return;
    }
    speedrun::look_ahead(driver, car);
    const bool to_item = pickups::steer(driver, car, steering.value);
    steering.drift     = speedrun::filter_drift(driver, car, steering.drift && !to_item);
}

void after_hud_update(uintptr_t hud) {
    car_names::after_hud_update(hud);
    esp::update(game::hud::camera(hud));
}

// The replay screen covers the race's.
bool keep_hud_shown() { return replay_hud::enabled && replay::playing(); }

bool on_career_starting(const game::requests::Start& start) {
    const int32_t event_id = *static_cast<const int32_t*>(start.event_id);
    goals::career_starting(event_id);
    farm::race_started(farm::Mode::Career, event_id, start.car_id);
    best_time::career_starting(event_id);
    rivals::race_starting();
    game::set_solo_race(true);
    return !restart::career_starting(event_id, start.car_id, start.option, start.callback);
}

bool on_daily_event_starting(const game::requests::Start& start) {
    best_time::daily_event_starting(start.event_id);
    rivals::race_starting();
    game::set_solo_race(true);
    const bool send = !restart::daily_event_starting(start.event_id, start.car_id, start.option,
                                                     start.callback);
    // A free restart goes on with the goals of the attempt that was paid for.
    if (send) goals::daily_event_starting(start.car_id);
    farm::race_started(farm::Mode::DailyEvent, 0, start.car_id);
    return send;
}

bool on_special_event_starting(const game::requests::Start& start) {
    restart::other_race_starting();
    rivals::race_starting();
    game::set_solo_race(true);
    goals::special_event_starting(*static_cast<const int32_t*>(start.event_id), start.stage_id,
                                  start.car_id);
    farm::race_started(farm::Mode::SpecialEvent, start.stage_id, start.car_id);
    return true;
}

bool on_race_starting(const game::requests::Start& start) {
    switch (start.race) {
        case game::requests::Race::Career:       return on_career_starting(start);
        case game::requests::Race::DailyEvent:   return on_daily_event_starting(start);
        case game::requests::Race::SpecialEvent: return on_special_event_starting(start);
    }
    return true;
}

void on_race_finishing(const game::requests::Finish& finish) {
    const bool special = finish.race == game::requests::Race::SpecialEvent;
    if (!special) restart::race_finishing(finish.attempt_id);
    drive_log::race_finished(finish.stats);
    game::set_solo_race(false);
    pickups::race_over();
    if (!special) best_time::race_finished(finish.stats);
    // Last: it changes the stats the others need to be real.
    goals::race_finishing(finish);
}

void on_race_finished(const game::requests::Finish&) { farm::race_finished(); }

void on_request_sent(game::requests::Event event) {
    using game::requests::Event;
    switch (event) {
        case Event::RaceCancelled:        farm::race_cancelled(); break;
        case Event::MatchmakingStarted:   farm::multiplayer_matchmaking_started(); break;
        case Event::MatchmakingCancelled: farm::multiplayer_matchmaking_cancelled(); break;
        case Event::RaceStarted:          farm::race_started(farm::Mode::Multiplayer, 0, 0); break;
        case Event::RaceFinished:         farm::race_finished(); break;
        case Event::RewardsClaimed:       farm::multiplayer_rewards_claim_requested(); break;
    }
}

void on_screen_changing(const game::screens::Screen& screen, const char* what) {
    farm::screen_changed(screen.vtable, what, screen.state);
}

void on_screen_changed(void* screen, int32_t state) {
    if (state == offsets::SCREEN_STATE_SHOWN) claims::screen_shown(screen);
    // Lists can still be filling when shown, so they are read again on the way out.
    if (state == offsets::SCREEN_STATE_SHOWN || state == offsets::SCREEN_STATE_LEAVING)
        auto_upgrade::note_lent_cars(screen);
}

void between_messages() {
    restart::tick();
    best_time::tick_screens();
    farm::tick();
    reconnect::tick();
    player_profile::tick();
}

void stop_workers() {
    scanner::cancel();
    game::racer_state::cancel_deep_search();
}

} // namespace

void features::lifecycle::load() {
    config::load();
    best_time::load();
    encounters::load();
}

void features::lifecycle::install() {
    const uintptr_t base = mem::module_base();
    if (!game::verify_build(base)) {
        game::g_hook_status = game::g_build_status;
        return;
    }

    garage::install_hook(base);
    wallet::install(base);
    car_spoof::install(base);
    rank_spoof::install(base);
    encounters::install_hook(base);
    game::car::init(base);
    autopilot::init(base);
    respawn::init(base);
    drive_log::init(base);
    speedrun::install_hook(base);
    route::install_hook(base);
    game::ai_steering::install_hook(base, on_ai_steering);
    pickups::install_hook(base);
    countdown::install_hook(base);
    speedhack::install_hook(base);
    fov::install_hook(base);
    replay::install_hook(base);
    invuln::install_hook(base);
    game::career::init(base);
    goals::install_hook(base);
    underpowered::install_hook(base);
    hints::install_hook(base);
    analytics::install_hook(base);
    game::menus::init(base);
    reconnect::init(base);
    player_profile::init(base);
    game::hud::install_hooks(base, { car_names::before_hud_update, after_hud_update,
                                     keep_hud_shown });
    car_names::install_hook(base);
    result_ping::install_hook(base);
    platform_icon::install_hook(base);
    device_id::init(base);
    packs::init(base);
    season::init(base);
    map_rewards::init(base);
    collector::init(base);
    car_unlock::init(base);
    car_assembly::init(base);
    star_up::init(base);
    auto_upgrade::init(base);
    car_news::install_hook(base);
    game::text::install_hook(base);
    game::requests::install_hooks(base, { on_race_starting, on_race_finishing, on_race_finished,
                                          on_request_sent });
    evidence::install_hook(base);
    claims::install_hook(base);
    multiplier::install_hook(base);
    ads_block::install_hook(base);
    game::daily_event::init(base);
    game::special_event::init(base);
    game::refill_popup::init(base);
    game::multiplayer::init(base);
    game::screens::install_hooks(base, { on_screen_changing, on_screen_changed, between_messages });
    farm::init(base);
    restart::install_hook(base);
    reward_screens::install_hook(base);
    screen_log::install_hook(base);

    // Last, and allowed to fail: the features above do not depend on Race::Update.
    game::install_race_hooks(base, { on_local_car, on_race_step });
}

void features::lifecycle::begin_shutdown() {
    stop_workers();
    autopilot::release();
    farm::disable();
}

void features::lifecycle::restore_patches() {
    wallet::remove();
    car_spoof::remove();
    rank_spoof::remove();
}

void features::lifecycle::finish_shutdown(bool drained) {
    claims::stop();
    if (!drained) return;
    // The render thread is gone, so no worker can be started after this round.
    stop_workers();
    config::save();
}
