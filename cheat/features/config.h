#pragma once
#include <cstddef>
#include <string>

namespace features::config {
    void load();
    void save();

    // Window sizes and positions in ImGui's ini format, saved after the settings.
    extern std::string window_layout;

    // Menu widgets call this when the user changes something. The settings then
    // get written by the next throttled flush, so a game crash no longer loses
    // everything the user set up this session (save() alone only ran on unload).
    void mark_dirty();

    // Called once per rendered frame; writes at most once every few seconds.
    void flush_if_dirty();

    // Path of a file kept next to the settings; false when there is no usable folder.
    bool file_path(const char* name, char* out, size_t size);
}
