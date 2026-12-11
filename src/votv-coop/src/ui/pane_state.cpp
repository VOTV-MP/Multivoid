// ui/pane_state.cpp -- see ui/pane_state.h.

#include "ui/pane_state.h"

#include "ui/palette.h"

#include "imgui.h"

namespace ui::pane_state {

void PaneState(PaneKind kind, const char* what, const char* next) {
    ImGui::PushTextWrapPos(0.0f);
    if (kind == PaneKind::Error) ImGui::TextColored(ui::palette::kErrorText, "%s", what);
    else ImGui::TextDisabled("%s", what);
    if (next && next[0]) ImGui::TextDisabled("%s", next);
    ImGui::PopTextWrapPos();
}

}  // namespace ui::pane_state
