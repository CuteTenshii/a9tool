#include "requests.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/memory.h"
#include <string>

namespace {

using QueueRequest_t = int64_t*(*)(void* service, uintptr_t* request);

constexpr size_t kMaxNameLength = 63;

QueueRequest_t o_queue_request = nullptr;

std::string name_of(uintptr_t request) {
    uintptr_t name = 0;
    if (!request || !mem::safe_read(request + offsets::REQUEST_NAME, &name, sizeof(name)) || !name)
        return {};
    return mem::read_string(name + offsets::STRING_CHARS, kMaxNameLength);
}

int64_t* hk_queue_request(void* service, uintptr_t* request) {
    hookguard::Scope guard;
    const std::string name = request ? name_of(*request) : std::string();
    if (!name.empty()) logger::write("[request] %s\n", name.c_str());
    return o_queue_request(service, request);
}

} // namespace

void game::requests::install_hook(uintptr_t base) {
    hook::create("queue_request", base, offsets::QUEUE_REQUEST_RVA, hk_queue_request,
                 &o_queue_request);
}
