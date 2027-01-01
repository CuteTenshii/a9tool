#include "road_history.h"
#include "../utils/binfile.h"
#include "../utils/data_file.h"
#include "../utils/log.h"
#include <windows.h>
#include <algorithm>
#include <vector>

namespace {

using features::road_history::Entry;

constexpr char     kFileName[] = "a9tool_roads.bin";
constexpr uint32_t kFileFormat = 0x31445241;   // "ARD1"

std::vector<Entry> s_history;

} // namespace

Entry& features::road_history::of(uint64_t road) {
    const auto known = std::find_if(s_history.begin(), s_history.end(),
                                    [road](const Entry& h) { return h.road == road; });
    if (known != s_history.end()) return *known;
    s_history.push_back({ road, 0, 0 });
    return s_history.back();
}

void features::road_history::load() {
    char path[MAX_PATH];
    binfile::Reader file;
    if (!data_file::path(kFileName, path, sizeof(path)) || !file.load(path, kFileFormat)) return;
    Entry h{};
    s_history.clear();
    while (file.get(h.road) && file.get(h.drives) && file.get(h.wrecks)) s_history.push_back(h);
    logger::write("[route] loaded the wrecks of %d road(s)\n", static_cast<int>(s_history.size()));
}

void features::road_history::save() {
    char path[MAX_PATH];
    binfile::Writer file;
    for (const Entry& h : s_history) {
        if (h.drives == 0) continue;
        file.put(h.road);
        file.put(h.drives);
        file.put(h.wrecks);
    }
    if (!data_file::path(kFileName, path, sizeof(path)) || !file.save(path, kFileFormat))
        logger::write("[route] the wrecks could not be saved\n");
}
