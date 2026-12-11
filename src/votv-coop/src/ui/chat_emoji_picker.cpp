// ui/chat_emoji_picker.cpp -- see ui/chat_emoji_picker.h.

#include "ui/chat_emoji_picker.h"

#include "l10n/l10n.h"

#include "coop/comms/chat_rich.h"
#include "ui/chat_emotes.h"
#include "ui/scale.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace ui::chat_emoji_picker {
namespace {

bool g_open = false;

void DrawMutedSmiley(ImDrawList* dl, ImVec2 center, float size, bool active) {
    const float r = size * 0.44f;
    const float stroke = std::max(1.2f, size * 0.085f);
    const ImU32 col = active ? IM_COL32(204, 208, 216, 238) : IM_COL32(154, 159, 168, 210);
    const ImU32 fill = active ? IM_COL32(204, 208, 216, 26) : IM_COL32(154, 159, 168, 12);

    dl->AddCircleFilled(center, r, fill, 24);
    dl->AddCircle(center, r, col, 24, stroke);

    const float eyeDx = r * 0.36f;
    const float eyeDy = r * 0.22f;
    const float eyeR  = std::max(1.1f, r * 0.13f);
    dl->AddCircleFilled(ImVec2(center.x - eyeDx, center.y - eyeDy), eyeR, col, 12);
    dl->AddCircleFilled(ImVec2(center.x + eyeDx, center.y - eyeDy), eyeR, col, 12);

    const float kPi = 3.14159265f;
    dl->PathArcTo(ImVec2(center.x, center.y + r * 0.05f), r * 0.50f,
                  kPi * 0.18f, kPi * 0.82f, 12);
    dl->PathStroke(col, 0, stroke);
}

}  // namespace

void Close() { g_open = false; }

bool DrawButton(float size) {
    using ui::scale::S;
    const ImVec2 bp = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton("##emoji_picker_btn", ImVec2(size, size));
    if (clicked) g_open = !g_open;
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* wdl = ImGui::GetWindowDrawList();
    const ImU32 bgCol = (g_open || hovered) ? IM_COL32(52, 57, 68, 200) : IM_COL32(30, 33, 40, 165);
    const ImU32 brdCol = (g_open || hovered) ? IM_COL32(130, 138, 152, 140) : IM_COL32(95, 100, 110, 95);
    wdl->AddRectFilled(bp, ImVec2(bp.x + size, bp.y + size), bgCol, S(4.f));
    wdl->AddRect(bp, ImVec2(bp.x + size, bp.y + size), brdCol, S(4.f));
    DrawMutedSmiley(wdl, ImVec2(bp.x + size * 0.5f, bp.y + size * 0.5f), size * 0.72f, hovered || g_open);
    if (hovered) ImGui::SetTooltip("%s", l10n::T("Emoji: click one to add it, or type : and a name"));
    return clicked;
}

std::optional<ui::chat_input::Insert> DrawGrid(float anchorRightX, float topY, size_t cursorByte) {
    std::optional<ui::chat_input::Insert> pick;
    if (!g_open) return pick;
    const auto& all = ui::chat_emotes::Names();

    using ui::scale::S;
    constexpr int kCols = 6;
    const float cell = S(28.f);
    const float pad = S(8.f);
    const float winW = pad * 2.f + cell * static_cast<float>(kCols) +
                       S(4.f) * static_cast<float>(kCols - 1);

    ImGui::SetNextWindowPos(ImVec2(anchorRightX, topY), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(winW, 0.f), ImVec2(winW, S(240.f)));
    ImGui::SetNextWindowBgAlpha(0.88f);
    const ImGuiWindowFlags pflags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    if (ImGui::Begin("##coop_chat_emoji_picker", nullptr, pflags)) {
        if (all.empty()) {
            ImGui::TextDisabled("%s", ui::chat_emotes::Status() == ui::chat_emotes::LoadStatus::Off
                                          ? l10n::T("Emoji are not available in this game.")
                                          : l10n::T("Emoji are still loading..."));
        } else {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            for (size_t i = 0; i < all.size(); ++i) {
                if (i % static_cast<size_t>(kCols) != 0) ImGui::SameLine(0.f, S(4.f));
                const std::string& name = all[i];
                ImGui::PushID(static_cast<int>(i));
                const ImVec2 p = ImGui::GetCursorScreenPos();
                if (ImGui::InvisibleButton("##em", ImVec2(cell, cell))) {
                    pick = ui::chat_input::Insert{cursorByte, 0, ":" + name + ": "};
                    g_open = false;
                }
                const bool hov = ImGui::IsItemHovered();
                if (hov) {
                    dl->AddRectFilled(p, ImVec2(p.x + cell, p.y + cell),
                                      IM_COL32(255, 255, 255, 28), S(4.f));
                    // The shortcode itself, as it is typed: not a sentence, so not translated.
                    ImGui::SetTooltip(":%s:", name.c_str());
                }
                ui::chat_emotes::DrawFrame df;
                if (ui::chat_emotes::ResolveFrame(name, df)) {
                    ui::chat_emotes::Draw(dl, df,
                                          ImVec2(p.x + cell * 0.5f, p.y + cell * 0.5f),
                                          cell * 0.78f, 1.f,
                                          coop::chat_rich::EmoteEffect::None, 0.0);
                }
                ImGui::PopID();
            }
        }
    }
    ImGui::End();
    return pick;
}

}  // namespace ui::chat_emoji_picker
