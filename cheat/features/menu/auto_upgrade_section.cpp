#include "sections.h"
#include "../auto_upgrade.h"
#include <imgui.h>
#include <algorithm>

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

void features::menu::auto_upgrade_section(bool& changed) {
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
