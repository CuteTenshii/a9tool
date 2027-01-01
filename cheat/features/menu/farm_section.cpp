#include "sections.h"
#include "../farm.h"
#include "../farm_hud.h"
#include "../../game/requests.h"
#include <imgui.h>
#include <algorithm>

static void render_career_choice(bool& changed) {
    using namespace features::farm;
    if (ImGui::RadioButton("Next event", next_event)) next_event = changed = true;
    ImGui::SetItemTooltip("Plays each unlocked event on the map that still has flags to win.\n"
                          "Takes another car of yours when the first one is out of fuel.");
    ImGui::SameLine();
    if (ImGui::RadioButton("Same event", !next_event)) {
        next_event = false;
        changed    = true;
    }
    ImGui::SetItemTooltip("Repeats the race you start until the car is out of fuel.\n"
                          "Only a few credits once you have its flags.");
}

static void render_farm_mode(const char* label, features::farm::Mode mode, const char* tooltip) {
    const bool active = features::farm::enabled(mode);
    // Turning on the mode that is already running would start a new run.
    if (ImGui::RadioButton(label, active) && !active) features::farm::set_enabled(mode, true);
    ImGui::SetItemTooltip("%s", tooltip);
}

void features::menu::farm_section(bool& changed) {
    using namespace features::farm;
    ImGui::TextUnformatted("Auto-farm");
    ImGui::BeginDisabled(!available());
    if (ImGui::RadioButton("Off", !enabled())) disable();
    render_farm_mode("Career race", Mode::Career,
                     "Start a career race with the car you want: the auto-pilot drives\n"
                     "it, then the next one starts by itself. Unknown popups are left\n"
                     "to you. Only spends tokens if you allow it below.\n"
                     "Turned on during a career race, it takes that race over.");
    render_farm_mode("Daily event", Mode::DailyEvent,
                     "Start a race in a daily event: that event is repeated until its\n"
                     "solo rewards are won, or tickets or fuel run out. Turn on\n"
                     "\"Complete all race goals\" to win them all. Only spends tokens\n"
                     "if you allow it below.\n"
                     "Turned on during a daily event race, it takes that race over.");
    ImGui::BeginDisabled(!game::requests::special_events_available());
    render_farm_mode("Special event", Mode::SpecialEvent,
                     "Start a race in a Showroom event, or in an event made of several\n"
                     "races: that stage or race is repeated until its rewards are\n"
                     "won, or tickets or fuel run out. Turn on\n"
                     "\"Complete all race goals\" to win them all. Only spends tokens\n"
                     "if you allow it below.\n"
                     "Turned on during such a race, it takes that race over.");
    ImGui::EndDisabled();
    render_farm_mode("Multiplayer Series", Mode::Multiplayer,
                     "Open the Multiplayer Series page. The farm presses GET READY, chooses a\n"
                     "fuelled car, drives the match, goes through the results and starts over.\n"
                     "Turned on during a match, it takes that match over.");
    ImGui::EndDisabled();
    if (!available()) {
        ImGui::TextDisabled("Auto-farm: not available on this game build");
        return;
    }
    changed |= ImGui::Checkbox("Show farm status window", &features::farm_hud::enabled);
    ImGui::SetItemTooltip("Shows the farm's progress in a small window, also while this menu is\n"
                          "closed. Drag it while the menu is open. After a run it stays up with\n"
                          "the reason the farm ended until you close it.");
    if (!enabled()) return;

    ImGui::Indent();
    if (enabled(Mode::Career)) render_career_choice(changed);
    changed |= ImGui::Checkbox("Claim free fuel refills", &claim_refills);
    ImGui::SetItemTooltip("Refills an empty tank with the free \"Claim\" button while the game\n"
                          "still offers one, then races on with the same car.");
    const bool show_tickets = !enabled(Mode::Career) && !enabled(Mode::Multiplayer);
    if (show_tickets) {
        changed |= ImGui::Checkbox("Claim free ticket refills", &claim_tickets);
        ImGui::SetItemTooltip("Refills tickets with the free \"Claim\" button once too few are left\n"
                              "for a race, while the game still offers one.");
    }
    if (claim_refills || (claim_tickets && show_tickets)) {
        ImGui::Indent();
        changed |= ImGui::Checkbox("Then pay with tokens", &pay_tokens);
        ImGui::SetItemTooltip("Spends your real tokens once no free claim is left. Fuel: only when\n"
                              "no other car has any. Tickets: always a full refill, so you pay\n"
                              "for every missing ticket.");
        ImGui::BeginDisabled(!pay_tokens);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
        ImGui::InputInt("Tokens to spend at most", &token_limit, 10, 100);
        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
        if (token_limit < 0) token_limit = 0;
        ImGui::SetItemTooltip("Per farm run. The farm stops before a refill that would go over it.");
        ImGui::EndDisabled();
        ImGui::Unindent();
    }
    if (enabled(Mode::Multiplayer)) {
        changed |= ImGui::Checkbox("Stop on promotion", &stop_on_promotion);
        changed |= ImGui::Checkbox("Stop after a series reward claim", &stop_on_series_rewards);
        ImGui::SetItemTooltip("Stops when the game sends a Multiplayer Series reward claim request.");
        changed |= ImGui::Checkbox("Stop at local time", &stop_at_time_enabled);
        ImGui::BeginDisabled(!stop_at_time_enabled);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 4.0f);
        ImGui::InputInt("Hour", &stop_at_hour);
        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 4.0f);
        ImGui::InputInt("Minute", &stop_at_minute);
        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
        stop_at_hour   = std::clamp(stop_at_hour, 0, 23);
        stop_at_minute = std::clamp(stop_at_minute, 0, 59);
        ImGui::EndDisabled();
    }
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
    ImGui::InputInt("Races (0 = no limit)", &race_limit);
    if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
    if (race_limit < 0) race_limit = 0;
    if (!features::farm_hud::enabled) {
        const Status now = status();
        if (now.phase == Phase::WaitingForRace)
            ImGui::TextDisabled("%s", features::farm_hud::step(now));
        else if (now.mode == Mode::Career)
            ImGui::TextDisabled("Event %d, races finished: %d", now.event_id, now.races);
        else
            ImGui::TextDisabled("Races finished: %d", now.races);
        if (now.tokens_spent > 0) ImGui::TextDisabled("Tokens spent: %d", now.tokens_spent);
    }
    ImGui::Unindent();
}
