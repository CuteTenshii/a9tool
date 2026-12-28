#include "text.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/memory.h"
#include <atomic>

namespace {

using FormatText_t = void*(*)(void* texts, void* out, const void* description);
using TextId_t     = int32_t*(*)(int32_t* out, const int32_t* id);

// Longer than any car name; stops a read of something that is not a text.
constexpr size_t kMaxLength = 63;

FormatText_t       o_format_text = nullptr;
uintptr_t          s_base        = 0;
std::atomic<void*> s_texts{nullptr};

// Every text on screen passes through here. The object is replaced when the language changes.
void* hk_format_text(void* texts, void* out, const void* description) {
    hookguard::Scope guard;
    s_texts = texts;
    return o_format_text(texts, out, description);
}

std::string find(uintptr_t text_id_rva, int32_t object_id) {
    void* const texts = s_texts;
    if (!mem::has_vtable(texts, s_base + offsets::TEXTS_VTABLE_RVA)) return {};

    int32_t id = 0;
    reinterpret_cast<TextId_t>(s_base + text_id_rva)(&id, &object_id);
    const auto entry = mem::vcall<uintptr_t>(texts, offsets::TEXTS_VT_FIND, &id);
    uintptr_t  string = 0;
    if (!entry || !mem::safe_read(entry + offsets::TEXT_ENTRY_STRING, &string, sizeof(string)) ||
        !string)
        return {};

    return mem::read_string(string + offsets::STRING_CHARS, kMaxLength);
}

int32_t id_from(void* car, uintptr_t slot) {
    int32_t out = 0;
    return *mem::vcall<int32_t*>(car, slot, &out);
}

} // namespace

void game::text::install_hook(uintptr_t base) {
    if (!mem::is_executable_address(base, base + offsets::CAR_NAME_TEXT_ID_RVA) ||
        !mem::is_executable_address(base, base + offsets::BRAND_NAME_TEXT_ID_RVA)) {
        logger::write("[text] no usable text functions on this build\n");
        return;
    }
    s_base = base;
    hook::create("format_text", base, offsets::FORMAT_TEXT_RVA, hk_format_text, &o_format_text);
}

std::string game::text::car_name(void* car) {
    const int32_t     id    = id_from(car, offsets::LISTED_CAR_VT_ID);
    const std::string model = find(offsets::CAR_NAME_TEXT_ID_RVA, id);
    if (model.empty()) return "Car " + std::to_string(id);
    const std::string brand =
        find(offsets::BRAND_NAME_TEXT_ID_RVA, id_from(car, offsets::LISTED_CAR_VT_BRAND));
    return brand.empty() ? model : brand + " " + model;
}
