#include "notify.h"
#include "../utils/log.h"

#include <windows.h>
#include <imgui.h>
#include <cstdio>
#include <cstring>

namespace {

constexpr int       kMaxToasts  = 4;
constexpr ULONGLONG kInfoMs     = 6000;
constexpr ULONGLONG kWarningMs  = 10000;
constexpr ULONGLONG kFadeMs     = 250;
constexpr float     kTopMargin  = 24.f;
constexpr float     kGap        = 8.f;
constexpr float     kPadding    = 12.f;
constexpr float     kLineGap    = 4.f;
constexpr float     kMaxWidth   = 460.f;

struct Toast {
    features::notify::Kind kind = features::notify::Kind::Info;
    char      title[64]   = {};
    char      detail[192] = {};
    ULONGLONG shown_at    = 0;   // 0 until its first rendered frame
    int       repeats     = 1;
};

SRWLOCK s_lock = SRWLOCK_INIT;
Toast   s_toasts[kMaxToasts];
int     s_count = 0;

ULONGLONG lifetime(const Toast& t) {
    return t.kind == features::notify::Kind::Warning ? kWarningMs : kInfoMs;
}

void remove_at(int index) {
    for (int i = index; i + 1 < s_count; i++) s_toasts[i] = s_toasts[i + 1];
    --s_count;
}

// Counts a message that is still on screen again instead of stacking a copy of it.
bool merge(const Toast& t) {
    for (int i = 0; i < s_count; i++) {
        Toast& shown = s_toasts[i];
        if (shown.kind != t.kind || strcmp(shown.title, t.title) != 0 ||
            strcmp(shown.detail, t.detail) != 0)
            continue;
        ++shown.repeats;
        // Already faded in, so its full time starts over without a flicker.
        if (shown.shown_at) shown.shown_at = GetTickCount64() - kFadeMs;
        return true;
    }
    return false;
}

float opacity(ULONGLONG age, ULONGLONG life) {
    const ULONGLONG left = life - age;
    const ULONGLONG edge = age < left ? age : left;
    return edge >= kFadeMs ? 1.f : static_cast<float>(edge) / static_cast<float>(kFadeMs);
}

ImU32 faded(int r, int g, int b, float alpha) {
    return IM_COL32(r, g, b, static_cast<int>(255.f * alpha));
}

float draw(const Toast& t, float top, float alpha) {
    ImDrawList*  dl       = ImGui::GetForegroundDrawList();
    ImFont*      font     = ImGui::GetFont();
    const float  size     = ImGui::GetFontSize();
    const float  screen_w = ImGui::GetIO().DisplaySize.x;
    char         heading[sizeof(t.title) + 16];
    if (t.repeats > 1) snprintf(heading, sizeof(heading), "%s (x%d)", t.title, t.repeats);
    else               snprintf(heading, sizeof(heading), "%s", t.title);
    const ImVec2 title    = ImGui::CalcTextSize(heading, nullptr, false, kMaxWidth);
    const ImVec2 detail   = t.detail[0] ? ImGui::CalcTextSize(t.detail, nullptr, false, kMaxWidth)
                                        : ImVec2(0.f, 0.f);

    const float text_w = title.x > detail.x ? title.x : detail.x;
    const float text_h = title.y + (t.detail[0] ? kLineGap + detail.y : 0.f);
    const ImVec2 min((screen_w - text_w) * 0.5f - kPadding, top);
    const ImVec2 max(min.x + text_w + 2.f * kPadding, top + text_h + 2.f * kPadding);

    dl->AddRectFilled(min, max, faded(18, 20, 24, alpha), 3.f);
    dl->AddRect(min, max, faded(96, 102, 112, alpha), 3.f);

    const ImU32 title_color = t.kind == features::notify::Kind::Warning
                                ? faded(255, 176, 92, alpha) : faded(255, 255, 255, alpha);
    const ImVec2 at(min.x + kPadding, min.y + kPadding);
    dl->AddText(font, size, at, title_color, heading, nullptr, kMaxWidth);
    if (t.detail[0])
        dl->AddText(font, size, ImVec2(at.x, at.y + title.y + kLineGap),
                    faded(200, 205, 212, alpha), t.detail, nullptr, kMaxWidth);
    return max.y - min.y;
}

} // namespace

void features::notify::push(Kind kind, const char* title, const char* detail) {
    logger::write("[notify] %s%s%s\n", title, detail ? " - " : "", detail ? detail : "");

    Toast t;
    t.kind = kind;
    snprintf(t.title, sizeof(t.title), "%s", title);
    if (detail) snprintf(t.detail, sizeof(t.detail), "%s", detail);

    AcquireSRWLockExclusive(&s_lock);
    if (!merge(t)) {
        if (s_count == kMaxToasts) remove_at(0);
        s_toasts[s_count++] = t;
    }
    ReleaseSRWLockExclusive(&s_lock);
}

void features::notify::render() {
    Toast live[kMaxToasts];
    int   count = 0;
    const ULONGLONG now = GetTickCount64();

    AcquireSRWLockExclusive(&s_lock);
    for (int i = 0; i < s_count; ) {
        Toast& t = s_toasts[i];
        if (!t.shown_at) t.shown_at = now;
        if (now - t.shown_at >= lifetime(t)) { remove_at(i); continue; }
        live[count++] = t;
        i++;
    }
    ReleaseSRWLockExclusive(&s_lock);

    float top = kTopMargin;
    for (int i = 0; i < count; i++)
        top += draw(live[i], top, opacity(now - live[i].shown_at, lifetime(live[i]))) + kGap;
}
