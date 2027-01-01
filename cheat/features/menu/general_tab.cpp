#include "sections.h"
#include "../analytics.h"
#include "../car_spoof.h"
#include "../device_id.h"
#include "../garage.h"
#include "../hints.h"
#include "../rank_spoof.h"
#include "../reconnect.h"
#include "../reward_screens.h"
#include "../underpowered.h"
#include "../wallet.h"
#include <imgui.h>

static void render_balance_spoof(const char* label, const char* amount_label,
                                 features::wallet::Spoof& spoof, int32_t real, bool& changed) {
    changed |= ImGui::Checkbox(label, &spoof.enabled);
    ImGui::SetItemTooltip("Changes the balance this client shows. The server keeps the real\n"
                          "one, so you cannot spend more than you have. Screens already\n"
                          "open may need to be reopened.");
    if (spoof.enabled) {
        ImGui::Indent();
        ImGui::InputInt(amount_label, &spoof.amount);
        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
        features::wallet::clamp_amounts();
        ImGui::Unindent();
    }
    if (real >= 0) ImGui::TextDisabled("Real %s: %d", amount_label, real);
}

static void render_rank_spoof(bool& changed) {
    static const char* const kLeagues[]   = { "Bronze", "Silver", "Gold", "Platinum", "Diamond",
                                              "Champion" };
    static const char* const kDivisions[] = { "I", "II", "III", "IV", "V" };
    static_assert(IM_ARRAYSIZE(kLeagues) == features::rank_spoof::LEAGUE_COUNT);
    static_assert(IM_ARRAYSIZE(kDivisions) == features::rank_spoof::MAX_DIVISION);

    ImGui::BeginDisabled(!features::rank_spoof::available());
    changed |= ImGui::Checkbox("Spoof multiplayer rank", &features::rank_spoof::enabled);
    ImGui::SetItemTooltip("Changes the league and division this client shows. The server\n"
                          "and other players keep seeing your real rank, and your points\n"
                          "stay real. Screens already open may need to be reopened.\n"
                          "Leagues limit which cars you can use, so turn this off before\n"
                          "a race if the game offers the wrong ones.");
    if (features::rank_spoof::enabled) {
        ImGui::Indent();
        changed |= ImGui::Combo("League", &features::rank_spoof::league, kLeagues,
                                IM_ARRAYSIZE(kLeagues));
        int division = features::rank_spoof::division - features::rank_spoof::MIN_DIVISION;
        if (ImGui::Combo("Division", &division, kDivisions, IM_ARRAYSIZE(kDivisions))) {
            features::rank_spoof::division = division + features::rank_spoof::MIN_DIVISION;
            changed = true;
        }
        ImGui::SetItemTooltip("A league without this division shows its closest one.");
        ImGui::Unindent();
    }
    ImGui::EndDisabled();

    const features::rank_spoof::Rank real = features::rank_spoof::real();
    if (!features::rank_spoof::available())
        ImGui::TextDisabled("Multiplayer rank: not available on this game build");
    else if (real.league >= 0 && real.league < features::rank_spoof::LEAGUE_COUNT &&
             real.division >= features::rank_spoof::MIN_DIVISION &&
             real.division <= features::rank_spoof::MAX_DIVISION)
        ImGui::TextDisabled("Real rank: %s %s", kLeagues[real.league],
                            kDivisions[real.division - features::rank_spoof::MIN_DIVISION]);
}

static void render_device_id() {
    static bool s_confirming = false;
    ImGui::BeginDisabled(!features::device_id::available());
    if (!s_confirming) {
        s_confirming = ImGui::Button("Reset device ID");
        ImGui::SetItemTooltip("Deletes the random ID that tells the game's server which device\n"
                              "this is. The game makes a new one when you restart it.");
    } else {
        ImGui::TextUnformatted("Delete the device ID? The old one cannot be restored, and you\n"
                               "may have to log in again.");
        if (ImGui::Button("Delete it")) {
            features::device_id::reset();
            s_confirming = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Keep it")) s_confirming = false;
    }
    ImGui::EndDisabled();
    if (!features::device_id::available())
        ImGui::TextDisabled("Device ID: not available on this game build");
}

static void render_reconnect() {
    ImGui::BeginDisabled(!features::reconnect::ready());
    if (ImGui::Button("Reconnect")) features::reconnect::request();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Goes back to the splash screen and connects to the server again.\n"
                          "Turns the farm off. Only works in the game's menus.");
    if (!features::reconnect::available())
        ImGui::TextDisabled("Reconnect: not available on this game build");
}

void features::menu::general_tab(bool& changed) {
    ImGui::BeginDisabled(!features::garage::available());
    changed |= ImGui::Checkbox("Spoof garage level", &features::garage::enabled);
    ImGui::SetItemTooltip("Changes the level this client reads. The server keeps its\n"
                          "own. Screens already open may need to be reopened.");
    if (features::garage::enabled) {
        ImGui::Indent();
        ImGui::InputInt("Level", &features::garage::level);
        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
        features::garage::clamp_level();
        ImGui::Unindent();
    }
    ImGui::EndDisabled();
    if (!features::garage::available())
        ImGui::TextDisabled("Garage level: not available on this game build");
    else if (features::garage::real_level() >= 0)
        ImGui::TextDisabled("Real level: %d", features::garage::real_level());
    ImGui::BeginDisabled(!features::car_spoof::available());
    changed |= ImGui::Checkbox("Show all cars as owned", &features::car_spoof::enabled);
    ImGui::SetItemTooltip("Only changes what this client shows. The server keeps your real\n"
                          "cars. Screens already open may need to be reopened.\n"
                          "If you start a race or upgrade a car you do not own, the game\n"
                          "sends that request to the server.");
    ImGui::EndDisabled();
    if (!features::car_spoof::available())
        ImGui::TextDisabled("Show all cars: not available on this game build");
    render_rank_spoof(changed);
    ImGui::BeginDisabled(!features::wallet::available());
    render_balance_spoof("Spoof credits", "Credits", features::wallet::credits,
                         features::wallet::real_credits(), changed);
    render_balance_spoof("Spoof tokens", "Tokens", features::wallet::tokens,
                         features::wallet::real_tokens(), changed);
    ImGui::EndDisabled();
    if (!features::wallet::available())
        ImGui::TextDisabled("Credits and tokens: not available on this game build");
    ImGui::Separator();
    ImGui::BeginDisabled(!features::underpowered::available());
    changed |= ImGui::Checkbox("Ignore underpowered car warning",
                               &features::underpowered::ignore_enabled);
    ImGui::SetItemTooltip("Starts a career race right away when your car is below the\n"
                          "recommended rank. The car itself is not changed.");
    ImGui::EndDisabled();
    if (!features::underpowered::available())
        ImGui::TextDisabled("Underpowered warning: not available on this game build");
    ImGui::BeginDisabled(!features::hints::available());
    changed |= ImGui::Checkbox("Skip race mode explanations", &features::hints::skip_enabled);
    ImGui::SetItemTooltip("Starts the race right away instead of first explaining its mode,\n"
                          "like Collector or Drift. The auto-farms always do this.");
    ImGui::EndDisabled();
    if (!features::hints::available())
        ImGui::TextDisabled("Race mode explanations: not available on this game build");
    ImGui::BeginDisabled(!features::reward_screens::available());
    changed |= ImGui::Checkbox("Skip rewards screens", &features::reward_screens::skip_enabled);
    ImGui::SetItemTooltip("Shows a short message with what you got instead of the screens\n"
                          "that list it, like after a race, and instead of the \"Triumph reward\n"
                          "unlocked\" screen. Card pack openings still play.");
    ImGui::EndDisabled();
    if (!features::reward_screens::available())
        ImGui::TextDisabled("Rewards screens: not available on this game build");
    ImGui::Separator();
    ImGui::BeginDisabled(!features::analytics::available());
    changed |= ImGui::Checkbox("Block analytics", &features::analytics::block_enabled);
    ImGui::SetItemTooltip("The game regularly reports what you do in it to its server.\n"
                          "This empties those reports. Everything else is still sent.");
    ImGui::EndDisabled();
    if (!features::analytics::available())
        ImGui::TextDisabled("Block analytics: not available on this game build");
    render_device_id();
    ImGui::Separator();
    render_reconnect();
}
