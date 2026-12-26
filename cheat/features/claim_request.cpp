#include "claim_request.h"
#include "notify.h"
#include "../offsets.h"
#include "../utils/hookguard.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <cstdio>

namespace {

// How long a request that changed nothing waits before it is sent again.
constexpr ULONGLONG kRetryMs = 60000;

using claim_request::Callback;

void callback_invoke(Callback* self, const uint8_t* result) {
    hookguard::Scope guard;
    self->request->finish(result[offsets::CLAIM_RESULT_ACCEPTED] != 0);
}
Callback* callback_move(Callback* self, void** storage, size_t) {
    *storage = nullptr;
    return self;
}
bool callback_is_empty(const Callback*) { return false; }
void callback_destroy(Callback*, int32_t) {}

const void* const kCallbackVtable[] = {
    reinterpret_cast<const void*>(callback_invoke),
    reinterpret_cast<const void*>(callback_move),
    reinterpret_cast<const void*>(callback_is_empty),
    reinterpret_cast<const void*>(callback_destroy),
};

} // namespace

namespace claim_request {

Request::Request(const char* name, void (*resume)()) : name_(name), resume_(resume) {}

bool Request::begin(uint64_t key) {
    const ULONGLONG now = GetTickCount64();
    if (now < retry_at_ && (in_flight_ || key == key_)) return false;
    in_flight_ = true;
    key_       = key;
    retry_at_  = now + kRetryMs;
    thread_    = GetCurrentThreadId();
    return true;
}

void Request::finish(bool accepted) {
    in_flight_ = false;
    logger::write("[claims] %s: %s\n", name_, accepted ? "claimed" : "refused");
    if (accepted) {
        char title[64];
        snprintf(title, sizeof(title), "%s claimed", name_);
        features::notify::push(features::notify::Kind::Info, title, nullptr);
    }
    if (GetCurrentThreadId() == thread_) resume_();
}

Callback::Callback(Request* request) : vtable(kCallbackVtable), request(request) {}

void* get_object(void* object, uintptr_t slot) {
    void* out = nullptr;
    mem::vcall<void*>(object, slot, &out);
    return out;
}

void* services_of(void* provider) {
    void* root = mem::read<void*>(reinterpret_cast<uintptr_t>(provider) + offsets::PROVIDER_ROOT);
    return get_object(root, offsets::ROOT_VT_SERVICES);
}

} // namespace claim_request
