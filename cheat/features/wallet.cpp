#include "features.h"
#include "../offsets.h"
#include "../utils/hookguard.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <windows.h>
#include <algorithm>
#include <atomic>

features::wallet::Spoof features::wallet::credits;
features::wallet::Spoof features::wallet::tokens;

namespace {

using GetBalance_t = int32_t*(*)(void* wallet, int32_t* out);

GetBalance_t         o_get_balance = nullptr;
void**               s_slot        = nullptr;
std::atomic<int32_t> s_real_credits{-1};
std::atomic<int32_t> s_real_tokens{-1};

// Only the returned copy changes, so turning the spoof off brings the real balance back.
void apply(const features::wallet::Spoof& spoof, std::atomic<int32_t>& real, int32_t& balance) {
    real = balance;
    if (spoof.enabled) balance = spoof.amount;
}

int32_t* hk_get_balance(void* wallet, int32_t* out) {
    hookguard::Scope guard;
    int32_t* result = o_get_balance(wallet, out);
    const auto currency =
        mem::read<int32_t>(reinterpret_cast<uintptr_t>(wallet) + offsets::WALLET_CURRENCY);
    if (currency == offsets::CURRENCY_CREDITS)
        apply(features::wallet::credits, s_real_credits, *result);
    else if (currency == offsets::CURRENCY_TOKENS)
        apply(features::wallet::tokens, s_real_tokens, *result);
    return result;
}

bool write_slot(void* function) {
    DWORD protection = 0;
    if (!VirtualProtect(s_slot, sizeof(void*), PAGE_READWRITE, &protection)) return false;
    InterlockedExchangePointer(s_slot, function);
    VirtualProtect(s_slot, sizeof(void*), protection, &protection);
    return true;
}

} // namespace

// The getter's code is shared with unrelated classes, so the wallet's vtable entry is
// replaced instead of hooking the function.
void features::wallet::install(uintptr_t base) {
    const uintptr_t slot   = base + offsets::WALLET_VTABLE_RVA + offsets::WALLET_VT_BALANCE;
    const uintptr_t getter = base + offsets::WALLET_GET_BALANCE_RVA;
    uintptr_t       actual = 0;
    if (!mem::safe_read(slot, &actual, sizeof(actual)) || actual != getter) {
        logger::write("[wallet] wallet not recognised on this build, balance spoof disabled\n");
        return;
    }
    o_get_balance = reinterpret_cast<GetBalance_t>(getter);
    s_slot        = reinterpret_cast<void**>(slot);
    if (!write_slot(reinterpret_cast<void*>(hk_get_balance))) {
        logger::write("[wallet] wallet vtable is not writable, balance spoof disabled\n");
        s_slot = nullptr;
        return;
    }
    logger::write("[wallet] wallet balance getter replaced\n");
}

void features::wallet::remove() {
    if (!s_slot) return;
    if (!write_slot(reinterpret_cast<void*>(o_get_balance)))
        logger::write("[wallet] WARNING: wallet vtable could not be restored\n");
    s_slot = nullptr;
}

bool features::wallet::available() { return s_slot != nullptr; }

int32_t features::wallet::real_credits() { return s_real_credits.load(); }

int32_t features::wallet::real_tokens() { return s_real_tokens.load(); }

static bool read_balance(void* provider, int32_t currency, int32_t (*real)(),
                         features::wallet::Balance& out) {
    if (!provider) return false;
    void*  wallets_out = nullptr;
    void** wallets     = mem::vcall<void**>(provider, offsets::PROVIDER_VT_WALLETS, &wallets_out);
    if (!wallets || !*wallets) return false;
    void* wallet = nullptr;
    mem::vcall<void*>(*wallets, offsets::WALLETS_VT_GET, &wallet, &currency);
    if (!wallet) return false;
    int32_t balance = 0;
    out.shown = *mem::vcall<int32_t*>(wallet, offsets::WALLET_VT_BALANCE, &balance);
    // The replaced getter has just stored the real one.
    out.real  = features::wallet::available() ? real() : out.shown;
    return true;
}

bool features::wallet::read_tokens(void* provider, Balance& out) {
    return read_balance(provider, offsets::CURRENCY_TOKENS, real_tokens, out);
}

bool features::wallet::read_credits(void* provider, Balance& out) {
    return read_balance(provider, offsets::CURRENCY_CREDITS, real_credits, out);
}

void features::wallet::clamp_amounts() {
    credits.amount = std::clamp(credits.amount, 0, MAX_AMOUNT);
    tokens.amount  = std::clamp(tokens.amount, 0, MAX_AMOUNT);
}
