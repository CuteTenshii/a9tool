#include "farm_hud.h"
#include "farm.h"
#include "menu.h"

#include <windows.h>
#include <imgui.h>
#include <cfloat>
#include <cstdio>

bool features::farm_hud::enabled = true;

namespace {

using features::farm::Mode;
using features::farm::Phase;
using features::farm::Status;

constexpr float  kWidthEm      = 21.0f;
constexpr float  kValueEm      = 8.0f;
constexpr float  kPassiveAlpha = 0.75f;
constexpr float  kMenuAlpha    = 0.94f;
constexpr ImVec2 kFirstPosition(10.0f, 56.0f);   // below the FPS overlay
constexpr ImVec4 kLabelColor(0.78f, 0.80f, 0.83f, 1.0f);

const char* title(Mode mode) {
    switch (mode) {
        case Mode::Career:       return "Career race";
        case Mode::DailyEvent:   return "Daily event";
        case Mode::SpecialEvent: return "Special event";
        case Mode::Multiplayer:  return "Multiplayer Series";
    }
    return "Auto-farm";
}

const char* waiting_step(const Status& status) {
    switch (status.mode) {
        case Mode::Career:       return "Start a career race to begin";
        case Mode::DailyEvent:   return "Start a daily event race to begin";
        case Mode::SpecialEvent: return "Start a special event race to begin";
        case Mode::Multiplayer:
            return status.started_at ? "Waiting for the Multiplayer Series page"
                                     : "Open the Multiplayer Series page to begin";
    }
    return "Waiting for a race";
}

bool may_pay_tokens(Mode mode) {
    using namespace features::farm;
    const bool uses_tickets = mode == Mode::DailyEvent || mode == Mode::SpecialEvent;
    return pay_tokens && (claim_refills || (claim_tickets && uses_tickets));
}

void begin_row(const char* label) {
    ImGui::TextColored(kLabelColor, "%s", label);
    ImGui::SameLine(ImGui::GetFontSize() * kValueEm);
}

void count_row(const char* label, int32_t count, int32_t limit) {
    begin_row(label);
    if (limit > 0) ImGui::Text("%d / %d", count, limit);
    else           ImGui::Text("%d", count);
}

void duration_row(const char* label, uint64_t ms) {
    const uint64_t seconds = ms / 1000;
    const int      hours   = static_cast<int>(seconds / 3600);
    const int      minutes = static_cast<int>(seconds / 60 % 60);
    const int      rest    = static_cast<int>(seconds % 60);
    begin_row(label);
    if (hours > 0) ImGui::Text("%d:%02d:%02d", hours, minutes, rest);
    else           ImGui::Text("%d:%02d", minutes, rest);
}

void render_numbers(const Status& status) {
    using namespace features::farm;
    count_row("Races", status.races, race_limit);
    // Before the farm's first race the clock can still hold one that was driven by hand.
    if (status.running && (status.phase == Phase::Racing || status.races > 0))
        duration_row("Race time", static_cast<uint64_t>(status.race_time_us / 1000));
    if (status.started_at) {
        const uint64_t end = status.running ? GetTickCount64() : status.ended_at;
        if (end >= status.started_at) duration_row("Run time", end - status.started_at);
        // Up to the last finish, or the average would climb during every race.
        if (status.races > 0 && status.last_finish_at >= status.started_at)
            duration_row("Per race", (status.last_finish_at - status.started_at) /
                                         static_cast<uint64_t>(status.races));
    }
    if (may_pay_tokens(status.mode)) {
        begin_row("Tokens spent");
        ImGui::Text("%d / %d", status.tokens_spent, token_limit);
    } else if (status.tokens_spent > 0) {
        count_row("Tokens spent", status.tokens_spent, 0);
    }
    if (status.running && status.mode == Mode::Multiplayer && stop_at_time_enabled) {
        begin_row("Stops at");
        ImGui::Text("%02d:%02d", stop_at_hour, stop_at_minute);
    }
}

void render_controls(const Status& status) {
    if (!features::menu::visible) {
        if (!status.running)
            ImGui::TextColored(kLabelColor, "Open the menu (INSERT) to close this");
        return;
    }
    if (status.running) {
        if (ImGui::Button("Stop farm")) features::farm::disable();
    } else if (ImGui::Button("Close")) {
        features::farm::dismiss_summary();
    }
}

} // namespace

const char* features::farm_hud::step(const farm::Status& status) {
    switch (status.phase) {
        case Phase::WaitingForRace: return waiting_step(status);
        case Phase::Racing:         return "Racing";
        case Phase::Results:        return "Going through the results";
        case Phase::CarSelection:   return "Choosing a car";
        case Phase::Starting:
            return status.mode == Mode::Multiplayer ? "Waiting for the match to start"
                                                    : "Starting the race";
    }
    return "";
}

void features::farm_hud::render() {
    if (!enabled) return;
    const Status status = farm::status();
    if (!status.running && !status.end_reason[0]) return;

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoFocusOnAppearing;
    if (!menu::visible) flags |= ImGuiWindowFlags_NoInputs;

    const float width = ImGui::GetFontSize() * kWidthEm;
    ImGui::SetNextWindowPos(kFirstPosition, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, FLT_MAX));
    ImGui::SetNextWindowBgAlpha(menu::visible ? kMenuAlpha : kPassiveAlpha);
    ImGui::Begin("##farm", nullptr, flags);

    if (status.mode == Mode::Career && status.event_id > 0)
        ImGui::Text("%s, event %d", title(status.mode), status.event_id);
    else
        ImGui::TextUnformatted(title(status.mode));
    if (status.running) ImGui::TextWrapped("%s", step(status));
    else                ImGui::TextWrapped("Ended: %s", status.end_reason);
    ImGui::Separator();
    render_numbers(status);
    render_controls(status);
    ImGui::End();
}
