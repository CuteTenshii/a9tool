#pragma once
#include <cstdint>

// What the token buttons of the fuel and ticket popups cost.
namespace game::refill_popup {

struct Price {
    int32_t amount;
    int32_t currency;   // offsets::CURRENCY_*
};

void init(uintptr_t base);

// False when the popup is of another kind or its price could not be read.
bool price(const void* popup, Price& out);

} // namespace game::refill_popup
