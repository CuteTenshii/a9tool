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

constexpr size_t kMaxErrorLength = 800;

using claim_request::Callback;

// Only the game knows how to print the reason inside an error.
void log_refusal(const uint8_t* result) {
    using PrintError_t    = void*(*)(const void* error, uintptr_t* out);
    using ReleaseString_t = void(*)(uintptr_t* string);

    uint8_t         has_error = 0;
    const uintptr_t base      = mem::module_base();
    const uintptr_t print     = base + offsets::PRINT_ERROR_RVA;
    const uintptr_t release   = base + offsets::RELEASE_STRING_RVA;
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(result) + offsets::CLAIM_RESULT_HAS_ERROR,
                        &has_error, sizeof(has_error)) ||
        has_error != 1 || !mem::is_executable_address(base, print) ||
        !mem::is_executable_address(base, release))
        return;

    uintptr_t text = 0;
    reinterpret_cast<PrintError_t>(print)(result + offsets::CLAIM_RESULT_ERROR, &text);
    if (!text) return;
    logger::write("[claims] refused: %s\n",
                  mem::read_string(text + offsets::STRING_CHARS, kMaxErrorLength).c_str());
    reinterpret_cast<ReleaseString_t>(release)(&text);
}

void callback_invoke(Callback* self, const uint8_t* result) {
    hookguard::Scope guard;
    const bool accepted = result[offsets::CLAIM_RESULT_ACCEPTED] != 0;
    if (!accepted) log_refusal(result);
    self->request->finish(accepted);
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

Request::Request(const char* name, void (*resume)(), const char* notice)
    : name_(name), resume_(resume), notice_(notice) {}

bool Request::begin(uint64_t key, const std::string& detail) {
    const ULONGLONG now = GetTickCount64();
    if (now < retry_at_ && (in_flight_ || key == key_)) return false;
    in_flight_ = true;
    key_       = key;
    detail_    = detail;
    retry_at_  = now + kRetryMs;
    thread_    = GetCurrentThreadId();
    return true;
}

void Request::finish(bool accepted) {
    in_flight_ = false;
    accepted_  = accepted;
    logger::write("[claims] %s: %s\n", name_, accepted ? "accepted" : "refused");
    const bool silent = notice_ && !*notice_;
    if (accepted && !silent) {
        char title[64];
        if (notice_) snprintf(title, sizeof(title), "%s", notice_);
        else         snprintf(title, sizeof(title), "%s claimed", name_);
        features::notify::push(features::notify::Kind::Info, title,
                               detail_.empty() ? nullptr : detail_.c_str());
    }
    if (GetCurrentThreadId() != thread_) return;
    answered_ = true;
    resume_();
}

bool Request::waiting() const { return in_flight_ && GetTickCount64() < retry_at_; }

bool Request::take_answer() {
    const bool answered = answered_;
    answered_           = false;
    return answered;
}

Callback::Callback(Request* request) : vtable(kCallbackVtable), request(request) {}

void log_unrecognised(bool& logged, const char* feature, const char* what, const char* skipped) {
    if (!logged) logger::write("[%s] %s not recognised, %s skipped\n", feature, what, skipped);
    logged = true;
}

void* get_object(void* object, uintptr_t slot) { return mem::vcall_out<void*>(object, slot); }

void* services_of(void* provider) {
    void* root = mem::read<void*>(reinterpret_cast<uintptr_t>(provider) + offsets::PROVIDER_ROOT);
    return get_object(root, offsets::ROOT_VT_SERVICES);
}

void* car_service(void* provider, uintptr_t slot, uintptr_t request_rva) {
    void* service = get_object(services_of(provider), offsets::SERVICES_VT_CARS);
    if (!service) return nullptr;
    const auto vtable = mem::read<uintptr_t>(reinterpret_cast<uintptr_t>(service));
    return mem::read<uintptr_t>(vtable + slot) == mem::module_base() + request_rva ? service
                                                                                 : nullptr;
}

} // namespace claim_request
