#include "features.h"
#include "best_time.h"
#include "notify.h"
#include "player_profile.h"
#include "../game/car.h"
#include "../game/daily_event.h"
#include "../game/garage.h"
#include "../game/multiplayer.h"
#include "../game/race.h"
#include "../game/refill_popup.h"
#include "../game/special_event.h"
#include "../offsets.h"
#include "../utils/caller.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <optional>
#include <vector>

bool    features::farm::next_event = true;
bool    features::farm::claim_refills = false;
bool    features::farm::claim_tickets = false;
bool    features::farm::pay_tokens = false;
int32_t features::farm::token_limit = 100;
int32_t features::farm::race_limit = 0;
bool    features::farm::stop_on_promotion = false;
bool    features::farm::stop_on_series_rewards = false;
bool    features::farm::stop_at_time_enabled = false;
int32_t features::farm::stop_at_hour = 23;
int32_t features::farm::stop_at_minute = 59;

namespace {

using features::farm::Mode;
using features::farm::Phase;

using ScreenOpened_t  = void(*)(void* screen, const void* options);
using ScreenClosing_t = void(*)(void* screen);
using ScreenState_t   = void(*)(void* screen, int32_t state);
using LoopDepth_t     = size_t(*)(void* loop);
using IsClickable_t   = bool(*)(void* screen);
using Click_t         = void(*)(void* screen);
using SelectEvent_t   = void(*)(void* map, void* const* item);
using ClickCar_t      = void(*)(void* clicks, const int32_t* car_id);
using WidgetButton_t  = void**(*)(void* widget, void** out);

struct Screen {
    void*     object;
    uintptr_t vtable;
    ULONGLONG shown_at;
    int32_t   state;
};

// Which screens the farm goes through. An Activation event is made of several races.
enum class Place { Career, DailyEvent, SpecialEvent, Activation, Multiplayer };

struct CurrentRace {
    Mode    mode;
    Place   place;
    int32_t event_id;
    int32_t car_id;
};

struct TicketClaim {
    bool      asked;   // the farm opened the ticket popup since the last race
    bool      pressed;
    uint32_t  owned_before;
    ULONGLONG since;
    int32_t   paid;    // tokens, 0 for a free claim
};

struct TokenButton {
    uintptr_t offset;
    Click_t   click;
};

constexpr ULONGLONG kTickMs           = 100;
constexpr ULONGLONG kSlowTickMs       = 350;
constexpr ULONGLONG kPressGapMs       = 500;
constexpr ULONGLONG kSettleMs         = 300;
constexpr ULONGLONG kListSettleMs     = 1000;
constexpr ULONGLONG kTrustMs          = 2000;
constexpr ULONGLONG kMaxTransitionMs  = 3000;
constexpr ULONGLONG kMultiplierWaitMs = 6000;
constexpr ULONGLONG kStepTimeoutMs    = 60000;
constexpr ULONGLONG kStartWaitMs      = 6000;
constexpr ULONGLONG kRefillWaitMs     = 10000;
constexpr int32_t   kMaxHubRetries    = 3;
constexpr float     kMovingSpeed      = 2.0f;   // m/s: skips the countdown

ScreenOpened_t  o_screen_opened  = nullptr;
ScreenClosing_t o_screen_closing = nullptr;
ScreenState_t   o_screen_state   = nullptr;
LoopDepth_t     o_loop_depth     = nullptr;
LoopDepth_t     s_open_depth     = nullptr;
IsClickable_t   s_is_clickable   = nullptr;
Click_t         s_click_play     = nullptr;
Click_t         s_click_start    = nullptr;
Click_t         s_click_anyway   = nullptr;
Click_t         s_click_race     = nullptr;
Click_t         s_click_next     = nullptr;
Click_t         s_click_activation = nullptr;
SelectEvent_t   s_select_event   = nullptr;
ClickCar_t      s_click_car      = nullptr;
Click_t         s_click_skip     = nullptr;
Click_t         s_click_claim    = nullptr;
Click_t         s_click_pay_fuel = nullptr;
Click_t         s_click_pay_event_tickets = nullptr;
Click_t         s_click_pay_vault_tickets = nullptr;
Click_t         s_click_spend_yes = nullptr;
WidgetButton_t  s_widget_button  = nullptr;
uintptr_t       s_base           = 0;
bool            s_hooked         = false;

// Game thread only.
std::vector<Screen>  s_screens;
// Kept while the farm is off too, so it can take over a race that is already running.
std::optional<CurrentRace> s_current_race;
ULONGLONG            s_next_tick  = 0;
int32_t              s_picked_car = 0;
// The game opened the car without a list, so there is no other one to go back to.
bool                 s_only_car   = false;
std::vector<int32_t> s_played_events;
std::vector<int32_t> s_empty_cars;
std::vector<int32_t> s_refused_cars;   // by the current event only
int32_t              s_refill_car    = 0;   // its refill popup was opened since the last START
ULONGLONG            s_refill_since  = 0;
bool                 s_refill_claimed = false;
int32_t              s_pay_car       = 0;   // its fuel may be paid for
int32_t              s_refill_paid   = 0;   // tokens
bool                 s_paying        = false;   // inside the handler of a token button
TicketClaim          s_ticket_claim{};
int32_t              s_wins_before    = -1;   // of the special event, when its last race started
int32_t              s_hub_retries    = 0;    // since the last race started
bool                 s_stop_after_race = false;
ULONGLONG            s_ready_since     = 0;   // when GET READY was pressed, 0 before that

std::atomic<bool>      s_enabled{false};
std::atomic<bool>      s_fresh_run{false};
std::atomic<Mode>      s_mode{Mode::Career};
std::atomic<Place>     s_place{Place::Career};
std::atomic<Phase>     s_phase{Phase::WaitingForRace};
std::atomic<ULONGLONG> s_phase_since{0};
std::atomic<int32_t>   s_event_id{0};
std::atomic<int32_t>   s_car_id{0};
std::atomic<int32_t>   s_races{0};
std::atomic<int32_t>   s_tokens_spent{0};
std::atomic<DWORD>     s_game_thread{0};
std::atomic<int32_t>   s_start_minute{0};   // of the local day
std::atomic<ULONGLONG> s_started_at{0};
std::atomic<ULONGLONG> s_last_finish_at{0};
std::atomic<int64_t>   s_race_time_us{0};

// The game thread ends runs while the overlay reads how they ended.
SRWLOCK   s_end_lock = SRWLOCK_INIT;
ULONGLONG s_ended_at = 0;
char      s_end_reason[sizeof(features::farm::Status::end_reason)] = {};

uintptr_t address(const void* object) { return reinterpret_cast<uintptr_t>(object); }

bool contains(const std::vector<int32_t>& ids, int32_t id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

void enter(Phase phase) {
    const ULONGLONG now = GetTickCount64();
    if (phase != Phase::WaitingForRace && !s_started_at) s_started_at = now;
    s_phase_since = now;
    s_phase       = phase;
}

bool end_run(const char* reason) {
    if (!s_enabled.exchange(false)) return false;
    AcquireSRWLockExclusive(&s_end_lock);
    s_ended_at = GetTickCount64();
    snprintf(s_end_reason, sizeof(s_end_reason), "%s", reason);
    ReleaseSRWLockExclusive(&s_end_lock);
    return true;
}

void stop(const char* reason) {
    if (!end_run(reason)) return;
    logger::write("[farm] stopped after %d race(s): %s\n", s_races.load(), reason);
    features::notify::push(features::notify::Kind::Warning, "Auto-farm stopped", reason);
}

void finish(const char* detail) {
    if (!end_run(detail)) return;
    logger::write("[farm] finished after %d race(s): %s\n", s_races.load(), detail);
    features::notify::push(features::notify::Kind::Info, "Auto-farm finished", detail);
}

void forget(const void* screen) {
    std::erase_if(s_screens, [&](const Screen& s) {
        return s.object == screen || !mem::has_vtable(s.object, s.vtable);
    });
}

bool is_clickable(const Screen& screen) {
    if (screen.state > offsets::SCREEN_STATE_SHOWN) return false;
    const uintptr_t window = mem::read<uintptr_t>(address(screen.object) + offsets::SCREEN_WINDOW);
    uintptr_t       content = 0;
    return mem::safe_read(window + offsets::WINDOW_CONTENT, &content, sizeof(content)) &&
           content && s_is_clickable(screen.object);
}

bool shown_for(const Screen& screen, ULONGLONG ms) {
    return GetTickCount64() - screen.shown_at >= ms;
}

// A new screen can still show old or partial data: enough to press a button that is ready, not
// to end the run or spend tokens.
bool is_trusted(const Screen& screen) { return shown_for(screen, kTrustMs); }

// The game drops a click made while another screen opens or closes, or starts a broken race.
bool is_changing(const Screen& screen) {
    if (!shown_for(screen, kSettleMs)) return true;
    const bool moving = screen.state == offsets::SCREEN_STATE_APPEARING ||
                        screen.state == offsets::SCREEN_STATE_LEAVING;
    return moving && !shown_for(screen, kMaxTransitionMs);
}

void remember(void* screen, const char* what, int32_t state) {
    s_game_thread = GetCurrentThreadId();
    forget(screen);
    s_screens.push_back({ screen, mem::read<uintptr_t>(address(screen)), GetTickCount64(),
                          state });
    if (s_enabled)
        logger::write("[farm] screen %s: vt=+0x%llx state=%d\n", what,
                      static_cast<unsigned long long>(s_screens.back().vtable - s_base), state);
}

void hk_screen_opened(void* screen, const void* options) {
    hookguard::Scope guard;
    remember(screen, "opened", 0);
    o_screen_opened(screen, options);
}

void hk_screen_state(void* screen, int32_t state) {
    hookguard::Scope guard;
    remember(screen, "changed", state);
    o_screen_state(screen, state);
    if (state == offsets::SCREEN_STATE_SHOWN) features::claims::screen_shown(screen);
    // Lists can still be filling when shown, so they are read again on the way out.
    if (state == offsets::SCREEN_STATE_SHOWN || state == offsets::SCREEN_STATE_LEAVING)
        features::auto_upgrade::note_lent_cars(screen);
}

void hk_screen_closing(void* screen) {
    hookguard::Scope guard;
    forget(screen);
    o_screen_closing(screen);
}

void* state_of_button(uintptr_t button) {
    if (!button) return nullptr;
    const uintptr_t bases = mem::read<uintptr_t>(button + offsets::BUTTON_BASES);
    return reinterpret_cast<void*>(button + offsets::BUTTON_BASES +
                                   mem::read<int32_t>(bases + offsets::BUTTON_BASES_STATE));
}

void* button_state(const void* screen, uintptr_t offset) {
    return state_of_button(mem::read<uintptr_t>(address(screen) + offset));
}

bool button_active(const void* screen, uintptr_t offset) {
    void* state = button_state(screen, offset);
    return state && mem::vcall<bool>(state, offsets::BUTTON_STATE_VT_ACTIVE);
}

bool shown_and_active(void* state) {
    return state && mem::vcall<bool>(state, offsets::BUTTON_STATE_VT_SHOWN) &&
           mem::vcall<bool>(state, offsets::BUTTON_STATE_VT_ACTIVE);
}

// An empty tank hides START, so being active is not enough for it.
bool button_shown(const void* screen, uintptr_t offset) {
    return shown_and_active(button_state(screen, offset));
}

// The results screens differ in where they keep NEXT, which their key handler tells apart.
bool is_results(const Screen& screen, bool& next_active) {
    const uintptr_t handler =
        mem::read<uintptr_t>(screen.vtable + offsets::SCREEN_VT_KEY) - s_base;
    if (handler == offsets::RESULTS_KEY_RVA || handler == offsets::RESULTS_ESCAPED_KEY_RVA) {
        void* state = mem::read<void*>(address(screen.object) +
                                       (handler == offsets::RESULTS_KEY_RVA
                                            ? offsets::RESULTS_NEXT_STATE
                                            : offsets::RESULTS_ESCAPED_STATE));
        next_active = state && mem::vcall<bool>(state, offsets::BUTTON_STATE_VT_ACTIVE);
        return true;
    }
    if (handler == offsets::RESULTS_GENERIC_KEY_RVA) {
        next_active = button_active(screen.object, offsets::RESULTS_GENERIC_NEXT);
        return true;
    }
    if (handler == offsets::RESULTS_DISQUALIFIED_KEY_RVA) {
        next_active = button_active(screen.object, offsets::RESULTS_DISQUALIFIED_NEXT);
        return true;
    }
    if (handler == offsets::RECEIVED_KEY_RVA) {
        next_active = button_shown(screen.object, offsets::RECEIVED_NEXT);
        return true;
    }
    if (handler == offsets::RESULTS_EVENT_KEY_RVA) {
        next_active = button_active(screen.object, offsets::RESULTS_EVENT_NEXT);
        return true;
    }
    if (handler == offsets::MULTIPLAYER_RESULTS_KEY_RVA) {
        // The first press only ends the animation. Without one, the handler does something else
        // when NEXT is inactive.
        next_active =
            mem::read<uintptr_t>(address(screen.object) + offsets::MULTIPLAYER_RESULTS_ANIMATION) ||
            button_active(screen.object, offsets::RESULTS_DISQUALIFIED_NEXT);
        return true;
    }
    for (const offsets::KeyedButton& league : offsets::MULTIPLAYER_LEAGUE_SCREENS) {
        if (handler != league.key_rva) continue;
        next_active = button_shown(screen.object, league.button);
        return true;
    }
    if (handler == offsets::RESULTS_REWARDS_KEY_RVA) {
        const bool multiplier = features::multiplier::enabled && features::multiplier::available();
        next_active = button_active(screen.object, offsets::RESULTS_REWARDS_NEXT) &&
                      !features::multiplier::claiming() &&
                      (!multiplier || GetTickCount64() - screen.shown_at >= kMultiplierWaitMs);
        return true;
    }
    return false;
}

bool is_map(const Screen& screen) { return screen.vtable == s_base + offsets::MAP_SCREEN_VTABLE_RVA; }

// Selecting an event while the map still unlocks it leaves it locked on screen, without PLAY.
bool is_animating(const Screen& map) {
    return mem::read<uintptr_t>(address(map.object) + offsets::MAP_ANIMATION) &&
           !mem::read<uint8_t>(address(map.object) + offsets::MAP_ANIMATION_DONE);
}

void press_next(const Screen& screen) {
    bool active = false;
    if (!is_results(screen, active) || !active) return;
    logger::write("[farm] pressing NEXT on vt=+0x%llx\n",
                  static_cast<unsigned long long>(screen.vtable - s_base));
    enter(Phase::Results);
    mem::vcall<void>(screen.object, offsets::SCREEN_VT_KEY);
}

// Null for anything that is not a career event.
void* event_of(uintptr_t item) {
    void* event = nullptr;
    if (!item || !mem::safe_read(item + offsets::MAP_ITEM_EVENT, &event, sizeof(event)) ||
        !mem::has_vtable(event, s_base + offsets::CAREER_EVENT_VTABLE_RVA))
        return nullptr;
    return event;
}

int32_t event_id_of(uintptr_t item) {
    void*   event = event_of(item);
    int32_t id    = 0;
    if (event) mem::vcall<void*>(event, offsets::EVENT_VT_ID, &id);
    return id;
}

uintptr_t selected_item(const Screen& map) {
    return mem::read<uintptr_t>(address(map.object) + offsets::MAP_SELECTED);
}

std::vector<uintptr_t> items_of(const Screen& map) {
    std::vector<uintptr_t> items;
    const uintptr_t end = mem::read<uintptr_t>(address(map.object) + offsets::MAP_ITEMS_END);
    for (uintptr_t entry = mem::read<uintptr_t>(address(map.object) + offsets::MAP_ITEMS_BEGIN);
         entry < end; entry += offsets::MAP_ITEMS_STRIDE)
        items.push_back(mem::read<uintptr_t>(entry));
    return items;
}

// 0 when nothing is left. An event with a goal this car cannot meet keeps a grey flag, so
// events played in this run are skipped even when they are not complete.
int32_t find_next_event(const Screen& map) {
    std::vector<uintptr_t> items = items_of(map);
    const auto selected = std::find(items.begin(), items.end(), selected_item(map));
    if (selected != items.end()) std::rotate(items.begin(), selected, items.end());

    void* service = mem::read<void*>(address(map.object) + offsets::MAP_EVENT_SERVICE);
    int32_t later = 0;
    for (const uintptr_t item : items) {
        void*         event = event_of(item);
        const int32_t id    = event_id_of(item);
        if (!event || contains(s_played_events, id) ||
            mem::vcall<bool>(event, offsets::EVENT_VT_LOCKED) ||
            mem::vcall<bool>(event, offsets::EVENT_VT_ALL_FLAGS))
            continue;
        if (!service || !mem::vcall<bool>(service, offsets::EVENT_SERVICE_VT_LATER, &id)) return id;
        if (!later) later = id;
    }
    return later;
}

// The map can come back with another event selected than the one the farm wants.
void select_event(const Screen& map) {
    for (const uintptr_t entry : items_of(map)) {
        if (event_id_of(entry) != s_event_id) continue;
        logger::write("[farm] selecting event %d on the map\n", s_event_id.load());
        void* item = reinterpret_cast<void*>(entry);
        s_select_event(map.object, &item);
        s_next_tick = GetTickCount64() + kPressGapMs;
        return;
    }
    if (!is_trusted(map)) return;
    stop("The event is not on the map that opened");
}

void open_event(const Screen& map) {
    if (is_animating(map)) return;
    if (features::farm::next_event && contains(s_played_events, s_event_id)) {
        const int32_t id = find_next_event(map);
        if (!id) {
            if (!is_trusted(map)) return;
            stop("No event is left on this map that your cars can play");
            return;
        }
        logger::write("[farm] next event: %d\n", id);
        s_event_id = id;
        s_refused_cars.clear();
    }
    if (event_id_of(selected_item(map)) != s_event_id) {
        select_event(map);
        return;
    }
    if (!button_shown(map.object, offsets::MAP_PLAY_BUTTON)) return;
    logger::write("[farm] opening event %d\n", s_event_id.load());
    s_picked_car = 0;
    enter(Phase::CarSelection);
    s_click_play(map.object);   // returns once the car list has closed
}

const char* mode_name(Mode mode) {
    switch (mode) {
        case Mode::Career:      return "career";
        case Mode::DailyEvent:  return "daily event";
        case Mode::SpecialEvent: return "special event";
        case Mode::Multiplayer: return "multiplayer";
    }
    return "unknown";
}

// The free claims that replace ads. Works on any screen, they all keep the same context.
bool free_refill_left(const Screen& screen, uint8_t kind) {
    const uintptr_t context = mem::read<uintptr_t>(address(screen.object) + offsets::SCREEN_CONTEXT);
    void* ads      = mem::read<void*>(context + offsets::CONTEXT_ADS);
    void* provider = mem::read<void*>(context + offsets::CONTEXT_PROVIDER);
    if (!ads || !provider) return false;
    void* allowance = nullptr;
    mem::vcall<void*>(provider, offsets::PROVIDER_VT_ALLOWANCE, &allowance);
    if (!allowance) return false;
    const bool    ads_offered = mem::vcall<bool>(ads, offsets::ADS_VT_AVAILABLE);
    const bool    active      = mem::vcall<bool>(allowance, offsets::ALLOWANCE_VT_ACTIVE);
    const bool    needs_popup = mem::vcall<bool>(allowance, offsets::ALLOWANCE_VT_NEEDS_POPUP);
    const int32_t left        = mem::vcall<int32_t>(allowance, offsets::ALLOWANCE_VT_LEFT, kind);
    logger::write("[farm] free refill %d: ad offered=%d, free claims on=%d, needs popup=%d, "
                  "left=%d\n", kind, ads_offered, active, needs_popup, left);
    return !ads_offered && active && !needs_popup && left > 0;
}

bool claim_ready(const Screen& popup, void* widget, uint8_t kind) {
    void* button = nullptr;
    s_widget_button(widget, &button);
    void* connection = mem::read<void*>(address(widget) + offsets::CLAIM_BUTTON_CONNECTION);
    return shown_and_active(state_of_button(address(button))) && connection &&
           mem::vcall<int32_t>(connection, offsets::CONNECTION_VT_STATE) !=
               offsets::CONNECTION_OFFLINE &&
           free_refill_left(popup, kind);
}

enum class Payment { NotReady, Refused, Sent };

// Stops the farm when the price is unknown, over the limit or more than you have.
Payment pay(const Screen& popup, const TokenButton& button, const char* what, int32_t& paid) {
    if (!is_trusted(popup) || !button_shown(popup.object, button.offset)) return Payment::NotReady;

    char reason[112];
    game::refill_popup::Price price{};
    features::wallet::Balance balance{};
    const uintptr_t context = mem::read<uintptr_t>(address(popup.object) + offsets::SCREEN_CONTEXT);
    if (!game::refill_popup::price(popup.object, price) ||
        price.currency != offsets::CURRENCY_TOKENS ||
        !features::wallet::read_tokens(mem::read<void*>(context + offsets::CONTEXT_PROVIDER),
                                       balance)) {
        snprintf(reason, sizeof(reason), "The price of %s could not be read", what);
        stop(reason);
        return Payment::Refused;
    }
    const int32_t left = features::farm::token_limit - s_tokens_spent;
    logger::write("[farm] %s costs %d token(s), %d left of the limit, balance %d (shown as %d)\n",
                  what, price.amount, left, balance.real, balance.shown);
    if (price.amount > left) {
        snprintf(reason, sizeof(reason), "%s costs %d tokens, your limit has %d left", what,
                 price.amount, std::max(left, 0));
        stop(reason);
        return Payment::Refused;
    }
    if (price.amount > balance.real) {
        snprintf(reason, sizeof(reason), "%s costs %d tokens, you have %d", what, price.amount,
                 balance.real);
        stop(reason);
        return Payment::Refused;
    }
    // The game checks the spoofed balance, and would open its token shop.
    if (price.amount > balance.shown) {
        stop("The token spoof shows less than the refill costs");
        return Payment::Refused;
    }

    // Counted even if the server refuses, so the limit always holds.
    paid = price.amount;
    s_tokens_spent += price.amount;
    s_paying = true;
    button.click(popup.object);   // can return before the server has answered
    s_paying = false;
    return Payment::Sent;
}

void notify_paid(const char* title, int32_t tokens) {
    char detail[32];
    snprintf(detail, sizeof(detail), "Paid %d tokens", tokens);
    features::notify::push(features::notify::Kind::Info, title, detail);
}

struct TicketPopup {
    uintptr_t   vtable;
    uintptr_t   claim_widget;
    uint8_t     allowance;
    TokenButton tokens;
};

TicketPopup ticket_popup() {
    if (s_place != Place::SpecialEvent)
        return { offsets::EVENT_TICKET_POPUP_VTABLE_RVA, offsets::EVENT_TICKET_POPUP_CLAIM,
                 offsets::ALLOWANCE_DAILY_EVENT_TICKETS,
                 { offsets::EVENT_TICKET_POPUP_TOKENS, s_click_pay_event_tickets } };
    return { offsets::VAULT_TICKET_POPUP_VTABLE_RVA, offsets::VAULT_TICKET_POPUP_CLAIM,
             offsets::ALLOWANCE_SPECIAL_EVENT_TICKETS,
             { offsets::VAULT_TICKET_POPUP_TOKENS, s_click_pay_vault_tickets } };
}

bool read_tickets(const void* hub, game::solo_rewards::Tickets& out) {
    return s_place == Place::SpecialEvent ? game::special_event::tickets(hub, out)
                                          : game::daily_event::tickets(hub, out);
}

void open_ticket_popup(const Screen& hub, uint32_t owned) {
    logger::write("[farm] opening the ticket popup\n");
    s_ticket_claim = { true, false, owned, GetTickCount64(), 0 };
    enter(Phase::Results);
    mem::vcall<void>(hub.object, offsets::HUB_VT_REFILL_TICKETS);   // returns once it has closed
}

void claim_tickets(const Screen& popup) {
    // You may have opened this popup yourself, then it is yours to answer.
    if (!features::farm::claim_tickets || !s_ticket_claim.asked) return;
    const TicketPopup kind   = ticket_popup();
    void* const       widget = mem::read<void*>(address(popup.object) + kind.claim_widget);
    if (!s_ticket_claim.pressed && widget && claim_ready(popup, widget, kind.allowance)) {
        logger::write("[farm] claiming the free tickets\n");
        s_ticket_claim.pressed = true;
        s_ticket_claim.since   = GetTickCount64();
        s_click_claim(widget);
        return;
    }
    if (!s_ticket_claim.pressed && features::farm::pay_tokens &&
        !free_refill_left(popup, kind.allowance)) {
        const Payment payment =
            pay(popup, kind.tokens, "A full ticket refill", s_ticket_claim.paid);
        if (payment == Payment::Refused) {
            mem::vcall<void>(popup.object, offsets::SCREEN_VT_KEY);
            return;
        }
        if (payment == Payment::Sent) {
            s_ticket_claim.pressed = true;
            s_ticket_claim.since   = GetTickCount64();
            return;
        }
    }
    game::solo_rewards::Tickets tickets{};
    const bool arrived = read_tickets(s_place == Place::SpecialEvent
                                          ? features::farm::special_event_hub()
                                          : features::farm::event_hub(), tickets) &&
                         tickets.owned > s_ticket_claim.owned_before;
    if (!arrived && GetTickCount64() - s_ticket_claim.since < kRefillWaitMs) return;
    logger::write("[farm] closing the ticket popup: claim pressed=%d, %u ticket(s), %u before\n",
                  s_ticket_claim.pressed, tickets.owned, s_ticket_claim.owned_before);
    if (arrived && s_ticket_claim.paid)
        notify_paid("Tickets refilled", s_ticket_claim.paid);
    else if (arrived && s_ticket_claim.pressed)
        features::notify::push(features::notify::Kind::Info, "Free tickets claimed", nullptr);
    enter(Phase::Results);
    mem::vcall<void>(popup.object, offsets::SCREEN_VT_KEY);
}

bool short_of_tickets(const Screen& hub) {
    game::solo_rewards::Tickets tickets{};
    return read_tickets(hub.object, tickets) && tickets.owned < tickets.cost;
}

// When there are too few tickets, this gets more or stops the farm.
bool can_pay(const Screen& hub) {
    game::solo_rewards::Tickets tickets{};
    if (!read_tickets(hub.object, tickets)) {
        logger::write("[farm] entering a race, tickets could not be read\n");
        return true;
    }
    if (tickets.owned < tickets.cost && !is_trusted(hub)) return false;
    logger::write("[farm] %u ticket(s) left, a race costs %u\n", tickets.owned, tickets.cost);
    if (tickets.owned >= tickets.cost) {
        s_ticket_claim = {};
        return true;
    }
    const bool in_vain = s_ticket_claim.asked && tickets.owned <= s_ticket_claim.owned_before;
    if (features::farm::claim_tickets && !in_vain &&
        (features::farm::pay_tokens || free_refill_left(hub, ticket_popup().allowance)))
        open_ticket_popup(hub, tickets.owned);
    else
        stop("Not enough tickets for another race");
    return false;
}

void enter_daily_event(const Screen& hub) {
    const std::vector<void*> goals = game::daily_event::goals(hub.object);
    const bool all_won = !goals.empty() && std::all_of(goals.begin(), goals.end(), [](void* goal) {
        return game::daily_event::progress(goal).finished();
    });
    if (all_won) {
        if (!is_trusted(hub)) return;
        finish("Every solo reward of this event is won");
        return;
    }
    // The button may stay inactive without tickets, so it only counts when there are enough.
    if (!short_of_tickets(hub) &&
        std::none_of(std::begin(offsets::EVENT_HUB_RACE_BUTTONS),
                     std::end(offsets::EVENT_HUB_RACE_BUTTONS),
                     [&](uintptr_t button) { return button_shown(hub.object, button); }))
        return;
    if (!can_pay(hub)) return;
    logger::write("[farm] pressing RACE\n");
    s_picked_car = 0;
    enter(Phase::CarSelection);
    s_click_race(hub.object);   // returns once the car list has closed
}

struct Rewards {
    int32_t wins;
    bool    all_won;
};

Rewards count_rewards(const std::vector<void*>& goals,
                      game::solo_rewards::Progress (*progress_of)(void* goal)) {
    Rewards rewards{ 0, !goals.empty() };
    for (void* goal : goals) {
        const game::solo_rewards::Progress progress = progress_of(goal);
        rewards.wins    += progress.claimed;
        rewards.all_won &= progress.finished();
    }
    return rewards;
}

// Rewards for a certain car stay open, and racing on for them would only cost tickets.
bool last_race_won_nothing(const std::vector<void*>& goals, int32_t wins) {
    return features::goals::enabled && !goals.empty() && wins <= s_wins_before;
}

void enter_activation_race(const Screen& hub) {
    if (!short_of_tickets(hub) &&
        std::none_of(std::begin(offsets::ACTIVATION_HUB_NEXT_BUTTONS),
                     std::end(offsets::ACTIVATION_HUB_NEXT_BUTTONS),
                     [&](uintptr_t button) { return button_shown(hub.object, button); }))
        return;

    const std::vector<void*> goals = game::daily_event::goals(hub.object);
    const Rewards rewards = count_rewards(goals, game::daily_event::progress);
    const bool    in_vain = last_race_won_nothing(goals, rewards.wins);
    if ((rewards.all_won || in_vain) && !is_trusted(hub)) return;
    logger::write("[farm] rewards of this race won %d time(s)\n", rewards.wins);
    if (rewards.all_won) {
        finish("Every reward of this race is won");
        return;
    }
    if (in_vain) {
        stop("The last race won nothing, the rewards left may need another car");
        return;
    }
    if (!can_pay(hub)) return;
    s_wins_before = rewards.wins;
    s_picked_car  = 0;
    enter(Phase::CarSelection);
    s_click_activation(hub.object);   // returns once the car list has closed
}

void enter_special_event(const Screen& hub) {
    game::special_event::Stage stage{};
    const bool stage_read = game::special_event::stage(hub.object, stage);
    if ((!stage_read || stage.id != s_event_id ||
         game::special_event::next_claims_autoplay(hub.object)) &&
        !is_trusted(hub))
        return;
    if (!stage_read) {
        stop("The stage could not be read");
        return;
    }
    if (stage.id != s_event_id) {
        stop("Another stage was opened");
        return;
    }
    if (game::special_event::next_claims_autoplay(hub.object)) {
        stop("An autoplay result is waiting to be claimed");
        return;
    }
    if (!short_of_tickets(hub) && !button_shown(hub.object, offsets::VAULT_HUB_NEXT_BUTTON))
        return;

    const std::vector<void*> goals = game::special_event::goals(hub.object);
    const Rewards rewards = count_rewards(goals, game::special_event::progress);
    const bool    in_vain = last_race_won_nothing(goals, rewards.wins);
    if ((stage.completed || rewards.all_won || in_vain) && !is_trusted(hub)) return;
    logger::write("[farm] stage %d: %d of %d condition(s), completed=%d, rewards won %d time(s)\n",
                  stage.id, stage.conditions_met, stage.conditions, stage.completed, rewards.wins);
    if (stage.completed || rewards.all_won) {
        finish("Every reward of this stage is won");
        return;
    }
    if (in_vain) {
        stop("The last race won nothing, the rewards left may need another car");
        return;
    }
    if (!can_pay(hub)) return;
    s_wins_before = rewards.wins;
    s_picked_car  = 0;
    enter(Phase::CarSelection);
    s_click_next(hub.object);   // returns once the car list has closed
}

bool is_event_hub(Place place, const Screen& screen) {
    switch (place) {
        case Place::DailyEvent:   return game::daily_event::is_hub(screen.object);
        case Place::Activation:   return game::daily_event::is_activation_hub(screen.object);
        case Place::SpecialEvent: return game::special_event::is_hub(screen.object);
        default:                  return false;
    }
}

// The hub can stay in front after its button was pressed, or come back without a race.
void retry_hub() {
    if (GetTickCount64() - s_phase_since < kTrustMs) return;
    if (s_hub_retries >= kMaxHubRetries) {
        stop("The event keeps returning to its page without a race");
        return;
    }
    ++s_hub_retries;
    logger::write("[farm] still at the event without a race, retry %d of %d\n", s_hub_retries,
                  kMaxHubRetries);
    // No race was run since the wins were counted, so they must not count as a race won nothing.
    s_wins_before = -1;
    enter(Phase::Results);
}

void play_anyway(const Screen& popup) {
    logger::write("[farm] every flag is won already, playing anyway\n");
    enter(Phase::CarSelection);
    s_click_anyway(popup.object);
}

int32_t id_of_car(void* car) {
    int32_t out = 0;
    return *mem::vcall<int32_t*>(car, offsets::LISTED_CAR_VT_ID, &out);
}

int32_t rank_of_car(void* car) {
    void*  stats_out = nullptr;
    void** stats     = mem::vcall<void**>(car, offsets::LISTED_CAR_VT_STATS, &stats_out);
    if (!stats || !*stats) return 0;
    uint16_t rank_out = 0;
    return *mem::vcall<uint16_t*>(*stats, offsets::CAR_STATS_VT_RANK, &rank_out);
}

bool out_of_fuel(void* car) {
    void*  fuel_out = nullptr;
    void** fuel     = mem::vcall<void**>(car, offsets::LISTED_CAR_VT_FUEL, &fuel_out);
    if (!fuel || !*fuel) return false;
    uint16_t current_out = 0, total_out = 0;
    const uint16_t current   = *mem::vcall<uint16_t*>(*fuel, offsets::FUEL_VT_CURRENT, &current_out);
    const uint16_t total     = *mem::vcall<uint16_t*>(*fuel, offsets::FUEL_VT_TOTAL, &total_out);
    const bool     refilling = mem::vcall<bool>(*fuel, offsets::FUEL_VT_REFILLING);
    if (!refilling && (current > 0 || total == 0)) return false;
    logger::write("[farm] car %d has no fuel (%u/%u, refilling=%d)\n", id_of_car(car), current,
                  total, refilling);
    return true;
}

bool can_drive(void* car) {
    return game::garage::is_owned(car) ||
           mem::vcall<bool>(car, offsets::LISTED_CAR_VT_FREE_TRY);
}

bool may_switch_cars() { return s_mode != Mode::Career || features::farm::next_event; }

enum class Tank { Fuelled, NotTriedYet, Any };

// The car the run was started with, then the strongest one. 0 when none is left.
int32_t choose_car(const Screen& list, Tank tank) {
    int32_t best = 0, best_rank = -1, locked = 0;
    const uintptr_t end = mem::read<uintptr_t>(address(list.object) + offsets::CAR_LIST_CARS_END);
    for (uintptr_t entry = mem::read<uintptr_t>(address(list.object) + offsets::CAR_LIST_CARS_BEGIN);
         entry < end; entry += sizeof(void*)) {
        void* car = mem::read<void*>(entry);
        if (!can_drive(car)) continue;
        const int32_t id = id_of_car(car);
        if (contains(s_refused_cars, id)) continue;
        if (tank != Tank::Any && contains(s_empty_cars, id)) continue;
        if (id != s_car_id && !may_switch_cars()) continue;
        if (s_place == Place::Multiplayer && game::multiplayer::car_locked(list.object, car)) {
            ++locked;
            continue;
        }
        if (tank == Tank::Fuelled && out_of_fuel(car)) continue;
        if (id == s_car_id) return id;
        const int32_t rank = rank_of_car(car);
        if (rank > best_rank) {
            best      = id;
            best_rank = rank;
        }
    }
    if (locked) logger::write("[farm] %d car(s) need a higher division\n", locked);
    return best;
}

void pick_car(const Screen& list) {
    // The preferred car can be taken at once; any other choice needs the whole list.
    if (!shown_for(list, kListSettleMs) &&
        (!s_car_id || choose_car(list, Tank::Fuelled) != s_car_id))
        return;
    // An empty car is only worth opening for its refill popup.
    const bool    can_refill = features::farm::claim_refills &&
                               free_refill_left(list, offsets::ALLOWANCE_FUEL_REFILL);
    int32_t       car_id     = choose_car(list, can_refill ? Tank::NotTriedYet : Tank::Fuelled);
    s_pay_car = 0;
    if (!car_id && features::farm::claim_refills && features::farm::pay_tokens)
        s_pay_car = car_id = choose_car(list, Tank::Any);
    if (!car_id && !is_trusted(list)) return;
    if (!car_id && s_mode != Mode::Career) {
        stop(s_mode == Mode::Multiplayer ? "No car your division allows has fuel left"
                                         : "No car this event allows has fuel left");
        return;
    }
    if (!car_id && !features::farm::next_event) {
        stop("The car is out of fuel or not allowed in this event");
        return;
    }
    if (!car_id) {
        logger::write("[farm] no car for event %d, going back to the map\n", s_event_id.load());
        s_played_events.push_back(s_event_id);
        enter(Phase::Results);
        mem::vcall<void>(list.object, offsets::SCREEN_VT_KEY);
        return;
    }
    logger::write("[farm] picking car %d\n", car_id);
    s_picked_car = car_id;
    s_only_car   = false;
    enter(Phase::CarSelection);
    s_click_car(static_cast<uint8_t*>(list.object) + offsets::CAR_LIST_CLICKS, &car_id);
}

void leave_car(const Screen& cars, std::vector<int32_t>& excluded, const char* why) {
    if (s_only_car && s_mode != Mode::Career) {
        char reason[64];
        snprintf(reason, sizeof(reason), "The only car for this race %s", why);
        stop(reason);
        return;
    }
    logger::write("[farm] car %d %s, going back to the list\n", s_picked_car, why);
    excluded.push_back(s_picked_car);
    enter(Phase::CarSelection);
    mem::vcall<void>(cars.object, offsets::SCREEN_VT_KEY);
}

bool may_refill(const Screen& cars) {
    if (!features::farm::claim_refills || s_refill_car == s_picked_car) return false;
    void* service = mem::read<void*>(address(cars.object) + offsets::CAR_SELECTION_SERVICE);
    if (!service || mem::vcall<bool>(service, offsets::CAR_SERVICE_VT_OTHER_REFILL)) {
        logger::write("[farm] this car uses a refill popup the farm does not know\n");
        return false;
    }
    return s_pay_car == s_picked_car || free_refill_left(cars, offsets::ALLOWANCE_FUEL_REFILL);
}

void open_refill(const Screen& cars) {
    logger::write("[farm] car %d is out of fuel, opening the refill popup\n", s_picked_car);
    s_refill_car     = s_picked_car;
    s_refill_since   = GetTickCount64();
    s_refill_claimed = false;
    s_refill_paid    = 0;
    enter(Phase::CarSelection);
    s_click_skip(cars.object);   // returns once the popup has closed
}

// The popup closes by itself once the tank is no longer empty.
void claim_refill(const Screen& popup) {
    // You may have opened this popup yourself, then it is yours to answer.
    if (!features::farm::claim_refills || !s_refill_car || s_refill_car != s_picked_car) return;
    void* widget = mem::read<void*>(address(popup.object) + offsets::REFILL_CLAIM_WIDGET);
    if (!s_refill_claimed && widget &&
        claim_ready(popup, widget, offsets::ALLOWANCE_FUEL_REFILL)) {
        logger::write("[farm] claiming the free refill for car %d\n", s_refill_car);
        s_refill_claimed = true;
        s_refill_since   = GetTickCount64();
        s_click_claim(widget);
        return;
    }
    if (!s_refill_claimed && !s_refill_paid && s_pay_car == s_picked_car &&
        features::farm::pay_tokens && !free_refill_left(popup, offsets::ALLOWANCE_FUEL_REFILL)) {
        const TokenButton button{ offsets::REFILL_TOKENS_BUTTON, s_click_pay_fuel };
        const Payment     payment = pay(popup, button, "A fuel refill", s_refill_paid);
        if (payment == Payment::Refused) mem::vcall<void>(popup.object, offsets::SCREEN_VT_KEY);
        if (payment == Payment::Sent) s_refill_since = GetTickCount64();
        // The popup is gone, unless you declined.
        if (payment != Payment::NotReady) return;
    }
    if (GetTickCount64() - s_refill_since < kRefillWaitMs) return;
    logger::write("[farm] the tank was not refilled (claim pressed=%d), closing the popup\n",
                  s_refill_claimed);
    enter(Phase::CarSelection);
    mem::vcall<void>(popup.object, offsets::SCREEN_VT_KEY);
}

void start_race(const Screen& cars) {
    void* selected = mem::read<void*>(address(cars.object) + offsets::CAR_SELECTION_CAR);
    if (!selected) {
        // A FREE TRY loaner the league disallows opens a preview with no selectable car. Don't
        // sit on it until the step timeout fires: drop the car and go back for the next one.
        if (s_place == Place::Multiplayer && s_picked_car &&
            GetTickCount64() - cars.shown_at >= kStartWaitMs)
            leave_car(cars, s_refused_cars, "cannot be raced in this league");
        return;
    }
    const int32_t car_id = id_of_car(selected);
    // The game can skip the car list and open a car by itself.
    if (!s_picked_car) {
        logger::write("[farm] the game opened car %d by itself\n", car_id);
        if (car_id != s_car_id && !may_switch_cars()) {
            enter(Phase::CarSelection);
            mem::vcall<void>(cars.object, offsets::SCREEN_VT_KEY);
            return;
        }
        s_picked_car = car_id;
        s_only_car   = true;
    }
    if (car_id != s_picked_car) {
        if (!is_trusted(cars)) return;
        logger::write("[farm] car %d is selected, expected %d\n", car_id, s_picked_car);
        stop("The game selected a different car");
        return;
    }
    // The popup closes before the server has answered, and START is only back after that.
    if (s_refill_paid && s_refill_car == car_id &&
        GetTickCount64() - s_refill_since < kRefillWaitMs &&
        !button_shown(cars.object, offsets::CAR_SELECTION_START))
        return;
    if (button_shown(cars.object, offsets::CAR_SELECTION_SKIP)) {
        if (!is_trusted(cars)) return;
        if (s_only_car && s_refill_car != car_id && features::farm::claim_refills &&
            features::farm::pay_tokens && !free_refill_left(cars, offsets::ALLOWANCE_FUEL_REFILL))
            s_pay_car = car_id;
        if (may_refill(cars)) open_refill(cars);
        else if (s_pay_car == car_id)
            stop(s_refill_paid ? "The fuel you paid for did not arrive"
                               : "The fuel refill could not be paid for");
        else leave_car(cars, s_empty_cars, "is out of fuel");
        return;
    }
    if (!button_shown(cars.object, offsets::CAR_SELECTION_START)) {
        if (GetTickCount64() - cars.shown_at >= kStartWaitMs)
            leave_car(cars, s_refused_cars, "cannot start");
        return;
    }
    if (s_refill_claimed && s_refill_car == car_id) {
        logger::write("[farm] car %d has fuel again\n", car_id);
        features::notify::push(features::notify::Kind::Info, "Fuel refill claimed", nullptr);
    }
    if (s_refill_paid && s_refill_car == car_id) notify_paid("Fuel refilled", s_refill_paid);
    std::erase(s_empty_cars, car_id);
    s_refill_car     = 0;
    s_refill_claimed = false;
    s_refill_paid    = 0;
    s_pay_car        = 0;
    logger::write("[farm] pressing START with car %d\n", car_id);
    enter(Phase::Starting);
    s_click_start(cars.object);
}

// Leaving a car the game opened by itself leads back to the map instead of the car list.
void skip_event() {
    if (!features::farm::next_event) {
        stop("This event cannot be started with your car");
        return;
    }
    logger::write("[farm] event %d cannot be started, skipping it\n", s_event_id.load());
    s_played_events.push_back(s_event_id);
    enter(Phase::Results);
}

const char* timeout_reason(Phase phase) {
    switch (phase) {
        case Phase::Results:      return "The map or event did not open after the race";
        case Phase::CarSelection: return "A popup the farm does not know is open";
        case Phase::Starting:     return "The race did not start";
        default:                  return "The race was left";
    }
}

struct PlaceScreens {
    uintptr_t car_list;
    uintptr_t car_selection;
};

PlaceScreens screens_of(Place place) {
    switch (place) {
        case Place::Career:
            return { offsets::CAR_LIST_VTABLE_RVA, offsets::CAR_SELECTION_VTABLE_RVA };
        case Place::DailyEvent:
            return { offsets::EVENT_CAR_LIST_VTABLE_RVA, offsets::EVENT_CAR_SELECTION_VTABLE_RVA };
        case Place::Activation:
            return { offsets::ACTIVATION_CAR_LIST_VTABLE_RVA,
                     offsets::EVENT_CAR_SELECTION_VTABLE_RVA };
        case Place::Multiplayer:
            return { offsets::MULTIPLAYER_CAR_LIST_VTABLE_RVA,
                     offsets::MULTIPLAYER_CAR_SELECTION_VTABLE_RVA };
        default:
            return { offsets::VAULT_CAR_LIST_VTABLE_RVA, offsets::VAULT_CAR_SELECTION_VTABLE_RVA };
    }
}

int32_t local_minute() {
    SYSTEMTIME local{};
    GetLocalTime(&local);
    return local.wHour * 60 + local.wMinute;
}

// Counted from when the farm was turned on, so the time may be past midnight.
bool stop_time_reached() {
    constexpr int32_t kDay  = 24 * 60;
    const int32_t     stop  = features::farm::stop_at_hour * 60 + features::farm::stop_at_minute;
    const int32_t     start = s_start_minute;
    return (local_minute() - start + kDay) % kDay >= (stop - start + kDay) % kDay;
}

void begin_run() {
    s_played_events.clear();
    s_empty_cars.clear();
    s_refused_cars.clear();
    s_picked_car     = 0;
    s_only_car       = false;
    s_refill_car     = 0;
    s_refill_claimed = false;
    s_refill_paid    = 0;
    s_pay_car        = 0;
    s_ticket_claim   = {};
    s_wins_before    = -1;
    s_hub_retries    = 0;
    s_ready_since    = 0;
}

// The farm picks cars before the first race is announced, so the run has to begin earlier here.
void begin_multiplayer_run() {
    if (s_fresh_run.exchange(false)) begin_run();
    s_place    = Place::Multiplayer;
    s_event_id = 0;
    s_car_id   = 0;
}

bool stops_at_promotion(const Screen& screen) {
    if (!features::farm::stop_on_promotion ||
        std::find(std::begin(offsets::MULTIPLAYER_PROMOTED_VTABLE_RVAS),
                  std::end(offsets::MULTIPLAYER_PROMOTED_VTABLE_RVAS), screen.vtable - s_base) ==
            std::end(offsets::MULTIPLAYER_PROMOTED_VTABLE_RVAS))
        return false;
    finish("You were promoted in the Multiplayer Series");
    return true;
}

void press_ready(const Screen& hub, ULONGLONG now) {
    if (s_ready_since && now - s_ready_since < kStartWaitMs) return;
    void* const panel = game::multiplayer::series_panel(hub.object);
    if (!panel || !button_shown(panel, offsets::SERIES_PANEL_PLAY_BUTTON)) return;
    logger::write("[farm] pressing GET READY\n");
    s_ready_since = now;
    mem::vcall<void>(panel, offsets::SERIES_PANEL_VT_PLAY);   // returns once the car list has closed
}

bool is_car_list(uintptr_t vtable_rva) {
    for (const Place place : { Place::Career, Place::DailyEvent, Place::SpecialEvent,
                               Place::Activation, Place::Multiplayer })
        if (vtable_rva == screens_of(place).car_list) return true;
    return false;
}

// These have no button the farm could check before it acts.
ULONGLONG settle_ms(const Screen& screen) {
    const uintptr_t kind = screen.vtable - s_base;
    if (kind == offsets::SPEND_POPUP_VTABLE_RVA) return kTrustMs;
    if (is_map(screen) || kind == offsets::REPLAY_POPUP_VTABLE_RVA) return kListSettleMs;
    return kSettleMs;
}

// Every look at these writes to the log.
bool is_checked_slowly(const Screen& screen) {
    const uintptr_t kind = screen.vtable - s_base;
    return is_car_list(kind) || kind == offsets::REFILL_POPUP_VTABLE_RVA ||
           kind == offsets::EVENT_TICKET_POPUP_VTABLE_RVA ||
           kind == offsets::VAULT_TICKET_POPUP_VTABLE_RVA;
}

const Screen* front() {
    forget(nullptr);
    if (std::any_of(s_screens.begin(), s_screens.end(), is_changing)) return nullptr;
    // A screen under a popup takes no input, so the last one that does is the one in front.
    const auto screen = std::find_if(s_screens.rbegin(), s_screens.rend(), is_clickable);
    return screen == s_screens.rend() ? nullptr : &*screen;
}

// The screen in front, once it has settled. Null while there is nothing to act on.
const Screen* settled_front(ULONGLONG now) {
    const Screen* const front = ::front();
    if (!front || !shown_for(*front, settle_ms(*front))) return nullptr;
    if (is_checked_slowly(*front)) s_next_tick = now + kSlowTickMs;
    return front;
}

void enter_multiplayer(ULONGLONG now) {
    begin_multiplayer_run();
    const Screen* const front = settled_front(now);
    if (!front) return;
    const Screen    top  = *front;
    const uintptr_t kind = top.vtable - s_base;
    if (kind == offsets::MULTIPLAYER_HUB_VTABLE_RVA) {
        press_ready(top, now);
    } else if (kind == offsets::MULTIPLAYER_CAR_LIST_VTABLE_RVA) {
        pick_car(top);
    } else if (kind == offsets::MULTIPLAYER_CAR_SELECTION_VTABLE_RVA) {
        s_picked_car = 0;
        enter(Phase::CarSelection);
        start_race(top);
    } else if (s_races > 0 && !stops_at_promotion(top)) {
        press_next(top);   // a league change can also show up over the main menu
    }
}

void join_race(const CurrentRace& race) {
    if (race.mode != s_mode) {
        if (s_phase != Phase::WaitingForRace) stop("A race of another kind was started");
        return;
    }
    if (s_fresh_run.exchange(false)) begin_run();
    if (s_phase == Phase::WaitingForRace) {
        s_place    = race.place;
        s_event_id = race.event_id;
        s_car_id   = race.car_id;
        logger::write("[farm] starting from event %d with car %d\n", race.event_id, race.car_id);
    } else if (race.place != s_place || race.event_id != s_event_id) {
        logger::write("[farm] event %d started with car %d\n", race.event_id, race.car_id);
        stop("A different event was started");
        return;
    }
    if (!contains(s_played_events, race.event_id)) s_played_events.push_back(race.event_id);
    logger::write("[farm] event %d is running with car %d\n", race.event_id, race.car_id);
    s_hub_retries = 0;
    enter(Phase::Racing);
}

bool take_over_running_race() {
    if (!s_current_race || s_current_race->mode != s_mode || !game::race_running()) return false;
    logger::write("[farm] taking over the %s race that is already running\n", mode_name(s_mode));
    join_race(*s_current_race);
    return true;
}

// Opening an event only returns after the next screen has closed, and the ticks for that
// screen arrive in the meantime. So nothing here may rely on state from before a click.
void tick() {
    const ULONGLONG now = GetTickCount64();
    if (!s_enabled || now < s_next_tick) return;
    s_next_tick = now + kTickMs;

    if (s_mode == Mode::Multiplayer && features::farm::stop_at_time_enabled && stop_time_reached()) {
        if (s_phase == Phase::Racing || s_phase == Phase::Starting) {
            s_stop_after_race = true;
        } else {
            finish("The selected local time was reached");
            return;
        }
    }
    if (s_phase == Phase::WaitingForRace) {
        if (take_over_running_race()) return;
        if (s_mode == Mode::Multiplayer) enter_multiplayer(now);
        return;
    }

    const Phase phase = s_phase;
    if (phase == Phase::Racing && game::race_running()) {
        s_phase_since = GetTickCount64();
        return;
    }
    if (GetTickCount64() - s_phase_since > kStepTimeoutMs) {
        if (!s_screens.empty())
            logger::write("[farm] top screen: vt=+0x%llx\n",
                          static_cast<unsigned long long>(s_screens.back().vtable - s_base));
        stop(timeout_reason(phase));
        return;
    }
    if (phase == Phase::Racing && s_place == Place::Multiplayer) return;

    // Every press enters a phase first, and its screen can stay clickable while it closes.
    if (GetTickCount64() - s_phase_since < kPressGapMs) return;
    const Screen* const front = settled_front(now);
    if (!front) return;
    const Screen top = *front;
    const uintptr_t top_rva = top.vtable - s_base;
    if (s_place == Place::Multiplayer && stops_at_promotion(top)) return;
    // The game asks again above a certain price, from inside the token button's handler.
    if (s_paying) {
        if (top.vtable - s_base != offsets::SPEND_POPUP_VTABLE_RVA) return;
        logger::write("[farm] confirming the purchase\n");
        s_click_spend_yes(top.object);
        return;
    }

    const Place place  = s_place;
    const bool  career = place == Place::Career;
    if (place == Place::Multiplayer && top_rva == offsets::MULTIPLAYER_HUB_VTABLE_RVA) {
        logger::write("[farm] back at the Multiplayer hub\n");
        s_ready_since = 0;
        enter(Phase::WaitingForRace);
        return;
    }
    if (phase == Phase::Results) {
        if (place == Place::Multiplayer &&
            (top_rva == offsets::MAIN_MENU_SCREEN_VTABLE_RVA ||
             top_rva == offsets::MAIN_MENU_BACKGROUND_VTABLE_RVA)) {
            logger::write("[farm] waiting for the Multiplayer hub to return\n");
            s_ready_since = 0;
            enter(Phase::WaitingForRace);
        } else if (career && is_map(top)) open_event(top);
        else if (place == Place::DailyEvent && game::daily_event::is_hub(top.object))
            enter_daily_event(top);
        else if (place == Place::Activation && game::daily_event::is_activation_hub(top.object))
            enter_activation_race(top);
        else if (place == Place::SpecialEvent && game::special_event::is_hub(top.object))
            enter_special_event(top);
        else if (!career && top.vtable - s_base == ticket_popup().vtable)
            claim_tickets(top);
        else press_next(top);
    } else if (phase == Phase::CarSelection) {
        const uintptr_t    kind    = top.vtable - s_base;
        const PlaceScreens screens = screens_of(place);
        if (career && is_map(top))
            skip_event();
        else if (is_event_hub(place, top))
            retry_hub();
        else if (career && kind == offsets::REPLAY_POPUP_VTABLE_RVA)
            play_anyway(top);
        else if (kind == screens.car_list ||
                 (place == Place::Activation && kind == offsets::EVENT_CAR_LIST_VTABLE_RVA))
            pick_car(top);
        else if (kind == screens.car_selection)
            start_race(top);
        else if (kind == offsets::REFILL_POPUP_VTABLE_RVA)
            claim_refill(top);
    }
}

void* topmost(bool (*matches)(const void* screen)) {
    forget(nullptr);
    const auto screen = std::find_if(s_screens.rbegin(), s_screens.rend(),
                                     [&](const Screen& s) { return matches(s.object); });
    return screen == s_screens.rend() ? nullptr : screen->object;
}

Place place_of_race(Mode mode) {
    switch (mode) {
        case Mode::Career:       return Place::Career;
        case Mode::SpecialEvent: return Place::SpecialEvent;
        case Mode::Multiplayer:  return Place::Multiplayer;
        default:
            return topmost(game::daily_event::is_activation_hub) ? Place::Activation
                                                                 : Place::DailyEvent;
    }
}

struct LoopCalls {
    uint32_t passed;
    uint32_t other_caller;
    uint32_t other_thread;
    uint32_t closing;
};
LoopCalls s_loop_calls{};

size_t hk_loop_depth(void* loop) {
    hookguard::Scope guard;
    const uintptr_t caller = address(CALLER_ADDRESS());
    const size_t    depth  = o_loop_depth(loop);
    // A loop on its way out must not be entered again.
    if (caller != s_base + offsets::LOOP_FRAME_RETURN_RVA) {
        ++s_loop_calls.other_caller;
    } else if (GetCurrentThreadId() != s_game_thread) {
        ++s_loop_calls.other_thread;
    } else if (s_open_depth(loop) != depth) {
        ++s_loop_calls.closing;
    } else {
        ++s_loop_calls.passed;
        features::restart::tick();
        features::best_time::tick_screens();
        tick();
        features::reconnect::tick();
        features::player_profile::tick();
    }
    return depth;
}

} // namespace

void features::farm::install_hook(uintptr_t base) {
    s_base = base;
    game::daily_event::init(base);
    game::special_event::init(base);
    game::refill_popup::init(base);
    game::multiplayer::init(base);
    for (const uintptr_t rva : { offsets::SCREEN_CLICKABLE_RVA, offsets::MAP_PLAY_CLICK_RVA,
                                 offsets::MAP_SELECT_RVA, offsets::CAR_LIST_CLICK_RVA,
                                 offsets::REPLAY_ANYWAY_CLICK_RVA,
                                 offsets::EVENT_HUB_RACE_CLICK_RVA,
                                 offsets::VAULT_HUB_NEXT_CLICK_RVA,
                                 offsets::ACTIVATION_HUB_NEXT_CLICK_RVA,
                                 offsets::CAR_SELECTION_START_CLICK_RVA,
                                 offsets::CAR_SELECTION_SKIP_CLICK_RVA,
                                 offsets::CLAIM_BUTTON_CLICK_RVA,
                                 offsets::CLAIM_WIDGET_BUTTON_RVA,
                                 offsets::REFILL_TOKENS_CLICK_RVA,
                                 offsets::EVENT_TICKET_TOKENS_CLICK_RVA,
                                 offsets::VAULT_TICKET_TOKENS_CLICK_RVA,
                                 offsets::SPEND_POPUP_YES_CLICK_RVA,
                                 offsets::LOOP_DEPTH_OPEN_RVA })
        if (!mem::is_executable_address(base, base + rva)) {
            logger::write("[farm] no usable screen functions on this build\n");
            return;
        }
    s_is_clickable = reinterpret_cast<IsClickable_t>(base + offsets::SCREEN_CLICKABLE_RVA);
    s_click_play   = reinterpret_cast<Click_t>(base + offsets::MAP_PLAY_CLICK_RVA);
    s_click_start  = reinterpret_cast<Click_t>(base + offsets::CAR_SELECTION_START_CLICK_RVA);
    s_click_anyway = reinterpret_cast<Click_t>(base + offsets::REPLAY_ANYWAY_CLICK_RVA);
    s_click_race   = reinterpret_cast<Click_t>(base + offsets::EVENT_HUB_RACE_CLICK_RVA);
    s_click_next   = reinterpret_cast<Click_t>(base + offsets::VAULT_HUB_NEXT_CLICK_RVA);
    s_click_activation = reinterpret_cast<Click_t>(base + offsets::ACTIVATION_HUB_NEXT_CLICK_RVA);
    s_select_event = reinterpret_cast<SelectEvent_t>(base + offsets::MAP_SELECT_RVA);
    s_click_car    = reinterpret_cast<ClickCar_t>(base + offsets::CAR_LIST_CLICK_RVA);
    s_click_skip   = reinterpret_cast<Click_t>(base + offsets::CAR_SELECTION_SKIP_CLICK_RVA);
    s_click_claim  = reinterpret_cast<Click_t>(base + offsets::CLAIM_BUTTON_CLICK_RVA);
    s_click_pay_fuel = reinterpret_cast<Click_t>(base + offsets::REFILL_TOKENS_CLICK_RVA);
    s_click_pay_event_tickets =
        reinterpret_cast<Click_t>(base + offsets::EVENT_TICKET_TOKENS_CLICK_RVA);
    s_click_pay_vault_tickets =
        reinterpret_cast<Click_t>(base + offsets::VAULT_TICKET_TOKENS_CLICK_RVA);
    s_click_spend_yes = reinterpret_cast<Click_t>(base + offsets::SPEND_POPUP_YES_CLICK_RVA);
    s_widget_button = reinterpret_cast<WidgetButton_t>(base + offsets::CLAIM_WIDGET_BUTTON_RVA);
    s_open_depth   = reinterpret_cast<LoopDepth_t>(base + offsets::LOOP_DEPTH_OPEN_RVA);

    // Without the closing hook a closed screen could still be clicked, so it comes first.
    s_hooked = hook::create("screen_closing", base, offsets::SCREEN_CLOSING_RVA,
                            hk_screen_closing, &o_screen_closing) &&
               hook::create("screen_opened", base, offsets::SCREEN_OPENED_RVA,
                            hk_screen_opened, &o_screen_opened) &&
               hook::create("screen_state", base, offsets::SCREEN_STATE_RVA,
                            hk_screen_state, &o_screen_state) &&
               hook::create("loop_depth", base, offsets::LOOP_DEPTH_RVA,
                            hk_loop_depth, &o_loop_depth);
}

bool features::farm::available() { return s_hooked && features::goals::available(); }

bool features::farm::enabled() { return s_enabled; }

bool features::farm::enabled(Mode mode) { return s_enabled && s_mode == mode; }

void features::farm::disable() {
    // A run that never got to a race leaves nothing to sum up.
    if (end_run(s_started_at ? "Turned off" : "")) logger::write("[farm] turned off\n");
}

void features::farm::set_enabled(Mode mode, bool on) {
    disable();
    if (!on) return;
    s_mode      = mode;
    s_races     = 0;
    s_tokens_spent = 0;
    s_fresh_run = true;
    s_stop_after_race = false;
    s_start_minute = local_minute();
    s_event_id = 0;
    s_started_at = 0;
    s_last_finish_at = 0;
    enter(Phase::WaitingForRace);
    s_enabled = true;
    logger::write("[farm] turned on, waiting for a %s race\n", mode_name(mode));
}

void* features::farm::event_hub() {
    return topmost([](const void* screen) {
        return game::daily_event::is_hub(screen) || game::daily_event::is_activation_hub(screen);
    });
}

void* features::farm::special_event_hub() { return topmost(game::special_event::is_hub); }

void* features::farm::front_screen() {
    const Screen* const screen = front();
    return screen ? screen->object : nullptr;
}

void* features::farm::clickable_screen(uintptr_t slot, uintptr_t function_rva, uint64_t shown_ms) {
    forget(nullptr);
    const ULONGLONG now    = GetTickCount64();
    const auto      screen = std::find_if(s_screens.rbegin(), s_screens.rend(), [&](const Screen& s) {
        uintptr_t function = 0;
        return mem::safe_read(s.vtable + slot, &function, sizeof(function)) &&
               function == s_base + function_rva && now - s.shown_at >= shown_ms && is_clickable(s);
    });
    return screen == s_screens.rend() ? nullptr : screen->object;
}

void features::farm::log_screens(uintptr_t slot) {
    logger::write("[screens] %d open, message loop: %u calls let through, %u from elsewhere, "
                  "%u on another thread, %u while closing\n", static_cast<int>(s_screens.size()),
                  s_loop_calls.passed, s_loop_calls.other_caller, s_loop_calls.other_thread,
                  s_loop_calls.closing);
    const ULONGLONG now = GetTickCount64();
    for (auto s = s_screens.rbegin(); s != s_screens.rend(); ++s) {
        const bool alive    = mem::has_vtable(s->object, s->vtable);
        uintptr_t  function = 0;
        mem::safe_read(s->vtable + slot, &function, sizeof(function));
        logger::write("[screens]   vt=+0x%llx alive=%d clickable=%d shown for %llu ms, slot "
                      "0x%llx=+0x%llx\n", static_cast<unsigned long long>(s->vtable - s_base), alive,
                      alive && is_clickable(*s), now - s->shown_at,
                      static_cast<unsigned long long>(slot),
                      static_cast<unsigned long long>(function - s_base));
    }
}

features::farm::Status features::farm::status() {
    Status now{};
    now.phase          = s_phase;
    now.event_id       = s_event_id;
    now.races          = s_races;
    now.tokens_spent   = s_tokens_spent;
    now.mode           = s_mode;
    now.running        = s_enabled;
    now.started_at     = s_started_at;
    now.last_finish_at = s_last_finish_at;
    now.race_time_us   = s_race_time_us;
    AcquireSRWLockShared(&s_end_lock);
    now.ended_at = s_ended_at;
    snprintf(now.end_reason, sizeof(now.end_reason), "%s", s_end_reason);
    ReleaseSRWLockShared(&s_end_lock);
    return now;
}

void features::farm::dismiss_summary() {
    AcquireSRWLockExclusive(&s_end_lock);
    s_end_reason[0] = '\0';
    ReleaseSRWLockExclusive(&s_end_lock);
}

bool features::farm::driving() { return s_enabled && s_phase == Phase::Racing; }

void features::farm::race_tick(uintptr_t car, int64_t delta_us) {
    if (!s_current_race || delta_us <= 0) return;
    if (s_race_time_us == 0) {
        const Vec3 v = game::car::velocity(car);
        if (std::hypot(v.x, v.y, v.z) < kMovingSpeed) return;
    }
    // A multiplayer race can go on after the player's finish, with the car's position at zero.
    const Vec3 position = game::car::position(car);
    if (position.x == 0.0f && position.y == 0.0f && position.z == 0.0f) return;
    s_race_time_us += delta_us;
}

void features::farm::race_started(Mode mode, int32_t event_id, int32_t car_id) {
    const Place place = place_of_race(mode);
    if (place == Place::Activation) mode = Mode::SpecialEvent;
    s_current_race = CurrentRace{ mode, place, event_id, car_id };
    s_race_time_us = 0;
    if (s_enabled) join_race(*s_current_race);
}

void features::farm::race_cancelled() { s_current_race.reset(); }

void features::farm::race_finished() {
    s_current_race.reset();
    if (!driving()) return;
    s_last_finish_at = GetTickCount64();
    const int32_t races = ++s_races;
    logger::write("[farm] race %d finished\n", races);
    enter(Phase::Results);
    if (s_stop_after_race) {
        s_stop_after_race = false;
        finish("The selected local time was reached");
        return;
    }
    if (race_limit > 0 && races >= race_limit) {
        char detail[48];
        snprintf(detail, sizeof(detail), "%d race%s completed", races, races == 1 ? "" : "s");
        finish(detail);
    }
}

void features::farm::multiplayer_matchmaking_started() {
    if (!s_enabled || s_mode != Mode::Multiplayer) return;
    if (s_phase == Phase::Racing) return;
    begin_multiplayer_run();
    logger::write("[farm] Multiplayer matchmaking started\n");
    enter(Phase::Starting);
}

void features::farm::multiplayer_matchmaking_cancelled() {
    if (s_enabled && s_mode == Mode::Multiplayer && s_phase != Phase::WaitingForRace)
        stop("Multiplayer matchmaking or the race was cancelled");
}

void features::farm::multiplayer_rewards_claim_requested() {
    if (s_enabled && s_mode == Mode::Multiplayer && features::farm::stop_on_series_rewards)
        finish("A Multiplayer Series reward claim request was sent");
}
