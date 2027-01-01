#include "sections.h"
#include "../car_names.h"
#include "../esp.h"
#include "../fov.h"
#include "../menu.h"
#include "../platform_icon.h"
#include "../result_ping.h"
#include "../../game/hud.h"
#include <imgui.h>

void features::menu::visuals_tab(bool& changed) {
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
