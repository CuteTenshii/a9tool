#include "sections.h"
#include "../scanner.h"
#include <imgui.h>
#include <cstdio>
#include <cstring>
#include <vector>

static uintptr_t s_inspect = 0;

static void render_search() {
    using namespace features::scanner;

    static int   s_type   = 0;      // 0 = int32, 1 = float
    static int   s_int    = 0;
    static float s_float  = 0.f;

    ImGui::SetNextItemWidth(110);
    if (ImGui::Combo("Type", &s_type, "Int32\0Float\0"))
        type = s_type ? ValueType::Float : ValueType::Int32;

    ImGui::SetNextItemWidth(150);
    if (s_type) {
        ImGui::InputFloat("Value", &s_float);
        ImGui::SetNextItemWidth(150);
        ImGui::InputFloat("+/- tolerance", &tolerance);
        ImGui::SetItemTooltip("The HUD rounds: it shows 235 while the field\n"
                              "holds 235.42. An exact match finds nothing.");
    } else {
        ImGui::InputInt("Value", &s_int);
    }

    int32_t raw;
    if (s_type) memcpy(&raw, &s_float, 4); else raw = s_int;

    ImGui::BeginDisabled(scanning);
    if (ImGui::Button("First scan")) first_scan(raw);
    ImGui::SameLine();
    if (ImGui::Button("Next: exact")) next_scan(Compare::Exact, raw);
    ImGui::SameLine();
    if (ImGui::Button("Reset")) reset();

    if (ImGui::Button("Changed"))   next_scan(Compare::Changed, raw);
    ImGui::SameLine();
    if (ImGui::Button("Unchanged")) next_scan(Compare::Unchanged, raw);
    ImGui::SameLine();
    if (ImGui::Button("Increased")) next_scan(Compare::Increased, raw);
    ImGui::SameLine();
    if (ImGui::Button("Decreased")) next_scan(Compare::Decreased, raw);
    ImGui::EndDisabled();

    if (scanning) {
        ImGui::SameLine();
        if (ImGui::Button("Stop")) cancel();
    }

    ImGui::Separator();
    ImGui::Text("%s", status);
    if (scanning) ImGui::Text("scanned: %llu MB", (unsigned long long)scanned_mb);
}

static void render_results() {
    using namespace features::scanner;

    // The address is the thing you actually want to act on, so every row
    // carries its own buttons: retyping sixteen hex digits into a box to
    // look at a result is not a workflow.
    Hit hits[128];
    size_t n = (result_count <= 4096) ? copy_results(hits, 128) : 0;
    if (result_count > 4096) {
        ImGui::TextDisabled("too many results to list - scan again to narrow");
    } else if (n) {
        if (ImGui::BeginTable("results", 4, ImGuiTableFlags_RowBg |
                                            ImGuiTableFlags_ScrollY |
                                            ImGuiTableFlags_SizingFixedFit,
                              ImVec2(0, n > 8 ? 190.f : 0.f))) {
            for (size_t i = 0; i < n; i++) {
                int32_t cur = hits[i].raw;
                peek(hits[i].addr, cur);
                ImGui::TableNextRow();
                ImGui::PushID(static_cast<int>(i));

                ImGui::TableNextColumn();
                // Selectable so the whole row picks it up for inspection.
                char label[32];
                snprintf(label, sizeof(label), "%016llX",
                         (unsigned long long)hits[i].addr);
                if (ImGui::Selectable(label, s_inspect == hits[i].addr,
                                      ImGuiSelectableFlags_SpanAllColumns))
                    s_inspect = hits[i].addr;

                ImGui::TableNextColumn();
                if (type == ValueType::Float) {
                    float f; memcpy(&f, &cur, 4);
                    ImGui::Text("%.3f", f);
                } else {
                    ImGui::Text("%d", cur);
                }

                ImGui::TableNextColumn();
                if (is_frozen(hits[i].addr)) {
                    if (ImGui::SmallButton("unfreeze")) unfreeze(hits[i].addr);
                } else {
                    if (ImGui::SmallButton("freeze")) freeze(hits[i].addr, cur);
                }

                ImGui::TableNextColumn();
                if (ImGui::SmallButton("copy")) {
                    char c[32];
                    snprintf(c, sizeof(c), "%016llX",
                             (unsigned long long)hits[i].addr);
                    ImGui::SetClipboardText(c);
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::TextDisabled("click a row to inspect it below");
    }
}

static void render_inspector() {
    using namespace features::scanner;

    static int s_rows = 24;

    // Struct explorer. One found address is only useful if you can see
    // what surrounds it: watching which nearby offsets move when the car
    // accelerates or wrecks is how the rest of the object gets mapped.
    ImGui::Separator();
    static char s_inspect_hex[32] = "";
    ImGui::SetNextItemWidth(160);
    if (ImGui::InputText("Inspect (hex)", s_inspect_hex, sizeof(s_inspect_hex),
                         ImGuiInputTextFlags_CharsHexadecimal)) {
        uintptr_t typed = 0;
        for (const char* p = s_inspect_hex; *p; ++p) {
            int d = (*p >= '0' && *p <= '9') ? *p - '0'
                  : (*p >= 'a' && *p <= 'f') ? *p - 'a' + 10
                  : (*p >= 'A' && *p <= 'F') ? *p - 'A' + 10 : -1;
            if (d < 0) { typed = 0; break; }
            typed = typed * 16 + static_cast<uintptr_t>(d);
        }
        s_inspect = typed;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    ImGui::SliderInt("rows", &s_rows, 4, 64);

    uintptr_t insp = s_inspect;
    if (insp) {
        ImGui::Text("at %016llX", (unsigned long long)insp);
        ImGui::SameLine();
        if (ImGui::SmallButton("dump to log"))
            dump_to_log(insp, static_cast<size_t>(s_rows) * 4);
        ImGui::SameLine();
        if (ImGui::SmallButton("-0x40")) s_inspect -= 0x40;
        ImGui::SameLine();
        if (ImGui::SmallButton("+0x40")) s_inspect += 0x40;

        std::vector<uint8_t> blk(static_cast<size_t>(s_rows) * 4);
        if (read_block(insp, blk.data(), blk.size())) {
            if (ImGui::BeginTable("inspect", 5, ImGuiTableFlags_RowBg |
                                                ImGuiTableFlags_ScrollY |
                                                ImGuiTableFlags_SizingFixedFit,
                                  ImVec2(0, 220))) {
                // Keep a copy of the previous frame so a field that just
                // changed stands out - that is the whole point of sitting
                // here watching while the car accelerates or wrecks.
                static std::vector<uint8_t> prev;
                static uintptr_t prev_base = 0;
                bool have_prev = (prev_base == insp && prev.size() == blk.size());

                for (int r = 0; r < s_rows; r++) {
                    int32_t iv; float fv;
                    memcpy(&iv, blk.data() + r * 4, 4);
                    memcpy(&fv, blk.data() + r * 4, 4);
                    bool changed_now = false;
                    if (have_prev) {
                        int32_t pv;
                        memcpy(&pv, prev.data() + r * 4, 4);
                        changed_now = (pv != iv);
                    }
                    uintptr_t row_addr = insp + static_cast<uintptr_t>(r) * 4;

                    ImGui::TableNextRow();
                    ImGui::PushID(1000 + r);
                    if (changed_now)
                        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, .85f, .3f, 1.f));

                    ImGui::TableNextColumn(); ImGui::Text("+%03x", r * 4);
                    ImGui::TableNextColumn(); ImGui::Text("%08x", (unsigned)iv);
                    ImGui::TableNextColumn(); ImGui::Text("%d", iv);
                    ImGui::TableNextColumn();
                    if (fv > -1.0e7f && fv < 1.0e7f) ImGui::Text("%.3f", fv);
                    else                              ImGui::TextDisabled("-");

                    if (changed_now) ImGui::PopStyleColor();

                    ImGui::TableNextColumn();
                    if (is_frozen(row_addr)) {
                        if (ImGui::SmallButton("unfreeze")) unfreeze(row_addr);
                    } else {
                        if (ImGui::SmallButton("freeze")) freeze(row_addr, iv);
                    }
                    ImGui::PopID();
                }
                prev      = blk;
                prev_base = insp;
                ImGui::EndTable();
            }
        } else {
            ImGui::TextDisabled("unreadable");
        }
    }
}

static void render_frozen() {
    using namespace features::scanner;

    Hit frozen[16];
    size_t fn = copy_frozen(frozen, 16);
    if (fn) {
        ImGui::Separator();
        ImGui::TextDisabled("Frozen (rewritten every frame)");
        for (size_t i = 0; i < fn; i++) {
            ImGui::PushID(static_cast<int>(1000 + i));
            if (type == ValueType::Float) {
                float f; memcpy(&f, &frozen[i].raw, 4);
                ImGui::SetNextItemWidth(110);
                if (ImGui::InputFloat("##v", &f)) {
                    int32_t r; memcpy(&r, &f, 4);
                    set_frozen_value(frozen[i].addr, r);
                }
            } else {
                int v = frozen[i].raw;
                ImGui::SetNextItemWidth(110);
                if (ImGui::InputInt("##v", &v)) set_frozen_value(frozen[i].addr, v);
            }
            ImGui::SameLine();
            ImGui::Text("%p", (void*)frozen[i].addr);
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) unfreeze(frozen[i].addr);
            ImGui::PopID();
        }
    }
}

void features::menu::scan_tab() {
    render_search();
    render_results();
    render_inspector();
    render_frozen();
}
