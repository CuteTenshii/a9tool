#pragma once
#include <cstdint>

// The player's balances.
namespace game::wallet {

// The wallet of one offsets::CURRENCY_*, or null. Takes the data provider. Game thread only.
void* find(void* provider, int32_t currency);

// What the game sees as the balance, a spoof of it included. Game thread only.
int32_t balance(void* wallet);

} // namespace game::wallet
