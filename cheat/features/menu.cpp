#include "menu.h"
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
#include "config.h"
#include "countdown.h"
#include "device_id.h"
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
#include "multiplier.h"
#include "nitro.h"
#include "notify.h"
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
#include "season.h"
#include "speedhack.h"
#include "speedrun.h"
#include "star_up.h"
#include "underpowered.h"
#include "wallet.h"
#include "../game/build_guard.h"
#include "../game/hud.h"
#include "../game/race.h"
#include "../game/racer_state.h"
#include "../utils/hotkeys.h"
#include "../utils/log.h"

#include <imgui.h>
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

bool features::menu::visible  = true;
bool features::menu::show_fps = false;

static const game::RacerSnapshot* local_racer() {
    const int count = game::g_racer_count < game::MAX_RACERS
                        ? game::g_racer_count : game::MAX_RACERS;
    for (int i = 0; i < count; i++)
        if (game::g_racers[i].valid && game::g_racers[i].isLocal)
            return &game::g_racers[i];
    return nullptr;
}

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

static void render_general_tab(bool& changed) {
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

static void render_players_tab(bool& changed) {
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

static void render_visuals_tab(bool& changed) {
    ImGui::BeginDisabled(!features::fov::available());
    changed |= ImGui::Checkbox("Custom FOV", &features::fov::enabled);
    ImGui::SetItemTooltip("Scales the race camera's field of view. 100%% is the\n"
                          "game's own; the nitro zoom still works.");
    if (features::fov::enabled) {
        ImGui::Indent();
        ImGui::SliderInt("Field of view", &features::fov::percent,
                         features::fov::MIN_PERCENT, features::fov::MAX_PERCENT, "%d%%",
                         ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
        ImGui::Unindent();
    }
    ImGui::EndDisabled();
    if (!features::fov::available())
        ImGui::TextDisabled("Custom FOV: not available on this game build");
    changed |= ImGui::Checkbox("FPS overlay", &features::menu::show_fps);
    ImGui::BeginDisabled(!features::car_names::available());
    changed |= ImGui::Checkbox("Always show names on cars", &features::car_names::always_enabled);
    ImGui::SetItemTooltip("The game only shows the names of cars up to 3 places ahead of you\n"
                          "and within 60 m, and fades them out with the distance.");
    ImGui::EndDisabled();
    if (!features::car_names::available())
        ImGui::TextDisabled("Names on cars: not available on this game build");
    ImGui::BeginDisabled(!features::car_names::distance_available());
    changed |= ImGui::Checkbox("Show distance on cars", &features::car_names::distance_enabled);
    ImGui::SetItemTooltip("Adds how far a car is from yours below the player's name.");
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!features::result_ping::available());
    changed |= ImGui::Checkbox("Show ping in race results", &features::result_ping::enabled);
    ImGui::SetItemTooltip("Shows each player's ping in milliseconds instead of the connection icon\n"
                          "after a multiplayer race.");
    ImGui::EndDisabled();
    if (!features::result_ping::available())
        ImGui::TextDisabled("Ping in race results: not available on this game build");
    ImGui::BeginDisabled(!features::platform_icon::available());
    changed |= ImGui::Checkbox("Show real platform icons", &features::platform_icon::real_enabled);
    ImGui::SetItemTooltip("Shows if a player is on Android, Xbox, PlayStation and so on,\n"
                          "instead of just mobile, PC or console. Icons this version of the\n"
                          "game does not have stay generic.");
    ImGui::EndDisabled();
    if (!features::platform_icon::available())
        ImGui::TextDisabled("Platform icons: not available on this game build");
    ImGui::Separator();
    changed |= ImGui::Checkbox("Minimap ESP", &features::esp::enabled);

    ImGui::Separator();
    ImGui::BeginDisabled(!game::hud::available());
    changed |= ImGui::Checkbox("World ESP (boxes)", &features::esp::world_enabled);
    ImGui::SetItemTooltip("Draws boxes over the other cars.");
    if (features::esp::world_enabled) {
        ImGui::Indent();
        changed |= ImGui::Checkbox("Show distance", &features::esp::show_distance);
        ImGui::Unindent();
    }
    ImGui::EndDisabled();
    if (!game::hud::available())
        ImGui::TextDisabled("World ESP: not available on this game build");
}

static void render_upgrade_filters(bool& changed) {
    using namespace features::auto_upgrade;
    struct ClassBox { const char* label; int index; };
    static constexpr ClassBox kClasses[] = { { "D", 3 }, { "C", 2 }, { "B", 1 }, { "A", 0 },
                                             { "S", 4 } };
    static const char* const kStats[] = { "Top speed", "Acceleration", "Handling", "Nitro" };
    static_assert(IM_ARRAYSIZE(kClasses) == CLASS_COUNT);
    static_assert(IM_ARRAYSIZE(kStats) == STAT_COUNT);

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Class");
    for (const ClassBox& box : kClasses) {
        ImGui::SameLine();
        changed |= ImGui::Checkbox(box.label, &classes[box.index]);
    }
    for (int i = 0; i < STAT_COUNT; ++i) {
        if (i % 2) ImGui::SameLine(ImGui::GetFontSize() * 10.0f);
        changed |= ImGui::Checkbox(kStats[i], &stats[i]);
    }

    ImGui::PushItemWidth(ImGui::GetFontSize() * 9.0f);
    ImGui::SliderInt("Fewest stars", &min_stars, MIN_STARS, MAX_STARS, "%d",
                     ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
    max_stars = std::max(max_stars, min_stars);
    ImGui::SliderInt("Most stars", &max_stars, MIN_STARS, MAX_STARS, "%d",
                     ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
    min_stars = std::min(min_stars, max_stars);
    ImGui::InputInt("Lowest rank", &min_rank, 100);
    if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
    ImGui::InputInt("Highest rank (0 = no limit)", &max_rank, 100);
    if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
    ImGui::SetItemTooltip("A car gets no more stages once its rank is above this. The last\n"
                          "stage it gets can take it past the limit.");
    ImGui::InputInt("Highest stage (0 = no limit)", &max_stage);
    if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
    ImGui::InputInt("Credits to keep", &keep_credits, 100000);
    if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
    ImGui::SetItemTooltip("Stops before your real balance would drop below this.");
    ImGui::PopItemWidth();
    changed |= ImGui::Checkbox("Include FREE TRY cars", &include_lent);
    ImGui::SetItemTooltip("Also upgrades cars an event lends you. Open the event's car list\n"
                          "or the car's page once after starting the game, so the tool\n"
                          "knows them. You may lose these upgrades when the event ends.");

    ImGui::BeginDisabled(!parts_available());
    changed |= ImGui::Checkbox("Apply import parts", &apply_parts);
    ImGui::SetItemTooltip("Applies the import parts you have to your own cars that match the\n"
                          "filters, once no stage can be bought. The car with the highest rank\n"
                          "comes first, because cars share uncommon and rare parts. This uses\n"
                          "up the parts and costs credits. Never uses wildcard parts.");
    ImGui::BeginDisabled(!apply_parts);
    static const char* const kRarities[] = { "Uncommon", "Rare", "Epic" };
    static_assert(IM_ARRAYSIZE(kRarities) == PART_RARITY_COUNT);
    ImGui::Indent();
    for (int i = 0; i < PART_RARITY_COUNT; ++i) {
        if (i) ImGui::SameLine();
        changed |= ImGui::Checkbox(kRarities[i], &part_rarities[i]);
    }
    ImGui::Unindent();
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if (available() && !parts_available())
        ImGui::TextDisabled("Import parts: not available on this game build");
    clamp_filters();
}

static void render_upgrade_idle(const features::auto_upgrade::Status& now) {
    using features::auto_upgrade::Idle;
    switch (now.idle) {
        case Idle::None: break;
        case Idle::NoCars: ImGui::TextDisabled("No car matches the filters"); break;
        case Idle::NothingToBuy:
            ImGui::TextDisabled(features::auto_upgrade::apply_parts
                                    ? "No matching car has a stage to buy or a part to apply"
                                    : "No matching car has a stage to buy");
            break;
        case Idle::CreditLimit:
            ImGui::TextDisabled("Waiting: the next upgrade costs %d, you have %d and keep %d",
                                now.price, now.balance, features::auto_upgrade::keep_credits);
            break;
        case Idle::NoBalance: ImGui::TextDisabled("Your credits could not be read"); break;
    }
}

static void render_auto_upgrade(bool& changed) {
    using namespace features::auto_upgrade;
    ImGui::BeginDisabled(!available());
    if (ImGui::Checkbox("Auto-upgrade cars", &enabled)) {
        if (enabled) resume();
        changed = true;
    }
    ImGui::SetItemTooltip("Buys upgrade stages for your cars that match the filters below,\n"
                          "cheapest first, when the main menu opens or refreshes. This spends\n"
                          "credits and cannot be undone. Never spends tokens. Turn it off to\n"
                          "change the filters.");
    ImGui::Indent();
    ImGui::BeginDisabled(enabled);
    render_upgrade_filters(changed);
    ImGui::EndDisabled();
    const Status now = status();
    if (now.bought || now.parts)
        ImGui::TextDisabled("So far: %s", describe(now.bought, now.parts, now.spent).c_str());
    if (enabled && now.stopped)
        ImGui::TextDisabled("Stopped: the game refused an upgrade. Turn it off and on to retry.");
    else if (enabled)
        render_upgrade_idle(now);
    ImGui::Unindent();
    ImGui::EndDisabled();
    if (!available()) ImGui::TextDisabled("Auto-upgrade: not available on this game build");
}

static void render_rewards_tab(bool& changed) {
    ImGui::BeginDisabled(!features::claims::available());
    changed |= ImGui::Checkbox("Auto-claim daily goals and challenges",
                               &features::claims::enabled);
    ImGui::SetItemTooltip("Claims the rewards you have earned when the main menu\n"
                          "opens or refreshes. The reward screen is skipped.");
    ImGui::EndDisabled();
    if (!features::claims::available())
        ImGui::TextDisabled("Auto-claim: not available on this game build");
    ImGui::BeginDisabled(!features::multiplier::available());
    changed |= ImGui::Checkbox("Auto-claim credits multiplier",
                               &features::multiplier::enabled);
    ImGui::SetItemTooltip("Claims the \"multiply your credits\" offer after each race,\n"
                          "with the needle on the highest multiplier.\n"
                          "Every claim uses one of the offers you have left.");
    ImGui::EndDisabled();
    if (!features::multiplier::available())
        ImGui::TextDisabled("Credits multiplier: not available on this game build");
    ImGui::BeginDisabled(!features::ads_block::available());
    changed |= ImGui::Checkbox("Ignore linked ads platform",
                               &features::ads_block::ignore_enabled);
    ImGui::SetItemTooltip("Skips the \"Free Bonus Credits unavailable\" block, so the\n"
                          "credits multiplier, Bonus Packs and fuel refills can be\n"
                          "claimed. The server can still refuse them.");
    ImGui::EndDisabled();
    if (!features::ads_block::available())
        ImGui::TextDisabled("Linked ads platform: not available on this game build");
    ImGui::BeginDisabled(!features::packs::available());
    changed |= ImGui::Checkbox("Auto-claim card packs", &features::packs::card_enabled);
    ImGui::SetItemTooltip("Claims the Premium Pack when it is free, and the Bonus Packs\n"
                          "you have left, when the main menu opens or refreshes.\n"
                          "Never spends tokens. The opening animation is skipped.");
    changed |= ImGui::Checkbox("Auto-claim free pack", &features::packs::free_enabled);
    ImGui::SetItemTooltip("Claims the Classic Pack when its timer has run out and the\n"
                          "main menu opens or refreshes. The opening animation is\n"
                          "skipped.");
    changed |= ImGui::Checkbox("Auto-claim VIP pack", &features::packs::vip_enabled);
    ImGui::SetItemTooltip("Claims the free daily pack of your VIP level when its timer has\n"
                          "run out and the main menu opens or refreshes. The opening\n"
                          "animation is skipped.");
    ImGui::EndDisabled();
    if (!features::packs::available())
        ImGui::TextDisabled("Card packs: not available on this game build");
    else if (features::garage::enabled &&
             (features::packs::card_enabled || features::packs::free_enabled))
        ImGui::TextDisabled("Card packs: paused while the garage level is spoofed");
    ImGui::BeginDisabled(!features::season::available());
    changed |= ImGui::Checkbox("Auto-claim Legend Season", &features::season::enabled);
    ImGui::SetItemTooltip("Claims the tier rewards you have reached when the main menu\n"
                          "opens or refreshes, like the CLAIM NOW button, and skips\n"
                          "the \"tier unlocked\" popup. Never buys tiers.");
    changed |= ImGui::Checkbox("Auto-claim event passes",
                               &features::season::event_passes_enabled);
    ImGui::SetItemTooltip("The same for the passes of special events. Claims when the\n"
                          "main menu or an event's page opens. Never buys a pass or\n"
                          "tiers.");
    changed |= ImGui::Checkbox("Auto-claim season missions",
                               &features::season::missions_enabled);
    ImGui::SetItemTooltip("Claims the Legend Season's reward for each completed mission\n"
                          "episode, and the one for completing all of them, when the\n"
                          "main menu opens or refreshes.");
    ImGui::EndDisabled();
    if (!features::season::available())
        ImGui::TextDisabled("Legend Season and event passes: not available on this game build");
    ImGui::BeginDisabled(!features::collector::available());
    changed |= ImGui::Checkbox("Auto-claim collector rewards", &features::collector::enabled);
    ImGui::SetItemTooltip("Claims the rewards special events give for completed\n"
                          "conditions, like the CLAIM REWARDS button, when the main\n"
                          "menu or the event's page opens.");
    ImGui::EndDisabled();
    if (!features::collector::available())
        ImGui::TextDisabled("Collector rewards: not available on this game build");
    ImGui::BeginDisabled(!features::map_rewards::available());
    changed |= ImGui::Checkbox("Auto-claim career map rewards",
                               &features::map_rewards::enabled);
    ImGui::SetItemTooltip("Claims the unlocked rewards between the events of the career\n"
                          "map, such as \"10 Tokens\", when the main menu opens or\n"
                          "refreshes. Locked ones are left alone.");
    ImGui::EndDisabled();
    if (!features::map_rewards::available())
        ImGui::TextDisabled("Career map rewards: not available on this game build");
    ImGui::BeginDisabled(!features::car_unlock::available());
    changed |= ImGui::Checkbox("Auto-unlock cars", &features::car_unlock::enabled);
    ImGui::SetItemTooltip("Unlocks new cars when the main menu opens or refreshes and you\n"
                          "have all their blueprints, like the UNLOCK CAR button.\n"
                          "Cars sold for credits or tokens and cars built from parts are\n"
                          "left alone.\n"
                          "Also skips the \"You have enough blueprints\" screen for them.");
    ImGui::EndDisabled();
    if (!features::car_unlock::available())
        ImGui::TextDisabled("Car unlock: not available on this game build");
    ImGui::BeginDisabled(!features::car_assembly::available());
    changed |= ImGui::Checkbox("Auto-assemble cars", &features::car_assembly::enabled);
    ImGui::SetItemTooltip("Assembles cars built from parts, one part at a time, when the\n"
                          "main menu opens or refreshes and a part is ready, like the\n"
                          "ASSEMBLE button.\n"
                          "Also skips the \"Part ready to build\" screen.");
    ImGui::EndDisabled();
    if (!features::car_assembly::available())
        ImGui::TextDisabled("Car assembly: not available on this game build");
    ImGui::BeginDisabled(!features::star_up::available());
    changed |= ImGui::Checkbox("Auto-star up cars", &features::star_up::enabled);
    ImGui::SetItemTooltip("Gives your cars their next star when the main menu opens or\n"
                          "refreshes and they have enough blueprints, like the STAR UP\n"
                          "button. This uses up the blueprints and cannot be undone.\n"
                          "Never unlocks new cars.\n"
                          "Also skips the \"You have enough blueprints\" screen.");
    ImGui::EndDisabled();
    if (!features::star_up::available())
        ImGui::TextDisabled("Star up: not available on this game build");
    ImGui::Separator();
    render_auto_upgrade(changed);
}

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

static void render_farm_mode(const char* label, features::farm::Mode mode, const char* tooltip) {
    const bool active = features::farm::enabled(mode);
    // Turning on the mode that is already running would start a new run.
    if (ImGui::RadioButton(label, active) && !active) features::farm::set_enabled(mode, true);
    ImGui::SetItemTooltip("%s", tooltip);
}

static void render_farm(bool& changed) {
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
    ImGui::BeginDisabled(!features::goals::special_events_available());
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

static void render_replay_controls(bool& changed) {
    using namespace features::replay;
    if (!playing()) return;

    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(display.x * 0.5f, display.y * 0.85f), ImGuiCond_FirstUseEver,
                            ImVec2(0.5f, 1.0f));
    ImGui::Begin("Replay", nullptr,
                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse);

    // While dragging, the replay runs on and would pull the handle away from the mouse.
    static float s_dragged  = 0.0f;
    static bool  s_dragging = false;
    float position = s_dragging ? s_dragged : time_seconds();
    const int at    = static_cast<int>(position);
    const int total = static_cast<int>(duration_seconds());
    char label[32];
    snprintf(label, sizeof(label), "%d:%02d / %d:%02d", at / 60, at % 60, total / 60, total % 60);
    ImGui::SetNextItemWidth(display.x * 0.4f);
    ImGui::SliderFloat("##time", &position, 0.0f, duration_seconds(), label,
                       ImGuiSliderFlags_NoInput);
    // Only on release: every jump sets up all cars again.
    if (ImGui::IsItemDeactivatedAfterEdit()) seek(position);
    s_dragging = ImGui::IsItemActive();
    s_dragged  = position;

    const bool is_paused = paused();
    if (ImGui::Button(is_paused ? "Play" : "Pause", ImVec2(ImGui::GetFontSize() * 4.0f, 0.0f)))
        set_paused(!is_paused);
    for (const float choice : { 0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f }) {
        ImGui::SameLine();
        snprintf(label, sizeof(label), "%gx", static_cast<double>(choice));
        if (ImGui::RadioButton(label, speed() == choice)) set_speed(choice);
    }
    ImGui::BeginDisabled(!features::fov::available());
    changed |= ImGui::Checkbox("Race HUD", &features::replay_hud::enabled);
    ImGui::SetItemTooltip("Shows the game's own race HUD: nitro bar, speed and the names above\n"
                          "cars. Needs a9tool to be injected before the race ends.");
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Rivals' nitro", &features::replay_hud::nitro_bars_enabled);
    ImGui::SetItemTooltip("Draws a small nitro bar below every other car. Orange while it fires.");
    ImGui::EndDisabled();
    ImGui::End();
}

void features::menu::render() {
    if (hotkeys::consume(hotkeys::toggle_menu)) {
        visible = !visible;
        logger::write("[menu] INSERT: visible=%d\n", (int)visible);
    }

    ImGuiIO& io = ImGui::GetIO();

    if (io.WantSaveIniSettings) {
        features::config::window_layout = ImGui::SaveIniSettingsToMemory();
        io.WantSaveIniSettings = false;
        features::config::mark_dirty();
    }
    features::config::flush_if_dirty();
    features::scanner::tick();
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    if (screen.y > 0.0f) game::set_screen_aspect(screen.x / screen.y);
    features::esp::render();
    features::replay_hud::render();
    features::notify::render();
    features::farm_hud::render();

    if (features::menu::show_fps) {
        ImGui::SetNextWindowSize(ImVec2(120, 36), ImGuiCond_Always);
        ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.55f);
        ImGui::Begin("##fps", nullptr,
            ImGuiWindowFlags_NoDecoration |
            ImGuiWindowFlags_NoInputs     |
            ImGuiWindowFlags_NoNav        |
            ImGuiWindowFlags_NoMove       |
            ImGuiWindowFlags_NoSavedSettings);
        ImGui::Text("FPS  %.1f", io.Framerate);
        ImGui::End();
    }

    if (!visible) return;

    bool changed = false;

    render_replay_controls(changed);

    ImGui::SetNextWindowSize(ImVec2(400, 330), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(300, 200), ImVec2(FLT_MAX, FLT_MAX));
    ImGui::SetNextWindowPos(
        ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
        ImGuiCond_FirstUseEver,
        ImVec2(0.5f, 0.5f)
    );

    ImGui::Begin("a9tool", &visible, ImGuiWindowFlags_NoCollapse);
    ImGui::PushTextWrapPos(0.0f);

    // A stale build is the single most likely reason for "nothing works", so say
    // it once at the top rather than leaving it to be found in the log.
    if (!game::g_build_ok) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.45f, 0.35f, 1.f));
        ImGui::TextWrapped("%s", game::g_build_status);
        ImGui::TextWrapped("Offset-dependent features are disabled. Re-derive offsets.h "
                           "against this build; the [build] line in the log has the numbers.");
        ImGui::PopStyleColor();
        ImGui::Separator();
    }

    if (ImGui::BeginTabBar("tabs")) {

        if (ImGui::BeginTabItem("General")) {
            render_general_tab(changed);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Visuals")) {
            render_visuals_tab(changed);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Race")) {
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
            ImGui::Separator();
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
            ImGui::BeginDisabled(!features::goals::available());
            changed |= ImGui::Checkbox("Complete all race goals", &features::goals::enabled);
            ImGui::SetItemTooltip("Reports the position and stats each goal asks for when\n"
                                  "the race ends. The server can still refuse them.");
            ImGui::EndDisabled();
            if (!features::goals::available())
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
            ImGui::Separator();
            render_farm(changed);
            if (!game::g_hooks_live) {
                ImGui::Separator();
                ImGui::TextColored(ImVec4(1.f, 0.5f, 0.4f, 1.f),
                                   "Race hooks inactive: %s", game::g_hook_status);
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Players")) {
            render_players_tab(changed);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Rewards")) {
            render_rewards_tab(changed);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Scan")) {
            using namespace features::scanner;

            static int   s_type   = 0;      // 0 = int32, 1 = float
            static int   s_int    = 0;
            static float s_float  = 0.f;

            ImGui::SetNextItemWidth(110);
            if (ImGui::Combo("Type", &s_type, "Int32\0Float\0"))
                type = s_type ? ValueType::Float : ValueType::Int32;

            ImGui::SetNextItemWidth(150);
            if (s_type) {
                ImGui::InputFloat("Value", &s_float);
                ImGui::SetNextItemWidth(150);
                ImGui::InputFloat("+/- tolerance", &tolerance);
                ImGui::SetItemTooltip("The HUD rounds: it shows 235 while the field\n"
                                      "holds 235.42. An exact match finds nothing.");
            } else {
                ImGui::InputInt("Value", &s_int);
            }

            int32_t raw;
            if (s_type) memcpy(&raw, &s_float, 4); else raw = s_int;

            ImGui::BeginDisabled(scanning);
            if (ImGui::Button("First scan")) first_scan(raw);
            ImGui::SameLine();
            if (ImGui::Button("Next: exact")) next_scan(Compare::Exact, raw);
            ImGui::SameLine();
            if (ImGui::Button("Reset")) reset();

            if (ImGui::Button("Changed"))   next_scan(Compare::Changed, raw);
            ImGui::SameLine();
            if (ImGui::Button("Unchanged")) next_scan(Compare::Unchanged, raw);
            ImGui::SameLine();
            if (ImGui::Button("Increased")) next_scan(Compare::Increased, raw);
            ImGui::SameLine();
            if (ImGui::Button("Decreased")) next_scan(Compare::Decreased, raw);
            ImGui::EndDisabled();

            if (scanning) {
                ImGui::SameLine();
                if (ImGui::Button("Stop")) cancel();
            }

            ImGui::Separator();
            ImGui::Text("%s", status);
            if (scanning) ImGui::Text("scanned: %llu MB", (unsigned long long)scanned_mb);

            // The address is the thing you actually want to act on, so every row
            // carries its own buttons: retyping sixteen hex digits into a box to
            // look at a result is not a workflow.
            static uintptr_t s_inspect = 0;
            static int       s_rows    = 24;

            Hit hits[128];
            size_t n = (result_count <= 4096) ? copy_results(hits, 128) : 0;
            if (result_count > 4096) {
                ImGui::TextDisabled("too many results to list - scan again to narrow");
            } else if (n) {
                if (ImGui::BeginTable("results", 4, ImGuiTableFlags_RowBg |
                                                    ImGuiTableFlags_ScrollY |
                                                    ImGuiTableFlags_SizingFixedFit,
                                      ImVec2(0, n > 8 ? 190.f : 0.f))) {
                    for (size_t i = 0; i < n; i++) {
                        int32_t cur = hits[i].raw;
                        peek(hits[i].addr, cur);
                        ImGui::TableNextRow();
                        ImGui::PushID(static_cast<int>(i));

                        ImGui::TableNextColumn();
                        // Selectable so the whole row picks it up for inspection.
                        char label[32];
                        snprintf(label, sizeof(label), "%016llX",
                                 (unsigned long long)hits[i].addr);
                        if (ImGui::Selectable(label, s_inspect == hits[i].addr,
                                              ImGuiSelectableFlags_SpanAllColumns))
                            s_inspect = hits[i].addr;

                        ImGui::TableNextColumn();
                        if (type == ValueType::Float) {
                            float f; memcpy(&f, &cur, 4);
                            ImGui::Text("%.3f", f);
                        } else {
                            ImGui::Text("%d", cur);
                        }

                        ImGui::TableNextColumn();
                        if (is_frozen(hits[i].addr)) {
                            if (ImGui::SmallButton("unfreeze")) unfreeze(hits[i].addr);
                        } else {
                            if (ImGui::SmallButton("freeze")) freeze(hits[i].addr, cur);
                        }

                        ImGui::TableNextColumn();
                        if (ImGui::SmallButton("copy")) {
                            char c[32];
                            snprintf(c, sizeof(c), "%016llX",
                                     (unsigned long long)hits[i].addr);
                            ImGui::SetClipboardText(c);
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }
                ImGui::TextDisabled("click a row to inspect it below");
            }

            // Struct explorer. One found address is only useful if you can see
            // what surrounds it: watching which nearby offsets move when the car
            // accelerates or wrecks is how the rest of the object gets mapped.
            ImGui::Separator();
            static char s_inspect_hex[32] = "";
            ImGui::SetNextItemWidth(160);
            if (ImGui::InputText("Inspect (hex)", s_inspect_hex, sizeof(s_inspect_hex),
                                 ImGuiInputTextFlags_CharsHexadecimal)) {
                uintptr_t typed = 0;
                for (const char* p = s_inspect_hex; *p; ++p) {
                    int d = (*p >= '0' && *p <= '9') ? *p - '0'
                          : (*p >= 'a' && *p <= 'f') ? *p - 'a' + 10
                          : (*p >= 'A' && *p <= 'F') ? *p - 'A' + 10 : -1;
                    if (d < 0) { typed = 0; break; }
                    typed = typed * 16 + static_cast<uintptr_t>(d);
                }
                s_inspect = typed;
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(90);
            ImGui::SliderInt("rows", &s_rows, 4, 64);

            uintptr_t insp = s_inspect;
            if (insp) {
                ImGui::Text("at %016llX", (unsigned long long)insp);
                ImGui::SameLine();
                if (ImGui::SmallButton("dump to log"))
                    dump_to_log(insp, static_cast<size_t>(s_rows) * 4);
                ImGui::SameLine();
                if (ImGui::SmallButton("-0x40")) s_inspect -= 0x40;
                ImGui::SameLine();
                if (ImGui::SmallButton("+0x40")) s_inspect += 0x40;

                std::vector<uint8_t> blk(static_cast<size_t>(s_rows) * 4);
                if (read_block(insp, blk.data(), blk.size())) {
                    if (ImGui::BeginTable("inspect", 5, ImGuiTableFlags_RowBg |
                                                        ImGuiTableFlags_ScrollY |
                                                        ImGuiTableFlags_SizingFixedFit,
                                          ImVec2(0, 220))) {
                        // Keep a copy of the previous frame so a field that just
                        // changed stands out - that is the whole point of sitting
                        // here watching while the car accelerates or wrecks.
                        static std::vector<uint8_t> prev;
                        static uintptr_t prev_base = 0;
                        bool have_prev = (prev_base == insp && prev.size() == blk.size());

                        for (int r = 0; r < s_rows; r++) {
                            int32_t iv; float fv;
                            memcpy(&iv, blk.data() + r * 4, 4);
                            memcpy(&fv, blk.data() + r * 4, 4);
                            bool changed_now = false;
                            if (have_prev) {
                                int32_t pv;
                                memcpy(&pv, prev.data() + r * 4, 4);
                                changed_now = (pv != iv);
                            }
                            uintptr_t row_addr = insp + static_cast<uintptr_t>(r) * 4;

                            ImGui::TableNextRow();
                            ImGui::PushID(1000 + r);
                            if (changed_now)
                                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, .85f, .3f, 1.f));

                            ImGui::TableNextColumn(); ImGui::Text("+%03x", r * 4);
                            ImGui::TableNextColumn(); ImGui::Text("%08x", (unsigned)iv);
                            ImGui::TableNextColumn(); ImGui::Text("%d", iv);
                            ImGui::TableNextColumn();
                            if (fv > -1.0e7f && fv < 1.0e7f) ImGui::Text("%.3f", fv);
                            else                              ImGui::TextDisabled("-");

                            if (changed_now) ImGui::PopStyleColor();

                            ImGui::TableNextColumn();
                            if (is_frozen(row_addr)) {
                                if (ImGui::SmallButton("unfreeze")) unfreeze(row_addr);
                            } else {
                                if (ImGui::SmallButton("freeze")) freeze(row_addr, iv);
                            }
                            ImGui::PopID();
                        }
                        prev      = blk;
                        prev_base = insp;
                        ImGui::EndTable();
                    }
                } else {
                    ImGui::TextDisabled("unreadable");
                }
            }

            Hit frozen[16];
            size_t fn = copy_frozen(frozen, 16);
            if (fn) {
                ImGui::Separator();
                ImGui::TextDisabled("Frozen (rewritten every frame)");
                for (size_t i = 0; i < fn; i++) {
                    ImGui::PushID(static_cast<int>(1000 + i));
                    if (type == ValueType::Float) {
                        float f; memcpy(&f, &frozen[i].raw, 4);
                        ImGui::SetNextItemWidth(110);
                        if (ImGui::InputFloat("##v", &f)) {
                            int32_t r; memcpy(&r, &f, 4);
                            set_frozen_value(frozen[i].addr, r);
                        }
                    } else {
                        int v = frozen[i].raw;
                        ImGui::SetNextItemWidth(110);
                        if (ImGui::InputInt("##v", &v)) set_frozen_value(frozen[i].addr, v);
                    }
                    ImGui::SameLine();
                    ImGui::Text("%p", (void*)frozen[i].addr);
                    ImGui::SameLine();
                    if (ImGui::SmallButton("x")) unfreeze(frozen[i].addr);
                    ImGui::PopID();
                }
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Debug")) {
            ImGui::TextDisabled("INSERT  — toggle menu");
            ImGui::TextDisabled("END     — unload cheat");
            ImGui::Separator();
            ImGui::Text("Display: %.0f x %.0f", io.DisplaySize.x, io.DisplaySize.y);
            ImGui::Text("FPS:     %.1f", io.Framerate);
            ImGui::Separator();
            changed |= ImGui::Checkbox("Log driving data", &features::drive_log::enabled);
            ImGui::SetItemTooltip("Writes your car's speed, nitro use, wall hits and race time to\n"
                                  "the log.");
            ImGui::Separator();
            ImGui::Text("hooks:       %s", game::g_hook_status);
            ImGui::Text("race ptr:    %p", game::g_race);
            ImGui::Text("racer count: %d", game::g_racer_count);
            ImGui::Text("RacerState:  %s", game::racer_state::status_text());
            ImGui::Text("serialiser:  %s, %ld calls%s",
                        game::racer_state::serialiser_hooked ? "hooked" : "NOT hooked",
                        game::racer_state::serialiser_calls,
                        game::racer_state::serialiser_last_state
                            ? (game::racer_state::serialiser_on_stack ? "  (stack buffer)"
                                                                      : "  (real object)")
                            : "");
            if (game::racer_state::mode == game::racer_state::Mode::NotFound &&
                !game::racer_state::deep_running && game::g_racer_count > 0) {
                if (ImGui::SmallButton("Deep search (in a race)")) {
                    // Needs live racer pointers, so it is driven from here rather
                    // than started automatically.
                    game::racer_state::deep_search(0, 0);
                }
                ImGui::SetItemTooltip("Sweeps every writable page for the RacerState\n"
                                      "fingerprint, then finds what points at it.\n"
                                      "Results go to the log. Run it while driving.");
            }

            if (const game::RacerSnapshot* me = local_racer()) {
                float spd = sqrtf(me->velocity.x * me->velocity.x +
                                  me->velocity.y * me->velocity.y +
                                  me->velocity.z * me->velocity.z);
                ImGui::Separator();
                ImGui::TextDisabled("Local player");
                ImGui::Text("pos:      %.1f  %.1f  %.1f", me->pos.x, me->pos.y, me->pos.z);
                ImGui::Text("speed:    %.1f", spd);
                ImGui::Text("ang vel:  %.2f  %.2f  %.2f",
                            me->angVelocity.x, me->angVelocity.y, me->angVelocity.z);
                ImGui::Text("nitro:    %.0f%%  %s", me->nitroNorm * 100.f,
                            me->nitroActive ? "(firing)" : "");
            }

            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::PopTextWrapPos();
    ImGui::End();

    if (changed) features::config::mark_dirty();
}
