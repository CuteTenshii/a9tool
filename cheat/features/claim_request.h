#pragma once
#include <windows.h>
#include <cstdint>

namespace claim_request {

// One kind of claim. Keeps it from being sent twice, or over and over when refused.
class Request {
public:
    // resume runs on the game thread once the server has answered.
    Request(const char* name, void (*resume)());

    // False while one is in flight, or when the same one was sent a moment ago.
    bool begin(uint64_t key);

    void finish(bool accepted);

private:
    const char* name_;
    void      (*resume_)();
    DWORD       thread_    = 0;
    uint64_t    key_       = 0;
    ULONGLONG   retry_at_  = 0;
    bool        in_flight_ = false;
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

// Calls a getter that writes a pointer through its first argument.
void* get_object(void* object, uintptr_t slot);

// The object that hands out the server request services.
void* services_of(void* provider);

} // namespace claim_request
