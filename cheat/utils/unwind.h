#pragma once

// x64 exception handling needs the image's .pdata registered with the OS
// unwinder. The loader does that for a normally-loaded DLL, but a manual-mapped
// image is not in the loader list, so nothing can unwind through our frames:
// any C++ throw inside the DLL dies instead of unwinding, and StackWalk64 in the
// crash handler cannot walk our own functions — exactly when it matters.
namespace unwind {

    // No-op when the image is already known to the loader.
    void register_image(void* image_base);
    void unregister();

} // namespace unwind
