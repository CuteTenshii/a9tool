#include "sections.h"
#include "../autopilot.h"
#include "../best_time.h"
#include "../countdown.h"
#include "../farm.h"
#include "../goals.h"
#include "../invuln.h"
#include "../nitro.h"
#include "../pickups.h"
#include "../respawn.h"
#include "../restart.h"
#include "../rivals.h"
#include "../route.h"
#include "../speedhack.h"
#include "../speedrun.h"
#include "../../game/race.h"
#include "../../game/requests.h"
#include <imgui.h>
#include <algorithm>

static void render_best_time(bool& changed) {
    using namespace features::best_time;
    ImGui::Indent();
    ImGui::BeginDisabled(!features::restart::available() || !features::restart::enabled);
    changed |= ImGui::Checkbox("Restart if slower than my best", &restart_enabled);
    ImGui::SetItemTooltip("Restarts before the finish line once the race takes longer than\n"
                          "your best time in this event, or the time you typed in, so the\n"
                          "attempt is not used up. The race slows down for a moment first.\n"
                          "Needs Free restart. Does nothing while the auto-farm is on.");
    ImGui::EndDisabled();
    if (!restart_enabled || !features::restart::enabled) {
        ImGui::Unindent();
        return;
    }

    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
    ImGui::InputInt("Restarts at most", &max_restarts);
    ImGui::SetItemTooltip("The try after the last restart is raced to the end.");
    if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
    max_restarts = std::clamp(max_restarts, MIN_RESTARTS, MAX_RESTARTS);

    const Status now = status();
    if (!now.event_known) {
        ImGui::TextDisabled("Open a daily event or start a race to see the time to beat");
        ImGui::Unindent();
        return;
    }
    if (now.best_ms > 0) {
        char best[16];
        format(now.best_ms, best, sizeof(best));
        ImGui::Text("%s: %s, restarts: %d", now.typed ? "Your target" : "Best time", best,
                    now.restarts);
    } else {
        ImGui::TextDisabled("No best time in this event yet");
    }

    static char s_typed[16] = "";
    int32_t     typed_ms    = 0;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
    ImGui::InputTextWithHint("Time to beat", "1:10.250", s_typed, sizeof(s_typed));
    const bool valid = parse(s_typed, typed_ms);
    ImGui::SameLine();
    ImGui::BeginDisabled(!valid);
    if (ImGui::Button("Set")) {
        set_best(typed_ms);
        s_typed[0] = '\0';
    }
    ImGui::EndDisabled();
    if (now.typed) {
        ImGui::SameLine();
        if (ImGui::Button("Use my best")) set_best(0);
    }
    if (s_typed[0] && !valid) ImGui::TextDisabled("Type minutes:seconds, like 1:10.250");
    ImGui::Unindent();
}

static void render_speed_hacks(bool& changed) {
    changed |= ImGui::Checkbox("Speed hack", &features::speedhack::enabled);
    ImGui::SetItemTooltip("Runs the whole race faster: every car, the physics\n"
                          "and the timer. High speeds need a fast CPU; the race\n"
                          "slows down before the game does. Speeds up the clock\n"
                          "too, which disqualifies you in multiplayer.");
    if (features::speedhack::enabled) {
        ImGui::Indent();
        ImGui::SliderFloat("Multiplier", &features::speedhack::multiplier,
                           features::speedhack::MIN_MULTIPLIER,
                           features::speedhack::MAX_MULTIPLIER, "%.1fx");
        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
        ImGui::Unindent();
    }
    changed |= ImGui::Checkbox("Speed hack (car only)",
                               &features::speedhack::velocity_enabled);
    ImGui::SetItemTooltip("Raises the top speed and acceleration of your car only.\n"
                          "The race timer stays at 1x. Steering gets hard at high\n"
                          "values, so start around 1.5x.");
    if (features::speedhack::velocity_enabled) {
        ImGui::Indent();
        ImGui::SliderFloat("Speed multiplier", &features::speedhack::velocity_multiplier,
                           features::speedhack::MIN_MULTIPLIER,
                           features::speedhack::MAX_MULTIPLIER, "%.1fx");
        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
        ImGui::Unindent();
    }
}

static void render_driving(bool& changed) {
    changed |= ImGui::Checkbox("Infinite nitro", &features::nitro::enabled);
    ImGui::SetItemTooltip("Refills your nitro whenever it drops below 90%%.");
    changed |= ImGui::Checkbox("Invulnerability", &features::invuln::enabled);
    ImGui::SetItemTooltip("Collisions can no longer wreck your car.");
    ImGui::BeginDisabled(features::invuln::enabled);
    changed |= ImGui::Checkbox("Instant respawn", &features::respawn::instant_enabled);
    ImGui::SetItemTooltip("Puts your car back on the road right after a wreck instead of\n"
                          "after 2 seconds. Not needed with Invulnerability.");
    ImGui::EndDisabled();
    changed |= ImGui::Checkbox("Auto-pilot", &features::autopilot::enabled);
    ImGui::SetItemTooltip("The game's own AI drives your car. Turn it off to steer\n"
                          "again.");
    ImGui::Indent();
    ImGui::BeginDisabled(!features::speedrun::available() ||
                         (!features::autopilot::enabled && !features::farm::enabled()));
    changed |= ImGui::Checkbox("Speedrun driving", &features::speedrun::enabled);
    ImGui::SetItemTooltip("Fires a shockwave whenever the bar is full, and does 360s in\n"
                          "jumps to fill it. The AI alone saves most of its nitro.\n"
                          "Drifts only where the road turns.\n"
                          "With Infinite nitro it stops the burn before sharp corners.\n"
                          "Also used by the farm.");
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!features::route::available() ||
                         (!features::autopilot::enabled && !features::farm::enabled()));
    changed |= ImGui::Checkbox("Take straighter roads", &features::route::fastest_enabled);
    ImGui::SetItemTooltip("Wherever the road forks, picks the way that should be fastest:\n"
                          "a longer road can win when it has fewer turns.\n"
                          "Roads where the car was wrecked count as slower.\n"
                          "Also used by the farm.");
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!features::pickups::available() ||
                         (!features::autopilot::enabled && !features::farm::enabled()));
    changed |= ImGui::Checkbox("Collect event items", &features::pickups::enabled);
    ImGui::SetItemTooltip("Drives through the items an event puts on the track, such as\n"
                          "gingerbread men or pizzas, and takes the road with the most of\n"
                          "them. Can cost time. Also used by the farm.");
    ImGui::EndDisabled();
    ImGui::Unindent();
}

static void render_race_rules(bool& changed) {
    ImGui::BeginDisabled(!features::rivals::available());
    changed |= ImGui::Checkbox("Dumb rivals", &features::rivals::dumb_enabled);
    ImGui::SetItemTooltip("AI cars weave across the road and never use nitro. Those close\n"
                          "ahead of you drive straight until you have passed them. Only\n"
                          "in career races and daily events.");
    ImGui::EndDisabled();
    if (features::rivals::dumb_enabled) {
        ImGui::Indent();
        ImGui::SliderInt("How dumb", &features::rivals::dumbness,
                         features::rivals::MIN_DUMBNESS, features::rivals::MAX_DUMBNESS,
                         "%d%%", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
        ImGui::Unindent();
    }
    ImGui::BeginDisabled(!features::countdown::available());
    changed |= ImGui::Checkbox("Skip countdown", &features::countdown::skip_enabled);
    ImGui::SetItemTooltip("Starts the race without the 3-2-1. Only in career races and\n"
                          "daily events.");
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!game::requests::available());
    changed |= ImGui::Checkbox("Complete all race goals", &features::goals::enabled);
    ImGui::SetItemTooltip("Reports the position and stats each goal asks for when\n"
                          "the race ends. The server can still refuse them.");
    ImGui::EndDisabled();
    if (!game::requests::available())
        ImGui::TextDisabled("Race goals: not available on this game build");
    ImGui::BeginDisabled(!features::restart::available());
    changed |= ImGui::Checkbox("Free restart", &features::restart::enabled);
    ImGui::SetItemTooltip("Restarting a career race or daily event from the\n"
                          "pause menu costs nothing more. The game still shows\n"
                          "its usual warning.");
    ImGui::EndDisabled();
    if (!features::restart::available())
        ImGui::TextDisabled("Free restart: not available on this game build");
    render_best_time(changed);
}

void features::menu::race_tab(bool& changed) {
    render_speed_hacks(changed);
    ImGui::Separator();
    render_driving(changed);
    render_race_rules(changed);
    ImGui::Separator();
    farm_section(changed);
    if (!game::g_hooks_live) {
        ImGui::Separator();
        ImGui::TextColored(ImVec4(1.f, 0.5f, 0.4f, 1.f),
                           "Race hooks inactive: %s", game::g_hook_status);
    }
}
