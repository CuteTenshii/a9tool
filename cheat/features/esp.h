#pragma once
#include "../game/camera_pose.h"

namespace features::esp {
    extern bool enabled;        // minimap panel
    extern bool world_enabled;  // boxes drawn over the cars themselves
    extern bool show_distance;

    // Once per HUD update, on the game's thread: works out where the boxes go.
    void update(void* camera);
    // The same with every pose of the race camera: in replays the HUD is not updated.
    void update_replay(const game::CameraPose& pose);
    void render();
}
