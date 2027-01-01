#include "restart.h"
#include "farm.h"
#include "notify.h"
#include "../game/race.h"
#include "../offsets.h"
#include "../utils/caller.h"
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

// Large enough for both kinds; a career race's ends before its last field.
struct Answer {
    const void* vtable;
    void*       records[3];
    void*       numbers[3];
    int32_t     attempt_id;
    uint8_t     flags[4];
    uint8_t     daily_event[0x10];
};
static_assert(offsetof(Answer, records) == offsets::START_ANSWER_RECORDS);
static_assert(offsetof(Answer, numbers) == offsets::START_ANSWER_NUMBERS);
static_assert(offsetof(Answer, attempt_id) == offsets::START_ANSWER_ATTEMPT_ID);
static_assert(offsetof(Answer, daily_event) == offsets::CAREER_START_ANSWER_SIZE);
static_assert(sizeof(Answer) == offsets::EVENT_START_ANSWER_SIZE);

struct RaceKind {
    const char* name;
    size_t      answer_size;
};
constexpr RaceKind kCareer     { "career", offsets::CAREER_START_ANSWER_SIZE };
constexpr RaceKind kDailyEvent { "daily event", offsets::EVENT_START_ANSWER_SIZE };

struct Request {
    const RaceKind* kind;
    // The number of a career event, or the address of a daily event's name. The game keeps one
    // copy of every string, so equal names have the same address.
    uintptr_t       event;
    int32_t         car_id;
    int32_t         option;

    bool operator==(const Request& other) const {
        return kind == other.kind && event == other.event && car_id == other.car_id &&
               option == other.option;
    }
};

enum class Delivery { None, Waiting, Running };

using Answered_t    = void*(*)(void* command, uint8_t* response);
using CancelRace_t  = int64_t(*)(void* service, const int32_t* attempt_id, const void* reason,
                                 void* callback);
using CancelEvent_t = int64_t(*)(void* service, const void* event_id, const int32_t* attempt_id,
                                 const void* reason, void* callback);
using AskRestart_t  = int64_t(*)(void* pause_screen);
using CopyRecords_t = void*(*)(void* answer, const void* from);
using CopyNumbers_t = void*(*)(void* numbers, const void* from);
using FreeList_t    = void(*)(void* list);
using PauseStep_t   = void(*)(void* pause_screen);
using CloseScreen_t = void*(*)(void* screen, const int32_t* result, bool animate);
using EventCost_t   = int32_t*(*)(void* event, int32_t* out);

Answered_t    o_career_answered = nullptr;
Answered_t    o_event_answered  = nullptr;
CancelRace_t  o_career_cancel   = nullptr;
CancelEvent_t o_event_cancel    = nullptr;
AskRestart_t  o_ask_restart     = nullptr;
CopyRecords_t s_copy_records    = nullptr;
CopyNumbers_t s_copy_numbers    = nullptr;
FreeList_t    s_free_records    = nullptr;
FreeList_t    s_free_numbers    = nullptr;
PauseStep_t   s_report_restart  = nullptr;
PauseStep_t   s_cancel_attempt  = nullptr;
CloseScreen_t s_close_screen    = nullptr;
PauseStep_t   o_update_buttons  = nullptr;
PauseStep_t   o_event_buttons   = nullptr;
EventCost_t   o_event_cost      = nullptr;
uintptr_t     s_base            = 0;
bool          s_hooked          = false;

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

void copy_answer(Answer& to, const Answer& from, const RaceKind& kind) {
    constexpr size_t kPlain = offsets::START_ANSWER_ATTEMPT_ID;
    s_copy_records(&to, &from);
    s_copy_numbers(to.numbers, from.numbers);
    to.vtable = from.vtable;
    memcpy(reinterpret_cast<uint8_t*>(&to) + kPlain,
           reinterpret_cast<const uint8_t*>(&from) + kPlain, kind.answer_size - kPlain);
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
    if (mem::has_vtable(callback.callable, s_base + offsets::EVENT_CANCEL_CALLABLE_VTABLE_RVA))
        return true;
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

void save_answer(const RaceKind& kind, const uint8_t* response) {
    if (!s_awaiting_answer || GetCurrentThreadId() != s_thread || s_request.kind != &kind) return;
    s_awaiting_answer = false;
    const bool accepted = response[kind.answer_size] != 0;
    if (!accepted || !mem::has_vtable(response, s_base + offsets::START_ANSWER_VTABLE_RVA)) {
        logger::write("[restart] %s: start %s, nothing saved\n", kind.name,
                      accepted ? "answered in an unknown form" : "refused");
        return;
    }
    copy_answer(s_answer, *reinterpret_cast<const Answer*>(response), kind);
    s_has_answer = true;
    logger::write("[restart] %s: saved the answer for attempt %d\n", kind.name,
                  s_answer.attempt_id);
}

void* hk_career_answered(void* command, uint8_t* response) {
    hookguard::Scope guard;
    save_answer(kCareer, response);
    return o_career_answered(command, response);
}

void* hk_event_answered(void* command, uint8_t* response) {
    hookguard::Scope guard;
    save_answer(kDailyEvent, response);
    return o_event_answered(command, response);
}

// True when the cancel request must not be sent. Otherwise the attempt is over.
bool hold_cancel(int32_t attempt_id, CallbackRef& callback) {
    if (GetCurrentThreadId() == s_thread) {
        if (features::restart::enabled && features::restart::available() && s_asking_restart &&
            s_has_answer && attempt_id == s_answer.attempt_id) {
            if (ignores_result(callback)) {
                logger::write("[restart] cancel of attempt %d held back\n", attempt_id);
                discard_callback(callback);
                return true;
            }
            const uintptr_t kind = reinterpret_cast<uintptr_t>(callback.callable->vtable);
            logger::write("[restart] the cancel has to be sent, its callback is +0x%llx\n",
                          static_cast<unsigned long long>(kind - s_base));
        }
        drop_answer();
    }
    logger::write("[restart] the game cancels attempt %d\n", attempt_id);
    game::set_solo_race(false);
    return false;
}

int64_t hk_career_cancel(void* service, const int32_t* attempt_id, const void* reason,
                         void* callback) {
    hookguard::Scope guard;
    if (hold_cancel(*attempt_id, *static_cast<CallbackRef*>(callback))) return 0;
    return o_career_cancel(service, attempt_id, reason, callback);
}

int64_t hk_event_cancel(void* service, const void* event_id, const int32_t* attempt_id,
                        const void* reason, void* callback) {
    hookguard::Scope guard;
    if (hold_cancel(*attempt_id, *static_cast<CallbackRef*>(callback))) return 0;
    return o_event_cancel(service, event_id, attempt_id, reason, callback);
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

void set_button(uintptr_t button, uintptr_t base_offset, uintptr_t slot, bool on) {
    const uintptr_t bases = mem::read<uintptr_t>(button + offsets::BUTTON_BASES);
    void* const     base  = reinterpret_cast<void*>(button + offsets::BUTTON_BASES +
                                                    mem::read<int32_t>(bases + base_offset));
    mem::vcall<void>(base, slot, on);
}

// The game compares fuel and tickets with the price of a new attempt, which this one is not.
void allow_restart(const void* pause_screen) {
    if (!features::restart::ready()) return;
    const uintptr_t button = mem::read<uintptr_t>(reinterpret_cast<uintptr_t>(pause_screen) +
                                                  offsets::PAUSE_RESTART_BUTTON);
    if (!button) return;
    set_button(button, offsets::BUTTON_BASES_ACTIVE, offsets::BUTTON_ACTIVE_VT_SET, true);
    set_button(button, offsets::BUTTON_BASES_LOOK, offsets::BUTTON_LOOK_VT_SET, true);
}

void hk_update_buttons(void* pause_screen) {
    hookguard::Scope guard;
    o_update_buttons(pause_screen);
    allow_restart(pause_screen);
}

void hk_event_buttons(void* pause_screen) {
    hookguard::Scope guard;
    o_event_buttons(pause_screen);
    allow_restart(pause_screen);
}

int32_t* hk_event_cost(void* event, int32_t* out) {
    hookguard::Scope guard;
    const auto     caller = reinterpret_cast<uintptr_t>(CALLER_ADDRESS());
    int32_t* const cost   = o_event_cost(event, out);
    if (caller == s_base + offsets::TICKET_CHECK_RETURN_RVA && s_restarting &&
        features::restart::ready()) {
        logger::write("[restart] ticket check skipped, this attempt is paid for (cost %d)\n", *cost);
        *cost = 0;
    }
    return cost;
}

// True when the start request must not be sent.
bool hold_start(const Request& request, void* callback) {
    if (!features::restart::available()) return false;
    const bool restarting = s_restarting;
    s_restarting = false;
    s_thread     = GetCurrentThreadId();

    if (features::restart::enabled && restarting) {
        if (!s_has_answer)
            warn_paid("The first attempt can no longer be used");
        else if (!(request == s_request))
            warn_paid("The event or the car changed");
        else if (s_delivery != Delivery::None)
            warn_paid("The last restart is still loading");
        else {
            take_callback(*static_cast<CallbackRef*>(callback));
            s_delivery = Delivery::Waiting;
            logger::write("[restart] %s: start request held back, attempt %d goes on\n",
                          request.kind->name, s_answer.attempt_id);
            return true;
        }
    }

    drop_answer();
    s_request         = request;
    s_awaiting_answer = true;
    return false;
}

} // namespace

void features::restart::install_hook(uintptr_t base) {
    s_base = base;
    for (const uintptr_t rva : { offsets::COPY_ANSWER_RECORDS_RVA, offsets::COPY_INT_LIST_RVA,
                                 offsets::FREE_ANSWER_RECORDS_RVA, offsets::FREE_INT_LIST_RVA,
                                 offsets::PAUSE_RESTART_REPORT_RVA,
                                 offsets::PAUSE_RESTART_CANCEL_RVA, offsets::CLOSE_SCREEN_RVA })
        if (!rva || !mem::is_executable_address(base, base + rva)) {
            logger::write("[restart] a needed game function is not usable on this build\n");
            return;
        }
    s_copy_records = reinterpret_cast<CopyRecords_t>(base + offsets::COPY_ANSWER_RECORDS_RVA);
    s_copy_numbers = reinterpret_cast<CopyNumbers_t>(base + offsets::COPY_INT_LIST_RVA);
    s_free_records = reinterpret_cast<FreeList_t>(base + offsets::FREE_ANSWER_RECORDS_RVA);
    s_free_numbers = reinterpret_cast<FreeList_t>(base + offsets::FREE_INT_LIST_RVA);
    s_report_restart = reinterpret_cast<PauseStep_t>(base + offsets::PAUSE_RESTART_REPORT_RVA);
    s_cancel_attempt = reinterpret_cast<PauseStep_t>(base + offsets::PAUSE_RESTART_CANCEL_RVA);
    s_close_screen   = reinterpret_cast<CloseScreen_t>(base + offsets::CLOSE_SCREEN_RVA);

    s_hooked = hook::create("career_cancel", base, offsets::CAREER_CANCEL_RACE_RVA,
                            hk_career_cancel, &o_career_cancel) &&
               hook::create("event_cancel", base, offsets::EVENT_CANCEL_RACE_RVA,
                            hk_event_cancel, &o_event_cancel) &&
               hook::create("career_start_answered", base, offsets::CAREER_START_ANSWERED_RVA,
                            hk_career_answered, &o_career_answered) &&
               hook::create("event_start_answered", base, offsets::EVENT_START_ANSWERED_RVA,
                            hk_event_answered, &o_event_answered) &&
               hook::create("ask_restart", base, offsets::PAUSE_ASK_RESTART_RVA, hk_ask_restart,
                            &o_ask_restart);
    // Without these a free restart still works while there are enough tickets and fuel.
    hook::create("pause_buttons", base, offsets::PAUSE_UPDATE_BUTTONS_RVA, hk_update_buttons,
                 &o_update_buttons);
    hook::create("event_pause_buttons", base, offsets::EVENT_PAUSE_UPDATE_BUTTONS_RVA,
                 hk_event_buttons, &o_event_buttons);
    hook::create("event_cost", base, offsets::DAILY_EVENT_COST_RVA, hk_event_cost, &o_event_cost);
}

// The replayed answer is delivered by the farm's message loop hook.
bool features::restart::available() { return s_hooked && features::farm::available(); }

bool features::restart::ready() {
    return enabled && available() && s_has_answer && s_delivery == Delivery::None;
}

void features::restart::confirm(void* pause_screen) {
    mem::write<uint8_t>(reinterpret_cast<uintptr_t>(pause_screen) +
                            offsets::PAUSE_RESTART_CONFIRMED, 1);
    s_asking_restart = true;
    s_report_restart(pause_screen);
    s_cancel_attempt(pause_screen);
    s_asking_restart = false;
    s_restarting     = true;
    logger::write("[restart] restart confirmed by the tool\n");
    const int32_t result = offsets::PAUSE_RESULT_RESTART;
    s_close_screen(pause_screen, &result, true);
}

bool features::restart::career_starting(int32_t event_id, int32_t car_id, int32_t option,
                                        void* callback) {
    return hold_start({ &kCareer, static_cast<uintptr_t>(event_id), car_id, option }, callback);
}

bool features::restart::daily_event_starting(const void* event_id, int32_t car_id, int32_t option,
                                             void* callback) {
    const uintptr_t name = mem::read<uintptr_t>(reinterpret_cast<uintptr_t>(event_id));
    return hold_start({ &kDailyEvent, name, car_id, option }, callback);
}

void features::restart::other_race_starting() {
    s_restarting      = false;
    s_awaiting_answer = false;
    if (s_delivery == Delivery::None) drop_answer();
}

void features::restart::race_finishing(int32_t attempt_id) {
    if (s_has_answer)
        logger::write("[restart] attempt %d finished, attempt %d was saved\n", attempt_id,
                      s_answer.attempt_id);
    s_restarting = false;
    drop_answer();
}

void features::restart::tick() {
    if (s_delivery != Delivery::Waiting || GetCurrentThreadId() != s_thread) return;
    s_delivery = Delivery::Running;

    static_assert(offsets::EVENT_START_RESULT_SIZE >= offsets::CAREER_START_RESULT_SIZE);
    alignas(void*) uint8_t result[offsets::EVENT_START_RESULT_SIZE] = {};
    Answer& answer = *reinterpret_cast<Answer*>(result);
    copy_answer(answer, s_answer, *s_request.kind);
    result[s_request.kind->answer_size] = 1;
    logger::write("[restart] handing the game the saved answer for attempt %d\n",
                  answer.attempt_id);
    features::notify::push(features::notify::Kind::Info, "Free restart",
                           "Still using the attempt you paid for");

    s_callback.callable->vtable->invoke(s_callback.callable, result);
    s_callback.destroy();
    free_answer(answer);
    s_delivery = Delivery::None;
}
