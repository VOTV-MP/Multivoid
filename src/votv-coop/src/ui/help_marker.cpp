// ui/help_marker.cpp -- see ui/help_marker.h.

#include "ui/help_marker.h"

#include "l10n/l10n.h"
#include "ui/palette.h"
#include "ui/scale.h"

#include "imgui.h"

namespace ui::help_marker {
namespace {

// Draws the "(?)" under `id` and answers whether it is hovered (or holds the nav focus). The id is an address: it is
// hashed as a pointer, not as text, so a marker costs no string work on a frame its tip is not shown.
bool DrawMarker(const void* id) {
    // A button with no frame and no padding, in the muted text colour: it looks like the text marker it
    // replaces, and it is a nav target.
    ImGui::PushID(id);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_Button, ui::palette::kTransparent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ui::palette::kTransparent);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ui::palette::kTransparent);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::SmallButton("(?)");
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar();
    const bool hovered = ImGui::IsItemHovered();
    ImGui::PopID();
    return hovered;
}

void DrawTip(const char* translated) {
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(ui::scale::S(420.0f));
    ImGui::TextUnformatted(translated);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

}  // namespace

void HelpMarker(const char* msgid) {
    if (DrawMarker(msgid)) DrawTip(l10n::T(msgid));
}

void HelpMarkerBuilt(const void* id, const char* (*compose)()) {
    if (DrawMarker(id)) DrawTip(compose());
}

}  // namespace ui::help_marker
