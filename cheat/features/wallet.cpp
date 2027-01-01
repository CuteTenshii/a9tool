#include "features.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <algorithm>
#include <atomic>

features::wallet::Spoof features::wallet::credits;
features::wallet::Spoof features::wallet::tokens;

namespace {

using GetBalance_t = int32_t*(*)(void* wallet, int32_t* out);

GetBalance_t         o_get_balance = nullptr;
hook::VtableEntry    s_entry;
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

} // namespace

// The getter's code is shared with unrelated classes, so the wallet's vtable entry is
// replaced instead of hooking the function.
void features::wallet::install(uintptr_t base) {
    const uintptr_t getter = base + offsets::WALLET_GET_BALANCE_RVA;
    // Set first: the game may call the replaced entry at once.
    o_get_balance = reinterpret_cast<GetBalance_t>(getter);
    s_entry.replace("wallet balance", base + offsets::WALLET_VTABLE_RVA + offsets::WALLET_VT_BALANCE,
                    getter, reinterpret_cast<void*>(hk_get_balance));
}

void features::wallet::remove() { s_entry.restore(); }

bool features::wallet::available() { return s_entry.replaced(); }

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

void features::wallet::log_balances(const char* feature, void* provider, const char* when) {
    Balance credits{}, tokens{};
    if (read_credits(provider, credits) && read_tokens(provider, tokens))
        logger::write("[%s] %s: %d credits, %d tokens\n", feature, when, credits.real, tokens.real);
}

void features::wallet::clamp_amounts() {
    credits.amount = std::clamp(credits.amount, 0, MAX_AMOUNT);
    tokens.amount  = std::clamp(tokens.amount, 0, MAX_AMOUNT);
}
