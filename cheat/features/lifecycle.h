#pragma once

// Starts, runs and stops every feature. The only place that knows all of them.
namespace features::lifecycle {

// Loads the settings and saved data. Call before install().
void load();

// Creates the hooks of the game and of every feature, without enabling them.
void install();

// Ends what needs live hooks to end. Call while they still are.
void begin_shutdown();

// Puts back what disabling the hooks does not. Call right after that.
void restore_patches();

// Call once the hooks are off. drained says that no hook body is running any more.
void finish_shutdown(bool drained);

} // namespace features::lifecycle
