#include "features.h"
#include "notify.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstring>

bool features::restart::enabled = false;

namespace {

struct Callable;

struct CallableVtable {
    void      (*invoke)(Callable* self, const void* result);
    Callable* (*move)(Callable* self, void** storage, size_t storage_size);
    bool      (*is_empty)(const Callable* self);
    void      (*destroy)(Callable* self, int32_t on_heap);
};

struct Callable {
    const CallableVtable* vtable;
};

// The game's callback object. A small callable lives inside storage, so this cannot be copied.
struct CallbackRef {
    Callable* callable;
    void*     storage[5];

    void destroy() {
        if (callable->vtable->is_empty(callable)) return;
        callable->vtable->destroy(callable, storage[0] ? 0 : 1);
    }
};

struct Answer {
    const void* vtable;
    void*       records[3];
    void*       numbers[3];
    int32_t     attempt_id;
    uint8_t     flags[4];
};
static_assert(offsetof(Answer, records) == offsets::START_ANSWER_RECORDS);
static_assert(offsetof(Answer, numbers) == offsets::START_ANSWER_NUMBERS);
static_assert(offsetof(Answer, attempt_id) == offsets::START_ANSWER_ATTEMPT_ID);
static_assert(sizeof(Answer) == offsets::START_ANSWER_ACCEPTED);

struct Request {
    int32_t event_id;
    int32_t car_id;
    int32_t option;

    bool operator==(const Request& other) const {
        return event_id == other.event_id && car_id == other.car_id && option == other.option;
    }
};

enum class Delivery { None, Waiting, Running };

using Answered_t    = void*(*)(void* command, uint8_t* response);
using CancelRace_t  = int64_t(*)(void* service, const int32_t* attempt_id, const void* reason,
                                 void* callback);
using AskRestart_t  = int64_t(*)(void* pause_screen);
using CopyRecords_t = void*(*)(void* answer, const void* from);
using CopyNumbers_t = void*(*)(void* numbers, const void* from);
using FreeList_t    = void(*)(void* list);

Answered_t    o_answered     = nullptr;
CancelRace_t  o_cancel       = nullptr;
AskRestart_t  o_ask_restart  = nullptr;
CopyRecords_t s_copy_records = nullptr;
CopyNumbers_t s_copy_numbers = nullptr;
FreeList_t    s_free_records = nullptr;
FreeList_t    s_free_numbers = nullptr;
uintptr_t     s_base         = 0;
bool          s_hooked       = false;

std::atomic<DWORD> s_thread{0};

// Everything below belongs to the game thread.
Request     s_request{};
Answer      s_answer{};
bool        s_awaiting_answer = false;
bool        s_has_answer      = false;
bool        s_asking_restart  = false;
bool        s_restarting      = false;
CallbackRef s_callback{};
Delivery    s_delivery = Delivery::None;

void callable_invoke(Callable*, const void*) {}
Callable* callable_move(Callable* self, void** storage, size_t) {
    *storage = nullptr;
    return self;
}
bool callable_is_empty(const Callable*) { return true; }
void callable_destroy(Callable*, int32_t) {}

const CallableVtable kEmptyVtable = { callable_invoke, callable_move, callable_is_empty,
                                      callable_destroy };
Callable s_empty{ &kEmptyVtable };

void copy_answer(Answer& to, const Answer& from) {
    s_copy_records(&to, &from);
    s_copy_numbers(to.numbers, from.numbers);
    to.vtable     = from.vtable;
    to.attempt_id = from.attempt_id;
    memcpy(to.flags, from.flags, sizeof(to.flags));
}

void free_answer(Answer& answer) {
    s_free_numbers(answer.numbers);
    s_free_records(answer.records);
}

void drop_answer() {
    if (s_has_answer) free_answer(s_answer);
    s_has_answer = false;
}

// Leaves the caller an empty callback, as the real requests do.
void discard_callback(CallbackRef& from) {
    from.destroy();
    from.callable = &s_empty;
}

void take_callback(CallbackRef& from) {
    s_callback.callable = from.callable->vtable->move(from.callable, s_callback.storage,
                                                      sizeof(s_callback.storage));
    discard_callback(from);
}

// Whether nobody is waiting to hear back through this callback.
bool ignores_result(const CallbackRef& callback) {
    const uintptr_t callable = reinterpret_cast<uintptr_t>(callback.callable);
    uintptr_t       function = 0;
    return mem::has_vtable(callback.callable, s_base + offsets::FUNCTION_CALLABLE_VTABLE_RVA) &&
           mem::safe_read(callable + offsets::FUNCTION_CALLABLE_TARGET, &function,
                          sizeof(function)) &&
           function == s_base + offsets::NO_OP_FUNCTION_RVA;
}

void warn_paid(const char* reason) {
    logger::write("[restart] this restart is paid: %s\n", reason);
    features::notify::push(features::notify::Kind::Warning, "This restart was not free", reason);
}

void* hk_answered(void* command, uint8_t* response) {
    hookguard::Scope guard;
    if (s_awaiting_answer && GetCurrentThreadId() == s_thread) {
        s_awaiting_answer = false;
        const bool accepted = response[offsets::START_ANSWER_ACCEPTED] != 0;
        if (accepted && mem::has_vtable(response, s_base + offsets::START_ANSWER_VTABLE_RVA)) {
            copy_answer(s_answer, *reinterpret_cast<const Answer*>(response));
            s_has_answer = true;
            logger::write("[restart] event %d: saved the answer for attempt %d\n",
                          s_request.event_id, s_answer.attempt_id);
        } else {
            logger::write("[restart] event %d: start %s, nothing saved\n", s_request.event_id,
                          accepted ? "answered in an unknown form" : "refused");
        }
    }
    return o_answered(command, response);
}

int64_t hk_cancel(void* service, const int32_t* attempt_id, const void* reason, void* callback) {
    hookguard::Scope guard;
    if (GetCurrentThreadId() == s_thread) {
        CallbackRef& ref = *static_cast<CallbackRef*>(callback);
        if (features::restart::enabled && features::restart::available() && s_asking_restart &&
            s_has_answer && *attempt_id == s_answer.attempt_id) {
            if (ignores_result(ref)) {
                logger::write("[restart] cancel of attempt %d held back\n", *attempt_id);
                discard_callback(ref);
                return 0;
            }
            logger::write("[restart] the game waits for the cancel, so it has to be sent\n");
        }
        drop_answer();
    }
    logger::write("[restart] the game cancels attempt %d\n", *attempt_id);
    return o_cancel(service, attempt_id, reason, callback);
}

int64_t hk_ask_restart(void* pause_screen) {
    hookguard::Scope guard;
    s_asking_restart = true;
    const int64_t result = o_ask_restart(pause_screen);
    s_asking_restart = false;
    uint8_t confirmed = 0;
    mem::safe_read(reinterpret_cast<uintptr_t>(pause_screen) + offsets::PAUSE_RESTART_CONFIRMED,
                   &confirmed, sizeof(confirmed));
    s_restarting = confirmed != 0;
    logger::write("[restart] restart %s\n", s_restarting ? "confirmed" : "declined");
    return result;
}

} // namespace

void features::restart::install_hook(uintptr_t base) {
    s_base = base;
    for (const uintptr_t rva : { offsets::COPY_ANSWER_RECORDS_RVA, offsets::COPY_INT_LIST_RVA,
                                 offsets::FREE_ANSWER_RECORDS_RVA, offsets::FREE_INT_LIST_RVA })
        if (!rva || !mem::is_executable_address(base, base + rva)) {
            logger::write("[restart] no usable answer functions on this build\n");
            return;
        }
    s_copy_records = reinterpret_cast<CopyRecords_t>(base + offsets::COPY_ANSWER_RECORDS_RVA);
    s_copy_numbers = reinterpret_cast<CopyNumbers_t>(base + offsets::COPY_INT_LIST_RVA);
    s_free_records = reinterpret_cast<FreeList_t>(base + offsets::FREE_ANSWER_RECORDS_RVA);
    s_free_numbers = reinterpret_cast<FreeList_t>(base + offsets::FREE_INT_LIST_RVA);

    s_hooked = hook::create("career_cancel", base, offsets::CAREER_CANCEL_RACE_RVA, hk_cancel,
                            &o_cancel) &&
               hook::create("career_start_answered", base, offsets::CAREER_START_ANSWERED_RVA,
                            hk_answered, &o_answered) &&
               hook::create("ask_restart", base, offsets::PAUSE_ASK_RESTART_RVA, hk_ask_restart,
                            &o_ask_restart);
}

// The replayed answer is delivered by the farm's message loop hook.
bool features::restart::available() { return s_hooked && features::farm::available(); }

bool features::restart::career_starting(int32_t event_id, int32_t car_id, int32_t option,
                                        void* callback) {
    if (!available()) return false;
    const Request request{ event_id, car_id, option };
    const bool    restarting = s_restarting;
    s_restarting = false;
    s_thread     = GetCurrentThreadId();

    if (enabled && restarting) {
        if (!s_has_answer)
            warn_paid("The first attempt can no longer be used");
        else if (!(request == s_request))
            warn_paid("The event or the car changed");
        else if (s_delivery != Delivery::None)
            warn_paid("The last restart is still loading");
        else {
            take_callback(*static_cast<CallbackRef*>(callback));
            s_delivery = Delivery::Waiting;
            logger::write("[restart] event %d: start request held back, attempt %d goes on\n",
                          event_id, s_answer.attempt_id);
            return true;
        }
    }

    drop_answer();
    s_request         = request;
    s_awaiting_answer = true;
    return false;
}

void features::restart::career_finishing(int32_t attempt_id) {
    if (s_has_answer)
        logger::write("[restart] attempt %d finished, attempt %d was saved\n", attempt_id,
                      s_answer.attempt_id);
    s_restarting = false;
    drop_answer();
}

void features::restart::other_race_starting() {
    if (enabled && s_restarting) warn_paid("Only career races can restart for free");
    s_restarting = false;
    if (available()) drop_answer();
}

void features::restart::tick() {
    if (s_delivery != Delivery::Waiting || GetCurrentThreadId() != s_thread) return;
    s_delivery = Delivery::Running;

    alignas(void*) uint8_t result[offsets::START_RESULT_SIZE] = {};
    Answer& answer = *reinterpret_cast<Answer*>(result);
    copy_answer(answer, s_answer);
    result[offsets::START_ANSWER_ACCEPTED] = 1;
    logger::write("[restart] handing the game the saved answer for attempt %d\n",
                  answer.attempt_id);
    features::notify::push(features::notify::Kind::Info, "Free restart",
                           "Still using the attempt you paid for");

    s_callback.callable->vtable->invoke(s_callback.callable, result);
    s_callback.destroy();
    free_answer(answer);
    s_delivery = Delivery::None;
}
