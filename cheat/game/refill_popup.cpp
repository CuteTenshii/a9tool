#include "refill_popup.h"
#include "optional.h"
#include "../offsets.h"
#include "../utils/memory.h"

namespace {

using game::refill_popup::Price;

uintptr_t s_base = 0;

void* member(const void* popup, uintptr_t offset) {
    return mem::read<void*>(reinterpret_cast<uintptr_t>(popup) + offset);
}

// The game charges for every missing ticket at once.
bool full_refill(int32_t capacity, int32_t owned, const Price& per_ticket, Price& out) {
    const int64_t amount = (static_cast<int64_t>(capacity) - owned) * per_ticket.amount;
    if (amount <= 0 || amount > INT32_MAX) return false;
    out = { static_cast<int32_t>(amount), per_ticket.currency };
    return true;
}

bool fuel_price(const void* popup, Price& out) {
    void* car = member(popup, offsets::REFILL_POPUP_CAR);
    if (!mem::has_methods(car, s_base, { offsets::LISTED_CAR_VT_FUEL })) return false;
    void*  fuel_out = nullptr;
    void** fuel     = mem::vcall<void**>(car, offsets::LISTED_CAR_VT_FUEL, &fuel_out);
    if (!fuel || !mem::has_methods(*fuel, s_base, { offsets::FUEL_VT_REFILL_PRICE })) return false;
    mem::vcall<void*>(*fuel, offsets::FUEL_VT_REFILL_PRICE, &out);
    return out.amount > 0;
}

bool event_ticket_price(const void* popup, Price& out) {
    void* events = member(popup, offsets::TICKET_POPUP_OWNER);
    void* event  = member(popup, offsets::EVENT_TICKET_POPUP_RULES);
    if (!mem::has_vtable(events, s_base + offsets::DAILY_EVENTS_VTABLE_RVA) ||
        !mem::has_methods(event, s_base, { offsets::TICKET_RULES_VT_CAPACITY }))
        return false;
    uintptr_t holder   = 0;
    void*     settings = nullptr;
    mem::vcall<void*>(events, offsets::DAILY_EVENTS_VT_TICKET_SETTINGS, &holder);
    if (!mem::safe_read(holder, &settings, sizeof(settings)) ||
        !mem::has_methods(settings, s_base, { offsets::TICKET_SETTINGS_VT_PRICE,
                                 offsets::TICKET_SETTINGS_VT_CAPACITY }))
        return false;
    const Price* per_ticket =
        mem::vcall<const Price*>(settings, offsets::TICKET_SETTINGS_VT_PRICE);
    if (!per_ticket) return false;
    game::OptionalInt raised{};
    mem::vcall<void*>(event, offsets::TICKET_RULES_VT_CAPACITY, &raised);
    const int32_t capacity =
        raised.present ? raised.value : mem::vcall_out<int32_t>(settings, offsets::TICKET_SETTINGS_VT_CAPACITY);
    return full_refill(capacity, mem::vcall_out<int32_t>(events, offsets::DAILY_EVENTS_VT_TICKETS), *per_ticket,
                       out);
}

bool vault_ticket_price(const void* popup, Price& out) {
    void* vault = member(popup, offsets::TICKET_POPUP_OWNER);
    if (!mem::has_vtable(vault, s_base + offsets::VAULT_VTABLE_RVA)) return false;
    Price per_ticket{};
    mem::vcall<void*>(vault, offsets::VAULT_VT_TICKET_PRICE, &per_ticket);
    return full_refill(mem::vcall_out<int32_t>(vault, offsets::VAULT_VT_TICKET_CAPACITY),
                       mem::vcall_out<int32_t>(vault, offsets::VAULT_VT_TICKETS), per_ticket, out);
}

} // namespace

void game::refill_popup::init(uintptr_t base) { s_base = base; }

bool game::refill_popup::price(const void* popup, Price& out) {
    out = {};
    if (!s_base) return false;
    if (mem::has_vtable(popup, s_base + offsets::REFILL_POPUP_VTABLE_RVA))
        return fuel_price(popup, out);
    if (mem::has_vtable(popup, s_base + offsets::EVENT_TICKET_POPUP_VTABLE_RVA))
        return event_ticket_price(popup, out);
    if (mem::has_vtable(popup, s_base + offsets::VAULT_TICKET_POPUP_VTABLE_RVA))
        return vault_ticket_price(popup, out);
    return false;
}
