// ui/hud.cpp -- see ui/hud.h.

#include "ui/hud.h"

#include "coop/dev/ragdoll_bone_overlay.h"
#include "ui/scale.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>

namespace ui::hud {
namespace {

using ui::scale::S;  // 1080p-authored px -> live-resolution px (ui/scale.h)

// Draw `text` at `size` with a cheap outline, a 4-way offset of about 1 px at 1080p and
// proportional above, so it stays legible over any scene.
void TextOutlined(ImDrawList* dl, ImFont* font, float size, ImVec2 pos,
                  ImU32 col, ImU32 outline, const char* text) {
    const float o = std::max(1.f, S(1.f));
    dl->AddText(font, size, ImVec2(pos.x - o, pos.y), outline, text);
    dl->AddText(font, size, ImVec2(pos.x + o, pos.y), outline, text);
    dl->AddText(font, size, ImVec2(pos.x, pos.y - o), outline, text);
    dl->AddText(font, size, ImVec2(pos.x, pos.y + o), outline, text);
    dl->AddText(font, size, pos, col, text);
}

}  // namespace

bool IsActive() { return coop::dev::ragdoll_bone_overlay::IsEnabled(); }

// The dev ragdoll skeleton overlay: bone-to-parent lines and joint dots for every active
// ragdoll body. Orange is the local player's own native ragdoll; cyan a remote peer's mirror
// body.
void DrawRagdollBones() {
    namespace RB = coop::dev::ragdoll_bone_overlay;
    if (!RB::IsEnabled()) return;
    RB::Snapshot rs;
    RB::GetSnapshot(rs);

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImFont* font = ImGui::GetFont();
    const ImGuiIO& io = ImGui::GetIO();

    if (rs.status[0]) {
        const float statusPx = S(13.f);
        const ImVec2 sz = font->CalcTextSizeA(statusPx, FLT_MAX, 0.f, rs.status);
        TextOutlined(dl, font, statusPx,
                     ImVec2(io.DisplaySize.x - sz.x - S(10.f), S(26.f)),
                     IM_COL32(255, 190, 120, 235), IM_COL32(0, 0, 0, 200), rs.status);
    }

    for (int i = 0; i < rs.count; ++i) {
        const auto& L = rs.lines[i];
        // Cull segments fully outside the viewport; the margin keeps partially visible limbs.
        const float m = S(80.f);
        if ((L.x1 < -m && L.x2 < -m) || (L.y1 < -m && L.y2 < -m) ||
            (L.x1 > io.DisplaySize.x + m && L.x2 > io.DisplaySize.x + m) ||
            (L.y1 > io.DisplaySize.y + m && L.y2 > io.DisplaySize.y + m)) continue;
        const ImU32 col = (L.kind == 0) ? IM_COL32(255, 170, 64, 235)    // local native ragdoll
                                        : IM_COL32(110, 205, 255, 235);  // a fallen peer's body
        dl->AddLine(ImVec2(L.x1, L.y1), ImVec2(L.x2, L.y2), col, S(1.6f));
        dl->AddCircleFilled(ImVec2(L.x1, L.y1), S(2.2f), col);
        dl->AddCircleFilled(ImVec2(L.x2, L.y2), S(2.2f), col);
    }
}

void Render() { DrawRagdollBones(); }

}  // namespace ui::hud
