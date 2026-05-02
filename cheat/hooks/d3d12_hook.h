#pragma once

namespace hook::d3d12 {
    struct VtableHints {
        void* present;
        void* resize_buffers;
        void* exec_cmd_lists;
    };

    bool init(const VtableHints* hints = nullptr);
    void shutdown();
}
