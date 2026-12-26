#pragma once

// Short on-screen messages, shown whether or not the menu is open.
namespace features::notify {

enum class Kind { Info, Warning };

// Safe from any thread. The text is copied; `detail` may be null. A message that is still
// on screen is counted up instead of shown twice.
void push(Kind kind, const char* title, const char* detail);

// Render thread only, between ImGui::NewFrame and ImGui::Render.
void render();

} // namespace features::notify
