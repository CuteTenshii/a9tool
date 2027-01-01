#include "wallet.h"
#include "../offsets.h"
#include "../utils/memory.h"

void* game::wallet::find(void* provider, int32_t currency) {
    if (!provider) return nullptr;
    void*  wallets_out = nullptr;
    void** wallets     = mem::vcall<void**>(provider, offsets::PROVIDER_VT_WALLETS, &wallets_out);
    if (!wallets || !*wallets) return nullptr;
    void* wallet = nullptr;
    mem::vcall<void*>(*wallets, offsets::WALLETS_VT_GET, &wallet, &currency);
    return wallet;
}

int32_t game::wallet::balance(void* wallet) {
    int32_t balance = 0;
    return *mem::vcall<int32_t*>(wallet, offsets::WALLET_VT_BALANCE, &balance);
}
