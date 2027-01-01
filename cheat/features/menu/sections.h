#pragma once

// The parts of the menu. Each sets changed when a setting has to be saved.
namespace features::menu {

void general_tab(bool& changed);
void visuals_tab(bool& changed);
void race_tab(bool& changed);
void players_tab(bool& changed);
void rewards_tab(bool& changed);
void scan_tab();
void debug_tab(bool& changed);

// Inside the race tab.
void farm_section(bool& changed);
// Inside the rewards tab.
void auto_upgrade_section(bool& changed);

// A window of its own, only while a replay runs.
void replay_controls(bool& changed);

} // namespace features::menu
