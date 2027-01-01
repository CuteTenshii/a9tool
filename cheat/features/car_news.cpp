#include "car_news.h"
#include "car_assembly.h"
#include "car_unlock.h"
#include "star_up.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/log.h"
#include "../utils/memory.h"

namespace {

using ShowNews_t = void*(*)(uintptr_t rewards, void* out);
using AddNews_t  = void*(*)(void* context, void* list, const void* car_ids, int32_t kind);

ShowNews_t o_show_news = nullptr;
AddNews_t  o_add_news  = nullptr;

bool skips(int32_t kind) {
    switch (kind) {
    case offsets::CAR_NEWS_KIND_NEW_CAR:
        return features::car_unlock::enabled && features::car_unlock::available();
    case offsets::CAR_NEWS_KIND_STAR_UP:
        return features::star_up::enabled && features::star_up::available();
    case offsets::CAR_NEWS_KIND_PART:
        return features::car_assembly::enabled && features::car_assembly::available();
    default:
        return false;
    }
}

const char* name_of(int32_t kind) {
    switch (kind) {
    case offsets::CAR_NEWS_KIND_NEW_CAR: return "new car";
    case offsets::CAR_NEWS_KIND_STAR_UP: return "star-up";
    case offsets::CAR_NEWS_KIND_PART:    return "car part";
    default:                             return "unknown";
    }
}

// Makes a vector of the game look empty for a while. The game still owns and frees it.
class HiddenList {
public:
    HiddenList(uintptr_t vector, int32_t kind) : last_(skips(kind) ? vector + sizeof(uintptr_t) : 0) {
        if (!last_) return;
        const auto first = mem::read<uintptr_t>(vector);
        end_ = mem::read<uintptr_t>(last_);
        if (end_ != first) logger::write("[car news] skipped the %s popup\n", name_of(kind));
        mem::write(last_, first);
    }
    ~HiddenList() {
        if (last_) mem::write(last_, end_);
    }
    HiddenList(const HiddenList&)            = delete;
    HiddenList& operator=(const HiddenList&) = delete;

private:
    uintptr_t last_;
    uintptr_t end_ = 0;
};

void* hk_show_news(uintptr_t rewards, void* out) {
    hookguard::Scope guard;
    const HiddenList new_cars(rewards + offsets::CAR_NEWS_NEW_CARS, offsets::CAR_NEWS_KIND_NEW_CAR);
    const HiddenList star_ups(rewards + offsets::CAR_NEWS_STAR_UPS, offsets::CAR_NEWS_KIND_STAR_UP);
    const HiddenList parts(rewards + offsets::CAR_NEWS_PARTS, offsets::CAR_NEWS_KIND_PART);
    return o_show_news(rewards, out);
}

void* hk_add_news(void* context, void* list, const void* car_ids, int32_t kind) {
    hookguard::Scope guard;
    if (!skips(kind)) return o_add_news(context, list, car_ids, kind);
    const auto ids = reinterpret_cast<uintptr_t>(car_ids);
    if (mem::read<uintptr_t>(ids) != mem::read<uintptr_t>(ids + sizeof(uintptr_t)))
        logger::write("[car news] skipped the %s popup of a reward\n", name_of(kind));
    return nullptr;
}

} // namespace

void features::car_news::install_hook(uintptr_t base) {
    hook::create("show_car_news", base, offsets::SHOW_CAR_NEWS_RVA, hk_show_news, &o_show_news);
    hook::create("add_car_news", base, offsets::ADD_CAR_NEWS_RVA, hk_add_news, &o_add_news);
}
