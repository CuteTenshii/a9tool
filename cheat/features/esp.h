#pragma once

namespace features::esp {
    extern bool enabled;        // minimap panel
    extern bool world_enabled;  // boxes drawn over the cars themselves
    extern bool show_distance;

    // Once per HUD update, on the game's thread: works out where the boxes go.
    void update(void* camera);
    void render();
}
