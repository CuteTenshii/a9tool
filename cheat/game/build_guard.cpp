#include "build_guard.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"

namespace game {

bool        g_build_ok     = false;
const char* g_build_status = "not checked yet";

} // namespace game

bool game::verify_build(uintptr_t base) {
    static bool s_done = false;
    if (s_done) return g_build_ok;
    s_done = true;

    mem::ImageInfo img{};
    if (!mem::image_info(base, img)) {
        g_build_status = "could not read the game PE header";
        logger::write("[build] could not read the PE header at %p\n",
                      reinterpret_cast<void*>(base));
        return false;
    }

    // Logged unconditionally: these two numbers are what gets pasted into
    // offsets.h after a game update.
    logger::write("[build] base=%p  SizeOfImage=0x%08x  TimeDateStamp=0x%08x\n",
                  reinterpret_cast<void*>(base), img.size_of_image, img.timestamp);

    if (offsets::EXPECTED_SIZE_OF_IMAGE == 0 && offsets::EXPECTED_TIMESTAMP == 0) {
        // Guard deliberately disabled; the per-target section check still applies.
        g_build_ok     = true;
        g_build_status = "unchecked (no expected build recorded)";
        logger::write("[build] no expected build recorded - guard disabled\n");
        return true;
    }

    bool size_ok = (offsets::EXPECTED_SIZE_OF_IMAGE == 0 ||
                    img.size_of_image == offsets::EXPECTED_SIZE_OF_IMAGE);
    bool time_ok = (offsets::EXPECTED_TIMESTAMP == 0 ||
                    img.timestamp == offsets::EXPECTED_TIMESTAMP);

    if (size_ok && time_ok) {
        g_build_ok     = true;
        g_build_status = "build matches";
        logger::write("[build] matches the build these offsets were derived from\n");
        return true;
    }

    g_build_ok     = false;
    g_build_status = "GAME UPDATED - offsets are for a different build";
    logger::write("[build] MISMATCH: expected SizeOfImage=0x%08x TimeDateStamp=0x%08x. "
                  "The game has been updated; every RVA in offsets.h is stale. "
                  "All offset-dependent features are disabled.\n",
                  offsets::EXPECTED_SIZE_OF_IMAGE, offsets::EXPECTED_TIMESTAMP);
    return false;
}
