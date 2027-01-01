#include "device_id.h"
#include "notify.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"

namespace {

// An optional error. On failure its message leaks: only the game's allocator could free it.
struct RemoveResult {
    void*            message;
    int32_t          code;
    alignas(8) bool  failed;
};

using RemoveKey_t = RemoveResult*(*)(void* store, RemoveResult* out, const void* key);

constexpr char kKeyName[] = "OLU_HDIDFV";

uintptr_t s_base = 0;

// The object at `address`, or null when it is not of the class with this vtable.
void* object_at(uintptr_t address, uintptr_t vtable_rva) {
    void* object = nullptr;
    if (!mem::safe_read(address, &object, sizeof(object)) ||
        !mem::has_vtable(object, s_base + vtable_rva))
        return nullptr;
    return object;
}

void* member(void* owner, uintptr_t offset, uintptr_t vtable_rva) {
    return owner ? object_at(reinterpret_cast<uintptr_t>(owner) + offset, vtable_rva) : nullptr;
}

void* find_store() {
    void* app      = object_at(s_base + offsets::APP_RVA, offsets::APP_VTABLE_RVA);
    void* online   = member(app, offsets::APP_ONLINE, offsets::ONLINE_VTABLE_RVA);
    void* platform = member(online, offsets::ONLINE_PLATFORM, offsets::PLATFORM_VTABLE_RVA);
    return member(platform, offsets::PLATFORM_STORE, offsets::SECURE_STORE_VTABLE_RVA);
}

bool remove_key() {
    void*           store = find_store();
    const uintptr_t key   = s_base + offsets::DEVICE_ID_KEY_RVA;
    if (!store || mem::read_string(key, sizeof(kKeyName)) != kKeyName) {
        logger::write("[device id] store %p, key not usable\n", store);
        return false;
    }
    RemoveResult result{};
    const auto   remove = reinterpret_cast<RemoveKey_t>(s_base + offsets::SECURE_STORE_REMOVE_RVA);
    remove(store, &result, reinterpret_cast<const void*>(key));
    logger::write("[device id] removed=%d, code %d\n", !result.failed, result.code);
    return !result.failed;
}

} // namespace

void features::device_id::init(uintptr_t base) { s_base = base; }

bool features::device_id::available() {
    return s_base &&
           mem::is_executable_address(s_base, s_base + offsets::SECURE_STORE_REMOVE_RVA);
}

bool features::device_id::reset() {
    if (!available()) return false;
    const bool removed = remove_key();
    if (removed)
        notify::push(notify::Kind::Info, "Device ID removed", "Restart the game to get a new one");
    else
        notify::push(notify::Kind::Warning, "Device ID not removed", "The log has the details");
    return removed;
}
