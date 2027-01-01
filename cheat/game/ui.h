#pragma once
#include <cstdint>
#include <functional>
#include <string>

// The widgets of the game's own UI, on any screen. Every call is for the game thread only.
//
// A widget has several interfaces at different addresses. A "label" is the text interface of a
// widget, a "container" the one that holds children.
namespace game::ui {

// The interface with this type id of a widget, container or parent. Null when it has none.
void* as(void* widget, uint64_t type_id);

// The first child the predicate accepts, or null.
void* find_child(void* container, const std::function<bool(void* child)>& matches);

// The container a widget is in, or null.
void* container_of(void* widget);

void set_visible(void* widget, bool visible);

// Shows any text on a label.
void set_text(void* label, const std::string& text);

// Hides a widget and shows the text in its place, in the font and color of the label `style`.
// Later calls for the same widget change that text. False, with nothing changed, when the
// widget has no container that takes the text.
// `extra_left` is for text wider than the widget: how far it may reach past the left edge, as a
// share of the widget's width. Such text is aligned right.
bool show_text_instead(void* widget, void* style, const std::string& text,
                       float extra_left = 0.0f);

// Hides the text shown in place of the widget. Does not show the widget again.
void hide_text_instead(void* widget);

} // namespace game::ui
