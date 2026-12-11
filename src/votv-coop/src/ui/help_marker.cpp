// ui/help_marker.cpp -- see ui/help_marker.h.

#include "ui/help_marker.h"

#include "ui/palette.h"
#include "ui/scale.h"

#include "imgui.h"

namespace ui::help_marker {

void HelpMarker(const char* translated) {
    // A button with no frame and no padding, in the muted text colour: it looks like the text marker it
    // replaces, and it is a nav target.
    ImGui::PushID(translated);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_Button, ui::palette::kTransparent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ui::palette::kTransparent);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ui::palette::kTransparent);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::SmallButton("(?)");
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar();
    if (ImGui::IsItemHovered()) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ui::scale::S(420.0f));
        ImGui::TextUnformatted(translated);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
    ImGui::PopID();
}

}  // namespace ui::help_marker
