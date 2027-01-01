#include "ui.h"
#include "text.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <cstddef>
#include <unordered_map>

namespace {

// The game builds its iterators in memory the caller provides.
class Iterator {
public:
    Iterator() = default;
    ~Iterator() {
        if (object()) mem::vcall<void*>(object(), offsets::ITERATOR_VT_DESTROY, 0);
    }
    Iterator(const Iterator&)            = delete;
    Iterator& operator=(const Iterator&) = delete;

    void* storage() { return m_storage; }
    void* object() const { return *reinterpret_cast<void* const*>(m_storage); }

private:
    alignas(16) std::byte m_storage[offsets::ITERATOR_SIZE]{};
};

// A number and its unit.
struct Length {
    uint8_t unit  = 0;
    float   value = 0.0f;
};

// Widgets that were replaced, with the widget that shows the text. The game frees both with
// their screen, so an entry only counts while its container still holds the text.
std::unordered_map<void*, void*> s_replacements;

void* base_of(void* widget, uintptr_t entry) {
    const uintptr_t table = reinterpret_cast<uintptr_t>(widget) + offsets::WIDGET_BASES;
    return reinterpret_cast<void*>(table + mem::read<int32_t>(mem::read<uintptr_t>(table) + entry));
}

void* children_of(void* container) {
    return base_of(container, offsets::WIDGET_BASES_CONTAINER);
}

void* text_instead_of(void* widget, void* container) {
    const auto found = s_replacements.find(widget);
    if (found == s_replacements.end()) return nullptr;
    void* const text  = found->second;
    void* const child = game::ui::find_child(container, [text](void* candidate) {
        return game::ui::as(candidate, offsets::WIDGET_TYPE_ID) == text;
    });
    if (child) return text;
    s_replacements.erase(found);
    return nullptr;
}

void copy_place(void* from, void* to, float extra_left) {
    for (const auto& alignment : offsets::WIDGET_ALIGNMENTS)
        mem::vcall<void>(to, alignment.set, mem::vcall<const void*>(from, alignment.get));

    Length insets[std::size(offsets::WIDGET_VT_INSETS)];
    for (size_t i = 0; i < std::size(insets); ++i)
        mem::vcall<void>(from, offsets::WIDGET_VT_INSETS[i], &insets[i]);
    if (extra_left > 0.0f) insets[0] = {offsets::LENGTH_UNIT_OWN_WIDTH, -extra_left};
    mem::vcall<void>(to, offsets::WIDGET_VT_SET_INSETS, &insets[0], &insets[1], &insets[2],
                     &insets[3]);
}

void align_right(void* widget) {
    void* const style = game::ui::as(widget, offsets::TEXT_STYLE_TYPE_ID);
    if (style)
        mem::vcall<void>(style, offsets::TEXT_STYLE_VT_SET_ALIGN, offsets::TEXT_ALIGN_RIGHT);
}

// Null when the label cannot be copied. The container owns the copy.
void* add_copy(void* container, void* label, void* place, float extra_left) {
    const uint64_t type_id  = offsets::WIDGET_TYPE_ID;
    void* const    original = mem::vcall<void*>(label, offsets::WIDGET_VT_CAST, &type_id);
    if (!original) return nullptr;
    void* copy = nullptr;
    mem::vcall<void*>(original, offsets::WIDGET_VT_COPY, &copy);
    if (!copy) return nullptr;

    copy_place(place, copy, extra_left);
    if (extra_left > 0.0f) align_right(copy);
    void*    given = copy; // the game takes it and clears this pointer
    Iterator added;
    mem::vcall<void*>(children_of(container), offsets::CONTAINER_VT_ADD, added.storage(), &given);
    return copy;
}

void log_new_text(void* container, void* widget, void* text) {
    unsigned children = 0;
    game::ui::find_child(container, [&children](void*) {
        ++children;
        return false;
    });
    const auto stretched = [](void* object) {
        return (mem::vcall<bool>(object, offsets::WIDGET_VT_STRETCHED_A) ? 1 : 0) +
               (mem::vcall<bool>(object, offsets::WIDGET_VT_STRETCHED_B) ? 2 : 0);
    };
    // This interface's vtable tells the kinds of container apart.
    const auto vtable =
        mem::read<uintptr_t>(reinterpret_cast<uintptr_t>(children_of(container)));
    logger::write("[ui] text added to container vt +0x%llx, now %u children, stretched: widget %d, "
                  "text %d\n",
                  static_cast<unsigned long long>(vtable - mem::module_base()),
                  children, stretched(widget), stretched(text));
}

} // namespace

void* game::ui::as(void* widget, uint64_t type_id) {
    return widget ? mem::vcall<void*>(base_of(widget, offsets::WIDGET_BASES_CAST),
                                      offsets::WIDGET_VT_CAST, &type_id)
                  : nullptr;
}

void* game::ui::find_child(void* container, const std::function<bool(void* child)>& matches) {
    if (!container) return nullptr;
    void* const children =
        mem::vcall<void*>(children_of(container), offsets::CONTAINER_VT_CHILDREN);
    Iterator end, it;
    mem::vcall<void>(children, offsets::RANGE_VT_END, end.storage());
    mem::vcall<void>(children, offsets::RANGE_VT_BEGIN, it.storage());
    while (mem::vcall<bool>(it.object(), offsets::ITERATOR_VT_DIFFERS, end.object())) {
        void* child = nullptr;
        mem::vcall<void>(it.object(), offsets::ITERATOR_VT_GET, &child);
        if (child && matches(child)) return child;
        mem::vcall<void>(it.object(), offsets::ITERATOR_VT_NEXT);
    }
    return nullptr;
}

void* game::ui::container_of(void* widget) {
    void* const placed = as(widget, offsets::PLACED_WIDGET_TYPE_ID);
    if (!placed) return nullptr;
    void* parent = nullptr;
    mem::vcall<void*>(placed, offsets::PLACED_WIDGET_VT_PARENT, &parent);
    return as(parent, offsets::CONTAINER_TYPE_ID);
}

void game::ui::set_visible(void* widget, bool visible) {
    if (widget) mem::vcall<void>(widget, offsets::WIDGET_VT_SET_VISIBLE, visible);
}

void game::ui::set_text(void* label, const std::string& text) {
    if (!label) return;
    const game::text::String string(text);
    uintptr_t                shown = string.get();
    // No string at all is how the game stores an empty text.
    if (shown || text.empty()) mem::vcall<void>(label, offsets::LABEL_VT_SET_TEXT, &shown);
}

bool game::ui::show_text_instead(void* widget, void* style, const std::string& text,
                                 float extra_left) {
    void* const container = container_of(widget);
    if (!container || !style) return false;
    void* shown = text_instead_of(widget, container);
    if (!shown) {
        shown = add_copy(container, style, widget, extra_left);
        if (!shown) return false;
        s_replacements[widget] = shown;
        log_new_text(container, widget, shown);
    }
    set_text(as(shown, offsets::LABEL_TYPE_ID), text);
    set_visible(shown, true);
    set_visible(widget, false);
    return true;
}

void game::ui::hide_text_instead(void* widget) {
    if (!s_replacements.contains(widget)) return;
    void* const container = container_of(widget);
    if (container) set_visible(text_instead_of(widget, container), false);
}
