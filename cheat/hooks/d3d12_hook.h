#pragma once

namespace hook::d3d12 {
    struct VtableHints {
        void* present;
        void* resize_buffers;
        void* exec_cmd_lists;
    };

    bool init(const VtableHints* hints = nullptr);

    // False when a hook body could not be waited out: the caller must then not
    // free the crash handler or the log, and must not unload the image.
    bool shutdown();
}
