#pragma once
#include <windows.h>
#include <cstdint>
#include <string>

namespace claim_request {

// One kind of claim. Keeps it from being sent twice, or over and over when refused.
class Request {
public:
    // As the notice: shows no notification.
    static constexpr const char* NO_NOTICE = "";

    // resume runs on the game thread once the server has answered. The notification says
    // "<name> claimed" unless there is a notice.
    Request(const char* name, void (*resume)(), const char* notice = nullptr);

    // False while one is in flight, or when the same one was sent a moment ago. The detail is
    // shown in the notification.
    bool begin(uint64_t key, const std::string& detail = {});

    void finish(bool accepted);

    // False again when no answer came in time.
    bool waiting() const;

    // An answer came that resume was called for and take_answer() has not cleared.
    bool answered() const { return answered_; }
    bool take_answer();

    // What the server said to the last one it answered.
    bool accepted() const { return accepted_; }

private:
    const char* name_;
    void      (*resume_)();
    const char* notice_;
    std::string detail_;
    DWORD       thread_    = 0;
    uint64_t    key_       = 0;
    ULONGLONG   retry_at_  = 0;
    bool        in_flight_ = false;
    bool        accepted_  = false;
    bool        answered_  = false;
};

// Stands in for the game's callback object. The game moves and destroys the one it is
// given; ours are static and hold no state, so both do nothing.
struct Callback {
    const void* const* vtable;
    Request*           request;

    explicit Callback(Request* request);
};

// What the claim functions take: the callback, then room for the game to store one inline.
struct CallbackRef {
    Callback* callback;
    void*     storage[5];
};

// Logs once per flag that the game's data is not laid out as expected. skipped is what the
// feature leaves out because of it.
void log_unrecognised(bool& logged, const char* feature, const char* what, const char* skipped);

// Calls a getter that writes a pointer through its first argument.
void* get_object(void* object, uintptr_t slot);

// The object that hands out the server request services.
void* services_of(void* provider);

// The service for requests about cars. Null unless its slot holds the request at this RVA.
void* car_service(void* provider, uintptr_t slot, uintptr_t request_rva);

} // namespace claim_request
