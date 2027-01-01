#include "sections.h"
#include "../encounters.h"
#include "../player_profile.h"
#include <imgui.h>
#include <cstdio>
#include <string>
#include <vector>

static void render_player_id(const std::string& id) {
    constexpr int kShownDigits = 8;
    char label[64];
    snprintf(label, sizeof(label), "%.*s##%s", kShownDigits, id.c_str(), id.c_str());
    if (ImGui::Selectable(label)) ImGui::SetClipboardText(id.c_str());
    ImGui::SetItemTooltip("%s\nClick to copy.", id.c_str());
}

// Null when the profile can be opened.
static const char* why_no_profile(const features::encounters::Player& player) {
    using features::player_profile::State;
    switch (features::player_profile::state()) {
        case State::Unavailable: return "Not available on this game build.";
        case State::NotInMenus:  return "Only works in the game's menus.";
        case State::FarmRunning: return "Turn the farm off first.";
        case State::Opening:     return "Opening a profile...";
        case State::Ready:       break;
    }
    return player.user.empty() ? "Works after your next race with this player." : nullptr;
}

static void render_profile_button(const features::encounters::Player& player) {
    const char* const problem = why_no_profile(player);
    ImGui::PushID(player.id.c_str());
    ImGui::BeginDisabled(problem != nullptr);
    if (ImGui::SmallButton("Profile")) features::player_profile::request(player.user);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", problem ? problem : "Opens this player's profile in the game.");
    ImGui::PopID();
}

static void render_players(const char* id, const std::vector<features::encounters::Player>& players,
                           float height) {
    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                       ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable(id, 5, kFlags, ImVec2(0.0f, height))) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Player", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("ID", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Races", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Last met", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("##profile", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();

    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(players.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const features::encounters::Player& player = players[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(player.name.c_str());
            ImGui::TableNextColumn();
            render_player_id(player.id);
            ImGui::TableNextColumn();
            ImGui::Text("%u", player.races);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(
                player.races ? features::encounters::format_age(player.last_met).c_str() : "never");
            ImGui::TableNextColumn();
            render_profile_button(player);
        }
    }
    ImGui::EndTable();
}

static void render_forget_players() {
    static bool s_confirming = false;
    if (!s_confirming) {
        s_confirming = ImGui::Button("Forget all players");
        return;
    }
    ImGui::TextUnformatted("Forget everyone you have met? This cannot be undone.");
    if (ImGui::Button("Forget them")) {
        features::encounters::clear();
        s_confirming = false;
    }
    ImGui::SameLine();
    if (ImGui::Button("Keep them")) s_confirming = false;
}

void features::menu::players_tab(bool& changed) {
    using features::encounters::Player;

    ImGui::BeginDisabled(!features::encounters::available());
    changed |= ImGui::Checkbox("Remember players", &features::encounters::enabled);
    ImGui::SetItemTooltip("Counts your multiplayer races with each player, even if they change\n"
                          "their name. Shows it next to the name on the loading screen, above\n"
                          "the cars and in the results. Kept only on this PC.");
    ImGui::EndDisabled();
    if (!features::encounters::available())
        ImGui::TextDisabled("Remember players: not available on this game build");

    static std::vector<Player> s_last_race, s_history, s_found;
    static ImGuiTextFilter     s_filter;
    static uint32_t            s_revision = UINT32_MAX;

    const uint32_t revision = features::encounters::revision();
    const bool     updated  = revision != s_revision;
    if (updated) {
        s_revision  = revision;
        s_last_race = features::encounters::last_race();
        s_history   = features::encounters::history();
    }

    if (!s_last_race.empty()) {
        ImGui::SeparatorText("Last race, before it started");
        const float rows = static_cast<float>(s_last_race.size() + 1);
        render_players("last_race", s_last_race, rows * ImGui::GetTextLineHeightWithSpacing() +
                                                     ImGui::GetStyle().CellPadding.y * 2.0f);
    }

    ImGui::SeparatorText("Everyone you have met");
    if (s_history.empty()) {
        ImGui::TextWrapped("Nobody yet. Players are added when a multiplayer race starts.");
        return;
    }
    if (s_filter.Draw("Name or ID") || updated) {
        s_found.clear();
        for (const Player& player : s_history)
            if (s_filter.PassFilter(player.name.c_str()) || s_filter.PassFilter(player.id.c_str()))
                s_found.push_back(player);
    }
    if (s_found.empty())
        ImGui::TextUnformatted("No player with that name or ID.");
    else
        render_players("history", s_found, ImGui::GetTextLineHeightWithSpacing() * 12.0f);
    ImGui::TextDisabled("%d player(s)", static_cast<int>(s_found.size()));
    render_forget_players();
}
