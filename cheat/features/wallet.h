#pragma once
#include <cstdint>

namespace features::wallet {

// Largest int32 a float holds exactly. Anything closer to INT32_MAX can round up to 2^31,
// which the game shows as a negative number.
constexpr int32_t MAX_AMOUNT = 2147483520;

// Shows amount as the balance of one currency. The server keeps the real one.
struct Spoof {
    bool    enabled = false;
    int32_t amount  = 999999;
};
extern Spoof credits;
extern Spoof tokens;

void clamp_amounts();
void install(uintptr_t base);

// Puts the game's own getter back. Call before waiting for the hook bodies to finish.
void remove();

// False when the wallet was not recognised on this build.
bool available();

struct Balance {
    int32_t real;
    int32_t shown;   // what the game's own checks get to see
};
// Ask the wallet now. Take the data provider. Game thread only.
bool read_tokens(void* provider, Balance& out);
bool read_credits(void* provider, Balance& out);

// Logs both real balances for a feature whose requests should cost nothing. Game thread only.
void log_balances(const char* feature, void* provider, const char* when);

// Balances the game last read before spoofing, or -1 if it has not asked yet.
int32_t real_credits();
int32_t real_tokens();

} // namespace features::wallet
