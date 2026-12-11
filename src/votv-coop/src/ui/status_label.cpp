// ui/status_label.cpp -- see ui/status_label.h.

#include "ui/status_label.h"

#include "ui/palette.h"

#include "imgui.h"

namespace ui::status_label {

void StatusLabel(Status status, const char* translatedWord) {
    switch (status) {
        case Status::Ok: ImGui::TextColored(ui::palette::kOkText, "%s", translatedWord); return;
        case Status::Warn: ImGui::TextColored(ui::palette::kWarnText, "%s", translatedWord); return;
        case Status::Quiet: ImGui::TextDisabled("%s", translatedWord); return;
        case Status::Danger: ImGui::TextColored(ui::palette::kErrorText, "%s", translatedWord); return;
        case Status::Locked: ImGui::TextColored(ui::palette::kErrorTextSoft, "%s", translatedWord); return;
        case Status::Dev: ImGui::TextColored(ui::palette::kDevText, "%s", translatedWord); return;
    }
}

}  // namespace ui::status_label
