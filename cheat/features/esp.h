#pragma once

namespace features::esp {
    extern bool enabled;        // minimap panel
    extern bool world_enabled;  // boxes drawn over the cars themselves
    extern bool show_distance;
    void render();
}
